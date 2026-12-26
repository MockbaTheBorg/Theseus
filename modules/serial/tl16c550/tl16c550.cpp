// The TL16C550 UART: a serial channel with FIFOs of 16 characters, a baud rate generator and modem lines.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the 16550's data sheets: the registers, the FIFOs and their trigger levels, the interrupts in their
// order, the modem lines and the loopback mode.
//
// The chip is selected while CS0 and CS1 are high and CS2 is low. A read is RD low or RD2 high; a write is WR low
// or WR2 high, and takes the data as it ends. ADS low lets A0 to A2 through; its rise holds them. The divisor
// latch is in the place of the first two registers while bit 7 of LCR is set.
//
// The clock on XIN is measured over its first edges, and the bit times follow from it and the divisor. BAUDOUT
// is not driven, and RCLK is not looked at: the receiver works as if RCLK were tied to BAUDOUT, as it
// usually is. The DMA outputs TXRDY and RXRDY follow modes 0 and 1. INTR is high while an enabled interrupt is
// pending; OUT2 does not gate it.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <iterator>
#include <utility>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin {
    D0 = 0, RCLK = 8, SIN, CS0, CS1, CS2, XIN, WR, WR2, RD, RD2, ADS, A0, MR = 22, CTS, DSR, DCD, RI, // inputs
    SOUT = 27, BAUDOUT, XOUT, DDIS, TXRDY, RXRDY, INTR, OUT2, RTS, DTR, OUT1,                      // outputs
};
const char *const kPins[] = {"D0",   "D1",   "D2",    "D3",    "D4",   "D5",   "D6",  "D7",  "RCLK", "SIN",
                             "CS0",  "CS1",  "CS2",   "XIN",   "WR",   "WR2",  "RD",  "RD2", "ADS",  "A0",
                             "A1",   "A2",   "MR",    "CTS",   "DSR",  "DCD",  "RI",  "SOUT", "BAUDOUT", "XOUT",
                             "DDIS", "TXRDY", "RXRDY", "INTR", "OUT2", "RTS",  "DTR", "OUT1", "VCC",  "GND"};
static_assert(std::size(kPins) == 40 && OUT1 == 37);

// The data sheet's bus timing, in nanoseconds, at the maximum corner.
constexpr double kDataOut = 40, kRelease = 20, kSetup = 15, kAddress = 10, kOut = 50;
constexpr int kFifo = 16;

enum Event : std::uint32_t { TxBit = 0, RxBit = 1, Timeout = 2 };

