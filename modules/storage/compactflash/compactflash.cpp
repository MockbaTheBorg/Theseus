// CompactFlash card. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Only True IDE mode with programmed I/O: 16 bits, or 8 bits after the Set Features command. The
// commands are those of the CF and ATA specifications that small computers use; others end with the
// "aborted" error. Real cards need very different times to find and store a sector, so these are
// parameters. Bus times are those of the ATA PIO modes.
#include <algorithm>
#include <cstring>
#include <fstream>

#include "theseus/image.h"
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { A0 = 0, D0 = 11, CS0 = 27, CS1, IORD, IOWR, RESET, ATASEL, WE, CSEL, DMACK, INTRQ, DASP, PDIAG, IORDY, IOCS16,
       DMARQ, CD1, CD2, VS1, VS2, VCC1, VCC2, GND1, GND2 };
const char *const kPins[] = {
    "A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "A10", "D0", "D1", "D2", "D3", "D4",
    "D5", "D6", "D7", "D8", "D9", "D10", "D11", "D12", "D13", "D14", "D15", "CS0", "CS1", "IORD", "IOWR",
    "RESET", "ATASEL", "WE", "CSEL", "DMACK", "INTRQ", "DASP", "PDIAG", "IORDY", "IOCS16", "DMARQ",
    "CD1", "CD2", "VS1", "VS2", "VCC1", "VCC2", "GND1", "GND2"};

struct PioMode {
    double address_setup, pulse, data_setup, read_setup, off;
};
constexpr PioMode kModes[] = {
    {70, 290, 60, 50, 30}, {50, 290, 45, 35, 30}, {30, 290, 30, 20, 30}, {30, 80, 30, 20, 30}, {25, 70, 20, 20, 30}};

enum Status : std::uint8_t { kError = 0x01, kRequest = 0x08, kSeekDone = 0x10, kReady = 0x40, kBusy = 0x80 };
enum Error : std::uint8_t { kAborted = 0x04, kNotFound = 0x10 };
enum Register { Data, Feature, Count, Sector, CylinderLow, CylinderHigh, Head, Command };

constexpr std::size_t kSize = 512;
constexpr unsigned kSectors = 32; // per track

