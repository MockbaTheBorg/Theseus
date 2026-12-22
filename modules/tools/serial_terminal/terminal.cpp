// Serial terminal with TTL-level pins. SPDX-License-Identifier: AGPL-3.0-or-later
//
// This is the electrical half. Channel "tty" carries plain bytes to and from the user
// interface, which does the VT100 emulation. A bridge also joins it to a serial port of
// this computer, or to a pseudo terminal that other programs open as a serial port.
#include <bit>
#include <cerrno>
#include <cstring>
#include <deque>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#endif

#include "theseus/module.h"

using namespace theseus;

namespace {

#ifdef _WIN32
// A COM port of the computer, never blocking. Windows has no pseudo terminals: a pair of virtual COM ports joins
// the terminal to other programs instead.
class Bridge {
  public:
    Bridge(const std::string &kind, const std::string &port, const std::string &, double baud, int bits, char parity,
           int stop) {
        if (kind != "port")
            throw std::runtime_error("serial-terminal: Windows has no pseudo terminals; use a pair of virtual COM ports "
                                     "and the bridge \"port\"");
        const std::string name = port.starts_with("\\\\") ? port : "\\\\.\\" + port; // COM10 and above need it
        handle_ = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE)
            fail("cannot open " + port);
        DCB d{};
        d.DCBlength = sizeof d;
        if (!GetCommState(handle_, &d))
            fail("cannot set up the line");
        d.BaudRate = static_cast<DWORD>(baud);
        d.fBinary = TRUE;
        d.ByteSize = static_cast<BYTE>(bits == 7 ? 7 : 8);
        d.fParity = parity != 'n';
        d.Parity = parity == 'o' ? ODDPARITY : parity == 'e' ? EVENPARITY : NOPARITY;
        d.StopBits = stop == 2 ? TWOSTOPBITS : ONESTOPBIT;
        d.fOutxCtsFlow = d.fOutxDsrFlow = d.fDsrSensitivity = d.fOutX = d.fInX = FALSE;
        d.fDtrControl = DTR_CONTROL_ENABLE;
        d.fRtsControl = RTS_CONTROL_ENABLE;
        if (!SetCommState(handle_, &d))
            fail("cannot set up the line at " + std::to_string(baud) + " baud");
        COMMTIMEOUTS t{};
        t.ReadIntervalTimeout = MAXDWORD; // a read takes what has come and returns at once
        t.WriteTotalTimeoutConstant = 10;
        SetCommTimeouts(handle_, &t);
    }
    ~Bridge() { CloseHandle(handle_); }
    Bridge(const Bridge &) = delete;
    Bridge &operator=(const Bridge &) = delete;

    // Bytes that do not fit are lost, as on a line without handshake.
    void write(std::span<const std::uint8_t> b) {
        DWORD n = 0;
        WriteFile(handle_, b.data(), static_cast<DWORD>(b.size()), &n, nullptr);
    }
    std::size_t read(std::uint8_t *to, std::size_t most) {
        DWORD n = 0;
        return ReadFile(handle_, to, static_cast<DWORD>(most), &n, nullptr) ? n : 0;
    }