class Uart : public Module {
  public:
    explicit Uart(const Params &) {}

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        fill_bus(D0, 8, Level::Z, 0);
        drive(SOUT, true, 0);
        drive(BAUDOUT, true, 0);
        drive(XOUT, Level::Z, 0);
        drive(DDIS, true, 0);
        sensitive(XIN, Edge::Rise);
        sensitive(SIN, Edge::Fall);
        for (int pin : {+CS0, +CS1, +CS2, +WR, +WR2, +RD, +RD2, +MR, +ADS, +CTS, +DSR, +DCD, +RI})
            sensitive(pin);
        for (int pin : {+A0, A0 + 1, A0 + 2, +RCLK}) { // read only when needed: attached, so that their nets are kept
            sensitive(pin);
            sensitive(pin, Edge::None);
        }
        reset();
    }

    void on_change() override {
        if (changed(XIN) && bit(XIN))
            measure();
        if (changed(MR) && bit(MR))
            reset();
        if (changed(ADS) && bit(ADS))
            address_ = static_cast<int>(bus(A0, 3)); // held from here on
        if (changed(SIN) && !bit(SIN) && !loop())
            start_bit();
        if (changed(CTS) || changed(DSR) || changed(DCD) || changed(RI))
            modem_inputs();
        if (changed(CS0) || changed(CS1) || changed(CS2) || changed(RD) || changed(RD2) || changed(WR) ||
            changed(WR2)) {
            const bool selected = bit(CS0) && bit(CS1) && !bit(CS2) && !bit(MR);
            const bool read = selected && (!bit(RD) || bit(RD2)), write = selected && (!bit(WR) || bit(WR2));
            if (read != reading_)
                read ? begin_read() : end_read();
            if (write != writing_) {
                writing_ = write;
                if (!write)
                    end_write();
            }
        }
    }

    void on_event(std::uint32_t tag) override {
        const std::uint32_t kind = tag & 3, gen = tag >> 2;
        if (kind == TxBit && gen == tx_gen_)
            tx_bit();
        else if (kind == RxBit && gen == rx_gen_)
            rx_bit();
        else if (kind == Timeout && gen == timeout_gen_ && rx_count_ > 0 && fifo_on()) {
            timeout_ = true;
            update();
        }
    }

  private:
    static std::uint32_t tag(std::uint32_t kind, std::uint32_t gen) { return kind | gen << 2; }
    bool fifo_on() const { return fcr_ & 1; }
    bool loop() const { return mcr_ & 0x10; }

    void reset() {
        ier_ = lcr_ = mcr_ = fcr_ = 0;
        lsr_ = 0x60;
        msr_delta_ = 0;
        rx_count_ = tx_count_ = 0;
        shifting_ = receiving_ = timeout_ = thre_pending_ = false;
        tx_gen_++, rx_gen_++, timeout_gen_++;
        drive(SOUT, true, ns(kOut * k_));
        modem_outputs();
        msr_ = modem_lines();
        update();
    }

    // ---- the clock on XIN, measured over its first edges
    void measure() {
        if (edges_++ == 0)
            first_edge_ = now();
        if (edges_ == 33) {
            clock_ = (now() - first_edge_) / 32;
            sensitive(XIN, Edge::None);
            if (shifting_)
                schedule(bit_time(), tag(TxBit, tx_gen_));
        }
    }
    int divisor() const { return dll_ | dlm_ << 8; }
    Time bit_time() {
        if (!divisor())
            warn("no-divisor", "the divisor latch is zero");
        return std::max<Time>(1, clock_ * 16 * std::max(1, divisor()));
    }
    int data_bits() const { return 5 + (lcr_ & 3); }
    int frame_bits() const { return 1 + data_bits() + ((lcr_ & 8) ? 1 : 0) + ((lcr_ & 4) ? 2 : 1); }

    // ---- the bus
    int reg() const { return bit(ADS) ? address_ : static_cast<int>(bus(A0, 3)); }

    void begin_read() {
        reading_ = true;
        if (!bit(ADS))
            for (int i = 0; i < 3; i++)
                require(now() - changed_at(A0 + i), ns(kAddress), "address-setup", "A0 to A2 changed too close to the read");
        drive_bus(D0, 8, read(reg()), ns(kDataOut * k_));
        drive(DDIS, false, ns(kOut * k_));
    }

    void end_read() {
        reading_ = false;
        fill_bus(D0, 8, Level::Z, ns(kRelease * k_));
        drive(DDIS, true, ns(kOut * k_));
        if (read_effect_)
            std::exchange(read_effect_, nullptr)(*this);
    }

    void end_write() {
        const auto v = static_cast<std::uint8_t>(sample(D0, 8, ns(kSetup), "write-setup", "data was not stable before the write ended"));
        write(reg(), v);
    }

    // A read changes the chip only as it ends, so that a late or repeated look at the bus sees the same value.
    using Effect = void (*)(Uart &);
    Effect read_effect_ = nullptr;

    std::uint8_t read(int r) {
        const bool dlab = lcr_ & 0x80;
        switch (r) {
        case 0:
            if (dlab)
                return dll_;
            read_effect_ = [](Uart &u) { u.pop(); };
            return rx_count_ ? rx_fifo_[0] : rbr_;
        case 1: return dlab ? dlm_ : ier_;
        case 2: {
            const std::uint8_t v = iir();
            if ((v & 0x0f) == 0x02)
                read_effect_ = [](Uart &u) { u.thre_pending_ = false, u.update(); };
            return v;
        }
        case 3: return lcr_;
        case 4: return mcr_;
        case 5: {
            const std::uint8_t v = lsr();
            read_effect_ = [](Uart &u) { u.lsr_ &= 0x61, u.update(); }; // the errors and the break are cleared
            return v;
        }
        case 6: {
            const std::uint8_t v = static_cast<std::uint8_t>(msr_ << 4 | msr_delta_);
            read_effect_ = [](Uart &u) { u.msr_delta_ = 0, u.update(); };
            return v;
        }
        default: return scr_;
        }
    }

    void write(int r, std::uint8_t v) {
        const bool dlab = lcr_ & 0x80;
        switch (r) {
        case 0:
            if (dlab)
                dll_ = v;
            else
                transmit(v);
            break;
        case 1:
            if (dlab)
                dlm_ = v;
            else {
                if ((v & 2) && !(ier_ & 2) && (lsr_ & 0x20))
                    thre_pending_ = true; // enabling it with the holding register empty interrupts at once
                ier_ = v & 0x0f;
            }
            break;
        case 2: write_fcr(v); break;
        case 3:
            if ((v ^ lcr_) & 0x40)
                drive(SOUT, !(v & 0x40) && (shifting_ ? tx_level_ : true), ns(kOut * k_));
            lcr_ = v;
            break;
        case 4:
            mcr_ = v & 0x1f;
            modem_outputs();
            modem_inputs();
            break;
        case 7: scr_ = v; break;
        default: break; // LSR and MSR are read only
        }
        update();
    }

    void write_fcr(std::uint8_t v) {
        if ((v ^ fcr_) & 1) { // turning the FIFOs on or off empties them
            rx_count_ = tx_count_ = 0;
            v |= 6;
        }
        if (v & 2) {
            rx_count_ = 0;
            timeout_ = false;
            lsr_ &= static_cast<std::uint8_t>(~0x80);
        }
        if (v & 4) {
            tx_count_ = 0;
            if (!shifting_)
                lsr_ |= 0x60;
            else
                lsr_ |= 0x20;
        }
        fcr_ = v & 0xc9;
    }

    // ---- the interrupts, in the order of the data sheet
    std::uint8_t iir() const {
        const std::uint8_t fifo = fifo_on() ? 0xc0 : 0;
        if ((ier_ & 4) && (lsr_ & 0x1e))
            return fifo | 0x06;
        if ((ier_ & 1) && rx_ready())
            return fifo | 0x04;
        if ((ier_ & 1) && timeout_)
            return fifo | 0x0c;
        if ((ier_ & 2) && thre_pending_)
            return fifo | 0x02;
        if ((ier_ & 8) && msr_delta_)
            return fifo | 0x00;
        return fifo | 0x01;
    }

    int trigger() const {
        static constexpr int kLevels[] = {1, 4, 8, 14};
        return fifo_on() ? kLevels[fcr_ >> 6] : 1;
    }
    bool rx_ready() const { return rx_count_ >= trigger(); }

    std::uint8_t lsr() const {
        std::uint8_t v = lsr_ & 0x7e;
        if (rx_count_)
            v |= 1;
        if (fifo_on() && (lsr_ & 0x80))
            v |= 0x80;
        return v;
    }

    void update() {
        const bool on = (iir() & 1) == 0;
        if (on != intr_) {
            intr_ = on;
            drive(INTR, on, ns(kOut * k_));
        }
        // DMA mode 1 tells of a full trigger level or a timeout, and of room in the transmit FIFO; mode 0 of
        // any character and of an empty transmitter.
        const bool mode1 = fifo_on() && (fcr_ & 8);
        const bool rx = mode1 ? rx_ready() || timeout_ : rx_count_ > 0;
        const bool tx = mode1 ? tx_count_ < kFifo : (lsr_ & 0x20);
        if (!rxrdy_known_ || rx != rxrdy_) {
            rxrdy_ = rx;
            drive(RXRDY, !rx, ns(kOut * k_));
        }
        if (!rxrdy_known_ || tx != txrdy_) {
            txrdy_ = tx;
            drive(TXRDY, !tx, ns(kOut * k_));
        }
        rxrdy_known_ = true;
    }

    // ---- the transmitter
    void transmit(std::uint8_t v) {
        const int room = fifo_on() ? kFifo : 1;
        if (tx_count_ >= room) {
            warn("tx-overwrite", "data written while the transmitter was full");
            return;
        }
        tx_fifo_[tx_count_++] = v;
        lsr_ &= static_cast<std::uint8_t>(~0x60);
        thre_pending_ = false;
        if (!shifting_)
            load();
    }

    void load() {
        const std::uint8_t v = tx_fifo_[0];
        std::rotate(tx_fifo_, tx_fifo_ + 1, tx_fifo_ + kFifo);
        tx_count_--;
        const int n = data_bits();
        std::uint32_t bits = static_cast<std::uint32_t>(v & ((1 << n) - 1)) << 1;
        int count = 1 + n;
        if (lcr_ & 8)
            bits |= static_cast<std::uint32_t>(parity(v)) << count++;
        bits |= 3u << count; // one stop bit, or two; one and a half for five data bits are counted as two
        count += (lcr_ & 4) ? 2 : 1;
        tx_shift_ = bits;
        tx_bits_ = count;
        shifting_ = true;
        if (tx_count_ == 0) {
            lsr_ |= 0x20;
            thre_pending_ = true;
        }
        tx_gen_++;
        tx_bit();
        update();
    }

    bool parity(std::uint8_t v) const {
        const int n = data_bits();
        if (lcr_ & 0x20) // stick parity
            return !(lcr_ & 0x10);
        const bool odd = std::popcount(static_cast<unsigned>(v & ((1 << n) - 1))) & 1;
        return (lcr_ & 0x10) ? odd : !odd;
    }

    void tx_bit() {
        if (tx_bits_ == 0) {
            shifting_ = false;
            if (tx_count_)
                load();
            else {
                lsr_ |= 0x40;
                update();
            }
            return;
        }
        tx_level_ = tx_shift_ & 1;
        if (loop()) {
            loop_bit(tx_level_);
            drive(SOUT, true, ns(kOut * k_));
        } else {
            drive(SOUT, tx_level_ && !(lcr_ & 0x40), ns(kOut * k_));
        }
        tx_shift_ >>= 1;
        tx_bits_--;
        if (clock_ > 0)
            schedule(bit_time(), tag(TxBit, tx_gen_));
    }

    // ---- the receiver: the start bit is looked at in its middle, then each bit in its own
    bool line() const { return loop() ? loop_level_ : bit(SIN); }

    void loop_bit(bool level) {
        if (loop_level_ && !level)
            start_bit();
        loop_level_ = level;
    }

    void start_bit() {
        if (receiving_ || clock_ <= 0)
            return;
        receiving_ = true;
        rx_pos_ = 0;
        rx_shift_ = 0;
        rx_gen_++;
        schedule(bit_time() / 2, tag(RxBit, rx_gen_));
    }

    void rx_bit() {
        const bool b = line();
        const int n = data_bits(), pos = rx_pos_++;
        if (pos == 0 && b) { // noise, not a start bit
            receiving_ = false;
            return;
        }
        const int last = n + ((lcr_ & 8) ? 1 : 0) + 1; // the stop bit
        if (pos > 0 && pos < last)
            rx_shift_ |= static_cast<std::uint16_t>(b << (pos - 1));
        if (pos < last) {
            schedule(bit_time(), tag(RxBit, rx_gen_));
            return;
        }
        receiving_ = false;
        const auto v = static_cast<std::uint8_t>(rx_shift_ & ((1 << n) - 1));
        std::uint8_t errors = 0;
        if ((lcr_ & 8) && ((rx_shift_ >> n & 1) != parity(v)))
            errors |= 0x04;
        if (!b)
            errors |= (v == 0 && !(rx_shift_ >> n)) ? 0x10 : 0x08; // a break, or a framing error
        lsr_ |= errors;
        if (errors)
            lsr_ |= 0x80;
        const int room = fifo_on() ? kFifo : 1;
        if (rx_count_ >= room) {
            lsr_ |= 0x02;
            if (!fifo_on())
                rx_fifo_[0] = v; // the holding register is overwritten
            warn("overrun", "a received character was lost");
        } else {
            rx_fifo_[rx_count_++] = v;
        }
        timeout_ = false;
        timeout_gen_++;
        if (fifo_on())
            schedule(bit_time() * frame_bits() * 4, tag(Timeout, timeout_gen_));
        update(); // after a break, the next start bit is the next fall of the line
    }

    void pop() {
        if (rx_count_ == 0)
            return;
        rbr_ = rx_fifo_[0];
        std::rotate(rx_fifo_, rx_fifo_ + 1, rx_fifo_ + kFifo);
        rx_count_--;
        timeout_ = false;
        timeout_gen_++;
        if (rx_count_ && fifo_on())
            schedule(bit_time() * frame_bits() * 4, tag(Timeout, timeout_gen_));
        update();
    }

    // ---- the modem lines. The pins are low for a set bit; in loopback the outputs feed the inputs.
    void modem_outputs() {
        const bool l = loop();
        const bool out[] = {!(mcr_ & 1) || l, !(mcr_ & 2) || l, !(mcr_ & 4) || l, !(mcr_ & 8) || l};
        const int pins[] = {DTR, RTS, OUT1, OUT2};
        for (int i = 0; i < 4; i++)
            if (!modem_known_ || out[i] != modem_out_[i]) {
                modem_out_[i] = out[i];
                drive(pins[i], out[i], ns(kOut * k_));
            }
        modem_known_ = true;
    }

    std::uint8_t modem_lines() const { // CTS, DSR, RI and DCD, as MSR bits 4 to 7 have them
        if (loop())
            return static_cast<std::uint8_t>((mcr_ >> 1 & 1) | (mcr_ & 1) << 1 | (mcr_ >> 2 & 1) << 2 | (mcr_ >> 3 & 1) << 3);
        return static_cast<std::uint8_t>(int{!bit(CTS)} | int{!bit(DSR)} << 1 | int{!bit(RI)} << 2 | int{!bit(DCD)} << 3);
    }

    void modem_inputs() {
        const std::uint8_t now_lines = modem_lines(), was = msr_;
        msr_ = now_lines;
        const std::uint8_t delta = now_lines ^ was;
        msr_delta_ |= static_cast<std::uint8_t>((delta & 0x0b) | ((was & 4) && !(now_lines & 4) ? 4 : 0));
        if (delta)
            update();
    }

    double k_ = 1;
    std::uint8_t rbr_ = 0, ier_ = 0, lcr_ = 0, mcr_ = 0, fcr_ = 0, lsr_ = 0x60, scr_ = 0, dll_ = 0, dlm_ = 0;
    std::uint8_t msr_ = 0, msr_delta_ = 0;
    std::uint8_t rx_fifo_[kFifo] = {}, tx_fifo_[kFifo] = {};
    int rx_count_ = 0, tx_count_ = 0;
    int address_ = 0;
    bool reading_ = false, writing_ = false, intr_ = false, timeout_ = false, thre_pending_ = false;
    bool rxrdy_ = false, txrdy_ = false, rxrdy_known_ = false;
    bool modem_out_[4] = {}, modem_known_ = false;
    // the transmitter and the receiver
    std::uint32_t tx_shift_ = 0;
    int tx_bits_ = 0;
    bool shifting_ = false, tx_level_ = true, loop_level_ = true;
    bool receiving_ = false;
    int rx_pos_ = 0;
    std::uint16_t rx_shift_ = 0;
    std::uint32_t tx_gen_ = 0, rx_gen_ = 0, timeout_gen_ = 0;
    // the clock
    int edges_ = 0;
    Time first_edge_ = 0, clock_ = 0;
};

} // namespace

THESEUS_MODULE("tl16c550", Uart, kPins)