class CompactFlash : public Module {
  public:
    explicit CompactFlash(const Params &p) {
        // Cards hold a little less than their name says. This is the usual geometry.
        const int size = static_cast<int>(p.num("size_mb", 64)), mode = static_cast<int>(p.num("pio_mode", 4));
        if (size != 16 && size != 32 && size != 64 && size != 128)
            throw std::runtime_error("compactflash: size_mb must be 16, 32, 64 or 128");
        if (mode < 0 || mode > 4)
            throw std::runtime_error("compactflash: pio_mode must be 0 to 4");
        heads_ = size <= 32 ? 4 : 8;
        cylinders_ = size == 16 ? 245 : size == 128 ? 980 : 490;
        mode_ = kModes[mode];
        t_read_ = ns(p.num("read_us", 300) * 1000);
        t_write_ = ns(p.num("write_us", 600) * 1000);
        disk_.resize(total() * kSize);
        // A file that does not exist yet is a blank card; it is made when the simulation stops.
        if (const std::string f = p.str("image"); !f.empty() && std::ifstream(f))
            load_image(f, disk_);
    }

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        for (int pin : {CD1, CD2, VS1}) // connected to ground inside the card
            drive(pin, Level::Low, 0);
        for (int pin : {IORD, IOWR, RESET})
            sensitive(pin);
        reset();
    }

    void on_change() override {
        if (changed(RESET)) {
            if (!bit(RESET)) {
                stop_reading();
                writing_ = false;
            }
            reset();
        }
        if (!bit(RESET))
            return;
        if (changed(IORD)) {
            if (!bit(IORD))
                begin_read();
            else
                stop_reading();
        }
        if (changed(IOWR)) {
            if (!bit(IOWR))
                begin_write();
            else if (writing_)
                end_write();
        }
    }

    void on_event(std::uint32_t tag) override {
        if (tag == job_) // otherwise a reset came in between
            finish();
    }

    std::vector<MemoryView> memories() override { return {{"Card", disk_, true, true}}; }

  private:
    unsigned total() const { return cylinders_ * heads_ * kSectors; }

    void reset() {
        job_++;
        status_ = kReady | kSeekDone;
        error_ = 1; // passed the self-test
        reg_[Count] = reg_[Sector] = 1;
        reg_[CylinderLow] = reg_[CylinderHigh] = reg_[Head] = 0;
        eight_bits_ = irq_ = false;
        control_ = 0;
        multiple_ = 0;
        drive(INTRQ, Level::Low, 0);
        drive(DASP, Level::Z, 0);
    }

    // ---- bus
    // Number of the register, 8 for the alternate status and device control, or -1.
    int address() {
        const bool cs0 = !bit(CS0), cs1 = !bit(CS1);
        if (cs0 == cs1)
            return -1;
        if (!bus_known(A0, 3))
            warn("address", "access with an undefined address");
        const int a = static_cast<int>(bus(A0, 3));
        return cs0 ? a : a == 6 ? 8 : -1;
    }
    void check_setup() {
        if (bus(A0 + 3, 8))
            warn("address-high", "A3 to A10 must be low in True IDE mode");
        require(now() - std::max({newest_change(A0, 3), changed_at(CS0), changed_at(CS1)}), ns(mode_.address_setup),
                "address-setup", "address or chip select changed too close to IORD or IOWR");
        start_ = now();
    }
    bool selected() const { return !(reg_[Head] & 0x10); } // the card is device 0

    void begin_read() {
        const int r = address();
        if (r < 0)
            return;
        check_setup();
        if (!selected() && r != Head)
            return;
        std::uint16_t v = 0;
        wide_ = false;
        switch (r) {
        case Data:
            wide_ = !eight_bits_;
            v = next_data();
            break;
        case Feature:
            v = error_;
            break;
        case Command:
            set_irq(false);
            [[fallthrough]];
        case 8:
            v = status_;
            break;
        default:
            v = reg_[r];
        }
        if (r != Command && r != 8 && (status_ & kBusy))
            v = status_; // nothing else can be read while the card is busy
        reading_ = true;
        register_ = r;
        const int width = wide_ ? 16 : 8;
        drive_bus(D0, width, v, 0, false);
        drive_bus(D0, width, v, ns((mode_.pulse - mode_.read_setup) * k_));
    }
    void stop_reading() {
        if (!reading_)
            return;
        reading_ = false;
        require(now() - start_, ns(mode_.pulse), "pulse", "IORD or IOWR was too short");
        fill_bus(D0, wide_ ? 16 : 8, Level::Z, ns(mode_.off * k_));
        if (register_ == Data && (status_ & kRequest) && !incoming_)
            advance();
    }
    void begin_write() {
        register_ = address();
        writing_ = register_ >= 0;
        if (writing_)
            check_setup();
    }
    void end_write() {
        writing_ = false;
        require(now() - start_, ns(mode_.pulse), "pulse", "IORD or IOWR was too short");
        wide_ = register_ == Data && !eight_bits_;
        const auto v = static_cast<std::uint16_t>(sample(D0, wide_ ? 16 : 8, ns(mode_.data_setup), "write-setup",
                                                         "data was not stable before the end of IOWR"));
        if (register_ == 8) {
            if ((v & 4) && !(control_ & 4))
                reset();
            control_ = static_cast<std::uint8_t>(v);
            return;
        }
        if (status_ & kBusy) {
            warn("busy", "written to while busy; the card ignored it");
            return;
        }
        if (register_ == Data) {
            if (!(status_ & kRequest) || !incoming_) {
                warn("data", "data written that no command asked for");
                return;
            }
            buffer_[position_] = static_cast<std::uint8_t>(v);
            if (wide_)
                buffer_[position_ + 1] = static_cast<std::uint8_t>(v >> 8);
            advance();
        } else if (register_ == Command) {
            if (selected())
                execute(static_cast<std::uint8_t>(v));
        } else {
            reg_[register_] = static_cast<std::uint8_t>(v);
        }
    }
    std::uint16_t next_data() const {
        if (!(status_ & kRequest) || incoming_)
            return 0xffff;
        return static_cast<std::uint16_t>(buffer_[position_] | (wide_ ? buffer_[position_ + 1] << 8 : 0));
    }
    void advance() {
        position_ += wide_ ? 2 : 1;
        if (position_ < kSize)
            return;
        status_ &= static_cast<std::uint8_t>(~kRequest);
        if (incoming_) {
            begin(t_write_);
        } else if (left_ > 0) {
            begin(t_read_);
        } else {
            drive(DASP, Level::Z, 0);
        }
    }

    void set_irq(bool on) {
        if (on == irq_)
            return;
        irq_ = on;
        drive(INTRQ, on && !(control_ & 2), ns(50));
    }

    // ---- commands
    void begin(Time length) {
        status_ = kBusy;
        drive(DASP, Level::Low, 0);
        schedule(length, ++job_);
    }
    void done(std::uint8_t error = 0) {
        error_ = error;
        status_ = kReady | kSeekDone | (error ? kError : 0);
        left_ = 0;
        drive(DASP, Level::Z, 0);
        set_irq(true);
    }
    void request(bool incoming) {
        incoming_ = incoming;
        position_ = 0;
        status_ = kReady | kSeekDone | kRequest;
    }

    // The sector that the registers name, or -1.
    std::int64_t sector() const {
        std::int64_t n;
        if (reg_[Head] & 0x40)
            n = (reg_[Head] & 15) << 24 | reg_[CylinderHigh] << 16 | reg_[CylinderLow] << 8 | reg_[Sector];
        else if (!reg_[Sector] || reg_[Sector] > kSectors || (reg_[Head] & 15u) >= heads_)
            return -1;
        else
            n = std::int64_t((reg_[CylinderHigh] << 8 | reg_[CylinderLow]) * heads_ + (reg_[Head] & 15)) * kSectors +
                reg_[Sector] - 1;
        return n < total() ? n : -1;
    }
    void next_sector() {
        auto carry = [](std::uint8_t &r) { return ++r == 0; };
        if (reg_[Head] & 0x40) {
            if (carry(reg_[Sector]) && carry(reg_[CylinderLow]) && carry(reg_[CylinderHigh]))
                reg_[Head]++;
        } else if (++reg_[Sector] > kSectors) {
            reg_[Sector] = 1;
            if ((++reg_[Head] & 15u) >= heads_) {
                reg_[Head] &= 0xf0;
                if (carry(reg_[CylinderLow]))
                    reg_[CylinderHigh]++;
            }
        }
    }

    void execute(std::uint8_t command) {
        if (!warned_ && bit(ATASEL))
            warn("mode", "ATASEL (pin 9) must be low when the power comes: only True IDE mode is simulated");
        if (!warned_ && bit(CSEL))
            warn("csel", "CSEL is not grounded, which makes the card device 1");
        warned_ = true;
        set_irq(false);
        error_ = 0;
        command_ = command;
        left_ = reg_[Count] ? reg_[Count] : 256;
        switch (command) {
        case 0x30: // write sectors
        case 0x31:
        case 0x38: // without erase
        case 0xc5: // write multiple
            if (sector() < 0)
                return done(kNotFound);
            drive(DASP, Level::Low, 0);
            return request(true);
        case 0x20: // read sectors
        case 0x21:
        case 0xc4: // read multiple
        case 0x40: // verify
        case 0x41:
            return begin(t_read_);
        case 0xec: // identify
            left_ = 1;
            return begin(t_read_);
        case 0x90: // self-test
        case 0xe7: // flush
        case 0xef: // set features
        case 0x91: // set geometry
        case 0xc6: // set multiple mode
            return begin(20 * kUs);
        default:
            if ((command & 0xf0) == 0x10 || (command & 0xf0) == 0x70 || (command >= 0xe0 && command <= 0xe6))
                return begin(20 * kUs); // recalibrate, seek, power saving
            return begin(kUs); // will end with an error
        }
    }

    void finish() {
        switch (command_) {
        case 0x20:
        case 0x21:
        case 0xc4:
        case 0x40:
        case 0x41: {
            const std::int64_t n = sector();
            if (n < 0)
                return done(kNotFound);
            const bool verify = command_ == 0x40 || command_ == 0x41;
            if (!verify)
                std::memcpy(buffer_, &disk_[static_cast<std::size_t>(n) * kSize], kSize);
            step();
            if (verify)
                return left_ ? begin(t_read_) : done();
            request(false);
            return set_irq(true);
        }
        case 0x30:
        case 0x31:
        case 0x38:
        case 0xc5:
            std::memcpy(&disk_[static_cast<std::size_t>(sector()) * kSize], buffer_, kSize);
            step();
            if (!left_)
                return done();
            if (sector() < 0)
                return done(kNotFound);
            request(true);
            return set_irq(true);
        case 0xec:
            identify();
            left_ = 0;
            request(false);
            return set_irq(true);
        case 0xef:
            switch (reg_[Feature]) {
            case 0x01:
                eight_bits_ = true;
                return done();
            case 0x81:
                eight_bits_ = false;
                return done();
            case 0x02: // write cache, transfer mode and the like change nothing here
            case 0x82:
            case 0x03:
            case 0x55:
            case 0xaa:
            case 0x66:
            case 0xcc:
            case 0x69:
            case 0x96:
            case 0x97:
            case 0x9a:
            case 0xbb:
                return done();
            }
            return done(kAborted);
        case 0x90:
            done();
            error_ = 1;
            return;
        case 0x91: // only the geometry that the card has
            return done((reg_[Head] & 15u) == heads_ - 1 && reg_[Count] == kSectors ? 0 : kAborted);
        case 0xc6:
            if (reg_[Count] > 1)
                return done(kAborted);
            multiple_ = reg_[Count];
            return done();
        case 0xe7:
            return done();
        default:
            done((command_ & 0xf0) == 0x10 || (command_ & 0xf0) == 0x70 || (command_ >= 0xe0 && command_ <= 0xe6)
                     ? 0
                     : kAborted);
        }
    }
    void step() {
        reg_[Count]--;
        if (--left_ > 0)
            next_sector();
    }

    void identify() {
        std::memset(buffer_, 0, kSize);
        auto word = [&](int i, unsigned v) {
            buffer_[2 * i] = static_cast<std::uint8_t>(v);
            buffer_[2 * i + 1] = static_cast<std::uint8_t>(v >> 8);
        };
        auto text = [&](int first, int words, std::string s) { // two letters per word, swapped
            s.resize(static_cast<std::size_t>(2 * words), ' ');
            for (int i = 0; i < 2 * words; i++)
                buffer_[2 * first + (i ^ 1)] = static_cast<std::uint8_t>(s[static_cast<std::size_t>(i)]);
        };
        word(0, 0x848a); // CompactFlash
        word(1, cylinders_);
        word(3, heads_);
        word(6, kSectors);
        word(7, total() >> 16);
        word(8, total() & 0xffff);
        text(10, 10, "00000001");
        text(23, 4, "1.0");
        text(27, 20, "THESEUS COMPACTFLASH");
        word(47, 1);
        word(49, 0x0200); // LBA
        word(51, 0x0200);
        word(53, 3);
        word(54, cylinders_);
        word(55, heads_);
        word(56, kSectors);
        word(57, total() & 0xffff);
        word(58, total() >> 16);
        word(59, multiple_ ? 0x100u | multiple_ : 0);
        word(60, total() & 0xffff);
        word(61, total() >> 16);
        word(64, 3); // PIO modes 3 and 4
    }

    std::vector<std::uint8_t> disk_;
    std::uint8_t buffer_[kSize] = {};
    PioMode mode_{};
    Time t_read_ = 0, t_write_ = 0, start_ = 0;
    double k_ = 1;
    unsigned cylinders_ = 0, heads_ = 0;

    std::uint8_t reg_[8] = {}, status_ = 0, error_ = 0, control_ = 0, command_ = 0, multiple_ = 0;
    bool eight_bits_ = false, irq_ = false, incoming_ = false, warned_ = false;
    std::size_t position_ = 0;
    int left_ = 0;
    std::uint32_t job_ = 0;

    int register_ = -1;
    bool reading_ = false, writing_ = false, wide_ = false;
};

} // namespace

THESEUS_MODULE("compactflash", CompactFlash, kPins)