  private:
    [[noreturn]] void fail(const std::string &what) {
        const DWORD why = GetLastError();
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
        throw std::runtime_error("serial-terminal: " + what + " (error " + std::to_string(why) + ")");
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
};
#else
// A serial port or pseudo terminal of the computer, in raw mode and never blocking.
class Bridge {
  public:
    Bridge(const std::string &kind, const std::string &port, const std::string &link, double baud, int bits,
           char parity, int stop) {
        if (kind == "port") {
            fd_ = open(port.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
            if (fd_ < 0)
                fail("cannot open " + port);
            configure(fd_, baud, bits, parity, stop, true);
        } else {
            fd_ = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
            if (fd_ < 0 || grantpt(fd_) || unlockpt(fd_))
                fail("cannot make a pseudo terminal");
            name_ = ptsname(fd_);
            // Holding the other side open keeps the line up while no program uses it.
            other_ = open(name_.c_str(), O_RDWR | O_NOCTTY | O_CLOEXEC);
            if (other_ < 0)
                fail("cannot open " + name_);
            configure(other_, baud, bits, parity, stop, false);
            if (!link.empty()) {
                std::error_code e;
                if (std::filesystem::is_symlink(link, e) || !std::filesystem::exists(link, e))
                    std::filesystem::remove(link, e);
                std::filesystem::create_symlink(name_, link, e);
                if (e)
                    throw std::runtime_error("serial-terminal: cannot make the link " + link + ": " + e.message());
                link_ = link;
            }
        }
    }
    ~Bridge() {
        if (!link_.empty()) {
            std::error_code e;
            if (std::filesystem::read_symlink(link_, e) == name_)
                std::filesystem::remove(link_, e);
        }
        if (other_ >= 0)
            close(other_);
        if (fd_ >= 0)
            close(fd_);
    }
    Bridge(const Bridge &) = delete;
    Bridge &operator=(const Bridge &) = delete;

    // Bytes that do not fit are lost, as on a line without handshake.
    void write(std::span<const std::uint8_t> b) { (void)!::write(fd_, b.data(), b.size()); }
    std::size_t read(std::uint8_t *to, std::size_t most) {
        const ssize_t n = ::read(fd_, to, most);
        return n > 0 ? static_cast<std::size_t>(n) : 0;
    }

  private:
    [[noreturn]] void fail(const std::string &what) {
        const std::string why = std::strerror(errno);
        if (fd_ >= 0)
            close(fd_);
        throw std::runtime_error("serial-terminal: " + what + ": " + why);
    }
    void configure(int fd, double baud, int bits, char parity, int stop, bool real) {
        termios t{};
        if (tcgetattr(fd, &t))
            fail("cannot set up the line");
        cfmakeraw(&t);
        t.c_cflag &= ~(CSIZE | PARENB | PARODD | CSTOPB | CRTSCTS);
        t.c_cflag |= (bits == 7 ? CS7 : CS8) | CLOCAL | CREAD;
        if (parity != 'n')
            t.c_cflag |= PARENB | (parity == 'o' ? PARODD : 0);
        if (stop == 2)
            t.c_cflag |= CSTOPB;
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        if (const speed_t s = speed(baud); s != B0) {
            cfsetispeed(&t, s);
            cfsetospeed(&t, s);
        } else if (real) {
            errno = EINVAL;
            fail("a serial port takes only the usual rates, such as 9600 or 115200, not " + std::to_string(baud));
        }
        if (tcsetattr(fd, TCSANOW, &t))
            fail("cannot set up the line");
    }
    static speed_t speed(double baud) {
        static const std::pair<int, speed_t> kRates[] = {
            {50, B50},         {75, B75},         {110, B110},       {134, B134},       {150, B150},
            {200, B200},       {300, B300},       {600, B600},       {1200, B1200},     {1800, B1800},
            {2400, B2400},     {4800, B4800},     {9600, B9600},     {19200, B19200},   {38400, B38400},
            {57600, B57600},   {115200, B115200}, {230400, B230400}, {460800, B460800}, {500000, B500000},
            {576000, B576000}, {921600, B921600}, {1000000, B1000000}, {1152000, B1152000}, {1500000, B1500000},
            {2000000, B2000000}, {2500000, B2500000}, {3000000, B3000000}, {3500000, B3500000}, {4000000, B4000000}};
        for (const auto &[n, s] : kRates)
            if (n == baud)
                return s;
        return B0;
    }

    int fd_ = -1, other_ = -1;
    std::string name_, link_;
};
#endif

enum { RX = 0, TX, CTS, RTS };
const char *const kPins[] = {"RX", "TX", "CTS", "RTS"};

class Terminal : public Module {
  public:
    explicit Terminal(const Params &p) {
        double baud = p.num("baud", 115200);
        if (!(baud >= 1 && baud <= 1e9))
            throw std::runtime_error("serial-terminal: baud rate out of range");
        bit_ = static_cast<double>(kSec) / baud;
        bits_ = static_cast<int>(p.num("bits", 8));
        stop_ = static_cast<int>(p.num("stop", 1));
        std::string parity = p.str("parity", "none");
        use_parity_ = parity != "none";
        odd_ = parity == "odd";
        handshake_ = p.flag("handshake", true);
        pause_ = static_cast<Time>(p.num("pause", 0) * static_cast<double>(kSec));
        line_pause_ = static_cast<Time>(p.num("line_pause", 0) * static_cast<double>(kSec));
        if ((bits_ != 7 && bits_ != 8) || (stop_ != 1 && stop_ != 2) || (use_parity_ && !odd_ && parity != "even"))
            throw std::runtime_error("serial-terminal: bad character format");
        if (const std::string kind = p.str("bridge", "none"); kind != "none")
            bridge_ = std::make_unique<Bridge>(kind, p.str("port"), p.str("link"), baud, bits_, parity[0], stop_);
    }

    void start() override {
        drive(TX, true, 0);
        drive(RTS, false, 0); // always ready to receive
        sensitive(RX, Edge::Fall);
        sensitive(CTS, Edge::Fall);
        if (bridge_)
            schedule(kLook, kBridge);
    }

    void on_change() override {
        if (changed(RX) && !receiving_) {
            receiving_ = true;
            rx_start_ = now();
            rx_pos_ = 0;
            rx_shift_ = 0;
            schedule(static_cast<Time>(bit_ / 2), kRx);
        }
        if (changed(CTS))
            send_next();
    }

    void on_event(std::uint32_t tag) override {
        if (tag == kRx) {
            receive();
        } else if (tag == kTx) {
            transmit();
        } else if (tag == kBridge) {
            std::uint8_t b[256];
            if (const std::size_t n = bridge_->read(b, sizeof b))
                on_input("tty", {b, n});
            schedule(kLook, kBridge);
        } else {
            sending_ = false;
            send_next();
        }
    }

    void on_input(std::string_view, std::span<const std::uint8_t> b) override {
        queue_.insert(queue_.end(), b.begin(), b.end());
        send_next();
    }

  private:
    enum : std::uint32_t { kRx, kTx, kNext, kBridge };
    static constexpr Time kLook = kMs; // how often the bridge is read

    bool parity_of(unsigned v) const { return (std::popcount(v) & 1) ^ odd_; }

    void receive() {
        bool b = bit(RX);
        int pos = rx_pos_++;
        int last = bits_ + use_parity_ + 1;
        if (pos == 0 && b) {
            receiving_ = false;
            return;
        }
        if (pos >= 1 && pos < last)
            rx_shift_ |= unsigned(b) << (pos - 1);
        if (pos < last) {
            schedule(rx_start_ + static_cast<Time>(bit_ * (rx_pos_ + 0.5)) - now(), kRx);
            return;
        }
        receiving_ = false;
        auto v = static_cast<std::uint8_t>(rx_shift_ & ((1u << bits_) - 1));
        if (!b)
            warn("framing", "bad stop bit; check baud rate and format");
        else if (use_parity_ && (rx_shift_ >> bits_ & 1) != unsigned(parity_of(v)))
            warn("parity", "parity error");
        emit("tty", {&v, 1});
        if (bridge_)
            bridge_->write({&v, 1});
    }

    void send_next() {
        if (sending_ || queue_.empty() || (handshake_ && in(CTS) == Level::High))
            return;
        unsigned v = queue_.front() & ((1u << bits_) - 1);
        queue_.pop_front();
        rest_ = v == '\r' ? line_pause_ : pause_;
        tx_shift_ = v << 1;
        int n = 1 + bits_;
        if (use_parity_)
            tx_shift_ |= unsigned(parity_of(v)) << n++;
        for (int i = 0; i < stop_; i++)
            tx_shift_ |= 1u << n++;
        tx_left_ = tx_total_ = n;
        tx_start_ = now();
        sending_ = true;
        transmit();
    }

    void transmit() {
        if (!tx_left_) {
            schedule(rest_, kNext);
            return;
        }
        drive(TX, (tx_shift_ & 1) != 0, 0);
        tx_shift_ >>= 1;
        tx_left_--;
        schedule(tx_start_ + static_cast<Time>(bit_ * (tx_total_ - tx_left_)) - now(), kTx);
    }

    double bit_;
    int bits_, stop_;
    bool use_parity_, odd_, handshake_;
    bool receiving_ = false, sending_ = false;
    Time rx_start_ = 0, tx_start_ = 0, pause_ = 0, line_pause_ = 0, rest_ = 0;
    int rx_pos_ = 0, tx_left_ = 0, tx_total_ = 0;
    unsigned rx_shift_ = 0, tx_shift_ = 0;
    std::deque<std::uint8_t> queue_;
    std::unique_ptr<Bridge> bridge_;
};

} // namespace

THESEUS_MODULE("serial-terminal", Terminal, kPins)
