// The MC68681 DUART: two serial channels, a counter/timer, six inputs and eight outputs, on the bus of the 68000.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From Motorola's MC68681 data sheet: the registers, the commands and the bus timing.
//
// The bus is the 68000's: CS low with R/W high reads the register that RS1 to RS4 select, and DTACK goes low when
// the data is on D0 to D7; a write takes the data as CS rises. IACK low while INTR is low puts the interrupt
// vector on the bus, with DTACK. INTR and DTACK are open drain, and need pull-ups.
//
// The clock on X1/CLK is usually a 3.6864 MHz crystal: its rate is measured at power-up, and the baud rates and
// the counter/timer follow from it. Each channel has the mode registers MR1 and MR2, a clock select register,
// a command register, a receiver of three characters and a transmitter of one character and its shift
// register. The counter/timer counts X1, or X1 divided by 16: as a timer it makes a square wave, which OP3 can
// show and which sets the counter-ready interrupt once a period; as a counter it counts down from the start
// command and sets it at zero. The output port drives OP0 to OP7 inverted, as the data sheet says.
//
// Left out, and reported when used: the counter/timer and baud rates clocked from IP2 to IP5 or from the
// transmitters, the channel modes other than normal, multidrop mode, the special functions of OP2 and OP4 to
// OP7, and the automatic RTS and CTS of IP0, IP1, OP0 and OP1.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <iterator>
#include <string>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin {
    D0 = 0, RXDA = 8, RXDB, RS1, CS = 14, RW, IACK, RESET, X1, IP0, // inputs
    TXDA = 25, TXDB, OP0, INTR = 35, DTACK, X2,                     // outputs
};
const char *const kPins[] = {"D0",  "D1",  "D2",  "D3",  "D4",  "D5",  "D6",  "D7",    "RXDA",  "RXDB", "RS1",
                             "RS2", "RS3", "RS4", "CS",  "R/W", "IACK", "RESET", "X1/CLK", "IP0", "IP1", "IP2",
                             "IP3", "IP4", "IP5", "TXDA", "TXDB", "OP0", "OP1", "OP2", "OP3", "OP4", "OP5",
                             "OP6", "OP7", "INTR", "DTACK", "X2", "VCC", "GND"};
static_assert(std::size(kPins) == 40 && X2 == 37);

// The data sheet's bus timing, in nanoseconds, at the maximum corner.
constexpr double kDataOut = 175, kDtack = 200, kRelease = 100, kSetup = 100, kSelect = 10, kOut = 300;
constexpr double kCrystal = 3686400;

// The baud rates of the clock select codes, for 3.6864 MHz: set 1 and set 2 by ACR bit 7. 0 is the
// counter/timer; -1 an input pin.
constexpr double kBauds[2][16] = {
    {50, 110, 134.5, 200, 300, 600, 1200, 1050, 2400, 4800, 7200, 9600, 38400, 0, -1, -1},
    {75, 110, 134.5, 150, 300, 600, 1200, 2000, 2400, 4800, 1800, 9600, 19200, 0, -1, -1},
};

// The events: what they are in the low bits, and the generation of their owner above, so that a stale one
// is known.
enum Event : std::uint32_t { TxBit = 0, RxBit = 2, Timer = 4, Measure = 5 };

class Duart : public Module {
  public:
    explicit Duart(const Params &) {}

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        fill_bus(D0, 8, Level::Z, 0);
        drive(INTR, Level::Z, 0);
        drive(DTACK, Level::Z, 0);
        drive(TXD(0), true, 0);
        drive(TXD(1), true, 0);
        for (int i = 0; i < 8; i++)
            drive(OP0 + i, true, 0);
        drive(X2, Level::Z, 0);
        sensitive(CS);
        sensitive(IACK);
        sensitive(RESET);
        sensitive(X1, Edge::Rise);
        sensitive(RXDA, Edge::Fall);
        sensitive(RXDB, Edge::Fall);
        for (int i = 0; i < 6; i++)
            sensitive(IP0 + i);
        for (int pin : {+RW, +RS1, RS1 + 1, RS1 + 2, RS1 + 3}) { // read only when CS falls; attached, so that
            sensitive(pin);                                   // their nets are kept
            sensitive(pin, Edge::None);
        }
        reset();
        ip_ = static_cast<std::uint8_t>(bus(IP0, 6));
    }

    void on_change() override {
        if (changed(X1) && bit(X1))
            measure();
        if (changed(RESET)) {
            if (!bit(RESET))
                reset();
        }
        for (int c = 0; c < 2; c++)
            if (changed(RXD(c)) && !bit(RXD(c)))
                start_bit(c);
        if (changed(IP0) || changed(IP0 + 1) || changed(IP0 + 2) || changed(IP0 + 3) || changed(IP0 + 4) ||
            changed(IP0 + 5))
            inputs();
        if (changed(CS) || changed(IACK)) {
            const bool selected = !bit(CS) && bit(RESET);
            const bool acknowledged = !bit(IACK) && intr_ && bit(CS);
            if ((selected || acknowledged) && !cycle_)
                begin_cycle(acknowledged);
            else if (!selected && !acknowledged && cycle_)
                end_cycle();
        }
    }

    void on_event(std::uint32_t tag) override {
        const std::uint32_t kind = tag & 7, gen = tag >> 3;
        switch (kind) {
        case TxBit:
        case TxBit + 1:
            if (gen == ch_[kind & 1].tx_gen)
                tx_bit(static_cast<int>(kind & 1));
            break;
        case RxBit:
        case RxBit + 1:
            if (gen == ch_[kind & 1].rx_gen)
                rx_bit(static_cast<int>(kind & 1));
            break;
        case Timer:
            if (gen == timer_gen_)
                timer_tick();
            break;
        default: break;
        }
    }

  private:
    struct Channel {
        std::uint8_t mr1 = 0, mr2 = 0, csr = 0;
        bool second = false; // the next MR access is to MR2
        bool rx_on = false, tx_on = false;
        // the receiver
        std::uint8_t fifo[3] = {}, errors[3] = {};
        int count = 0;
        bool overrun = false, breaking = false;
        bool receiving = false;
        int rx_pos = 0;
        std::uint16_t rx_shift = 0;
        std::uint32_t rx_gen = 0;
        // the transmitter
        std::uint8_t thr = 0;
        bool thr_full = false, shifting = false;
        std::uint32_t tx_shift = 0;
        int tx_bits = 0;
        std::uint32_t tx_gen = 0;
        bool send_break = false;
    };

    static int RXD(int c) { return RXDA + c; }
    static int TXD(int c) { return TXDA + c; }

    void reset() {
        for (int c = 0; c < 2; c++) {
            Channel &h = ch_[c];
            h = Channel{h.mr1, h.mr2, h.csr};
            h.rx_gen++, h.tx_gen++;
            drive(TXD(c), true, ns(kOut * k_));
        }
        imr_ = isr_ = acr_ = opcr_ = ipcr_ = 0;
        ivr_ = 0x0f;
        opr_ = 0;
        timer_on_ = false;
        timer_gen_++;
        ct_out_ = true;
        outputs();
        update_intr();
    }

    // ---- the clock on X1, measured over its first edges
    void measure() {
        if (edges_++ == 0)
            first_edge_ = now();
        if (edges_ == 33) {
            clock_ = (now() - first_edge_) / 32;
            sensitive(X1, Edge::None);
            for (int c = 0; c < 2; c++) // anything that started before
                if (ch_[c].shifting && ch_[c].tx_bits)
                    schedule(bit_time(c, false), tag(TxBit + c, ch_[c].tx_gen));
            if (timer_on_)
                timer_start();
        }
    }
    double hertz() const { return clock_ > 0 ? 1e9 / to_ns(clock_) : kCrystal; }
    static double to_ns(Time t) { return static_cast<double>(t) / static_cast<double>(1000); }

    // The time of a bit of channel `c`, for its receiver or transmitter.
    Time bit_time(int c, bool rx) {
        const int code = rx ? ch_[c].csr >> 4 : ch_[c].csr & 15;
        double baud = kBauds[acr_ >> 7][code] * hertz() / kCrystal;
        if (baud == 0) { // the counter/timer, as a clock of 16 times the rate
            const double period = timer_period();
            baud = period > 0 ? 1e9 / (2 * period) / 16 : 0;
        }
        if (baud <= 0) {
            warn("not-simulated", "a baud rate clocked from an input pin is not simulated; using 9600");
            baud = 9600;
        }
        return std::max<Time>(1, ns(1e9 / baud));
    }

    static std::uint32_t tag(std::uint32_t kind, std::uint32_t gen) { return kind | gen << 3; }

    // ---- the bus
    void begin_cycle(bool acknowledge) {
        cycle_ = true;
        if (acknowledge) {
            reading_ = true;
            drive_bus(D0, 8, ivr_, ns(kDataOut * k_));
            drive(DTACK, Level::Low, ns(kDtack * k_));
            return;
        }
        for (int i = 0; i < 4; i++)
            require(now() - changed_at(RS1 + i), ns(kSelect), "select-setup", "RS1 to RS4 changed too close to CS falling");
        reg_ = static_cast<int>(bus(RS1, 4));
        reading_ = bit(RW);
        if (reading_)
            drive_bus(D0, 8, read(reg_), ns(kDataOut * k_));
        drive(DTACK, Level::Low, ns(kDtack * k_));
    }

    void end_cycle() {
        cycle_ = false;
        if (reading_)
            fill_bus(D0, 8, Level::Z, ns(kRelease * k_));
        else
            write(reg_, static_cast<std::uint8_t>(sample(D0, 8, ns(kSetup), "write-setup",
                                                         "data was not stable before CS rose")));
        drive(DTACK, Level::Z, ns(kRelease * k_));
        update_intr();
    }

    std::uint8_t status(int c) const {
        const Channel &h = ch_[c];
        std::uint8_t s = (h.count > 0) | (h.count == 3) << 1 | (h.tx_on && !h.thr_full) << 2 |
                         (h.tx_on && !h.thr_full && !h.shifting) << 3 | h.overrun << 4;
        if (h.count)
            s |= h.errors[0];
        return s;
    }

    std::uint8_t read(int r) {
        const int c = r >> 3;
        switch (r) {
        case 0:
        case 8: {
            Channel &h = ch_[c];
            const std::uint8_t v = h.second ? h.mr2 : h.mr1;
            h.second = true;
            return v;
        }
        case 1:
        case 9: return status(c);
        case 3:
        case 11: {
            Channel &h = ch_[c];
            if (!h.count)
                return h.fifo[0];
            const std::uint8_t v = h.fifo[0];
            for (int i = 1; i < 3; i++)
                h.fifo[i - 1] = h.fifo[i], h.errors[i - 1] = h.errors[i];
            h.count--;
            update_isr();
            return v;
        }
        case 4: {
            const std::uint8_t v = static_cast<std::uint8_t>(ipcr_ | (ip_ & 15));
            ipcr_ = 0;
            isr_ &= ~0x80;
            update_intr();
            return v;
        }
        case 5: return isr_;
        case 6: return static_cast<std::uint8_t>(counter() >> 8);
        case 7: return static_cast<std::uint8_t>(counter());
        case 12: return ivr_;
        case 13: return static_cast<std::uint8_t>(0xc0 | ip_);
        case 14: // start counter
            timer_on_ = true;
            timer_start();
            return 0xff;
        case 15: // stop counter: in timer mode it only clears counter-ready
            isr_ &= ~0x08;
            if (!(acr_ & 0x40)) {
                count_left_ = counter();
                timer_on_ = false;
                timer_gen_++;
            }
            update_intr();
            return 0xff;
        default: return 0xff;
        }
    }

    void write(int r, std::uint8_t v) {
        const int c = r >> 3;
        switch (r) {
        case 0:
        case 8: {
            Channel &h = ch_[c];
            (h.second ? h.mr2 : h.mr1) = v;
            if (!h.second && (v & 0x18) == 0x18)
                warn("not-simulated", "multidrop mode is not simulated");
            if (h.second && (v & 0xc0))
                warn("not-simulated", "the channel modes other than normal are not simulated");
            if (h.second && (v & 0x30))
                warn("not-simulated", "the automatic RTS and CTS of MR2 are not simulated");
            h.second = true;
            break;
        }
        case 1:
        case 9: ch_[c].csr = v; break;
        case 2:
        case 10: command(c, v); break;
        case 3:
        case 11: {
            Channel &h = ch_[c];
            if (!h.tx_on)
                break; // the data sheet: ignored while the transmitter is off
            if (h.thr_full)
                warn("tx-overwrite", "data written while the transmit holding register was full");
            h.thr = v;
            h.thr_full = true;
            if (!h.shifting)
                load(c);
            break;
        }
        case 4:
            acr_ = v;
            if ((v & 0x70) != 0x60 && (v & 0x70) != 0x70 && (v & 0x70) != 0x30)
                warn("not-simulated", "the counter/timer clocked from IP2 or the transmitters is not simulated");
            if (timer_on_)
                timer_start();
            break;
        case 5: imr_ = v; break;
        case 6: ctur_ = v; break;
        case 7: ctlr_ = v; break;
        case 12: ivr_ = v; break;
        case 13:
            opcr_ = v;
            if ((v & 0xf3) != 0)
                warn("not-simulated", "the special functions of OP2 and OP4 to OP7 are not simulated");
            outputs();
            break;
        case 14: opr_ |= v, outputs(); break;
        case 15: opr_ &= ~v, outputs(); break;
        default: break;
        }
        update_isr();
    }

    void command(int c, std::uint8_t v) {
        Channel &h = ch_[c];
        switch (v >> 4 & 7) {
        case 1: h.second = false; break;
        case 2: // reset the receiver
            h.rx_on = false;
            h.count = 0;
            h.overrun = false;
            h.receiving = false;
            h.rx_gen++;
            break;
        case 3: // reset the transmitter
            h.tx_on = false;
            h.thr_full = h.shifting = false;
            h.tx_gen++;
            drive(TXD(c), true, ns(kOut * k_));
            break;
        case 4:
            h.overrun = false;
            for (std::uint8_t &e : h.errors)
                e = 0;
            break;
        case 5: isr_ &= static_cast<std::uint8_t>(~(c ? 0x40 : 0x04)); break;
        case 6:
            h.send_break = true;
            if (!h.shifting)
                drive(TXD(c), false, ns(kOut * k_));
            break;
        case 7:
            h.send_break = false;
            if (!h.shifting)
                drive(TXD(c), true, ns(kOut * k_));
            break;
        default: break;
        }
        if ((v & 3) == 1)
            h.rx_on = true;
        if ((v & 3) == 2) {
            h.rx_on = false;
        }
        if ((v & 12) == 4)
            h.tx_on = true;
        if ((v & 12) == 8)
            h.tx_on = false; // what is in the shift register still goes out
    }

    // ---- the transmitter
    int data_bits(int c) const { return 5 + (ch_[c].mr1 & 3); }
    bool with_parity(int c) const { return (ch_[c].mr1 & 0x18) != 0x10; }
    bool parity_bit(int c, std::uint8_t v) const {
        const std::uint8_t mr1 = ch_[c].mr1;
        if ((mr1 & 0x18) == 0x08) // forced
            return mr1 & 4;
        return ((std::popcount(static_cast<unsigned>(v & ((1 << data_bits(c)) - 1))) & 1) != 0) != ((mr1 & 4) != 0);
    }
    int stop_bits(int c) const { return (ch_[c].mr2 & 15) >= 8 ? 2 : 1; }

    void load(int c) {
        Channel &h = ch_[c];
        const int n = data_bits(c);
        std::uint32_t bits = static_cast<std::uint32_t>(h.thr & ((1 << n) - 1)) << 1;
        int count = 1 + n;
        if (with_parity(c))
            bits |= static_cast<std::uint32_t>(parity_bit(c, h.thr)) << count++;
        for (int i = 0; i < stop_bits(c); i++)
            bits |= 1u << count++;
        h.tx_shift = bits;
        h.tx_bits = count;
        h.thr_full = false;
        h.shifting = true;
        h.tx_gen++;
        tx_bit(c);
        update_isr();
    }

    void tx_bit(int c) {
        Channel &h = ch_[c];
        if (h.tx_bits == 0) {
            h.shifting = false;
            if (h.thr_full)
                load(c);
            else {
                drive(TXD(c), !h.send_break, ns(kOut * k_));
                update_isr();
            }
            return;
        }
        drive(TXD(c), h.tx_shift & 1, ns(kOut * k_));
        h.tx_shift >>= 1;
        h.tx_bits--;
        if (clock_ > 0)
            schedule(bit_time(c, false), tag(TxBit + c, h.tx_gen));
    }

    // ---- the receiver: the start bit is looked at in its middle, then each bit in its own
    void start_bit(int c) {
        Channel &h = ch_[c];
        if (!h.rx_on || h.receiving)
            return;
        h.receiving = true;
        h.rx_pos = 0;
        h.rx_shift = 0;
        h.rx_gen++;
        schedule(bit_time(c, true) / 2, tag(RxBit + c, h.rx_gen));
    }

    void rx_bit(int c) {
        Channel &h = ch_[c];
        const bool b = bit(RXD(c));
        const int n = data_bits(c), pos = h.rx_pos++;
        if (pos == 0 && b) { // noise, not a start bit
            h.receiving = false;
            return;
        }
        const int last = n + (with_parity(c) ? 1 : 0) + 1; // the stop bit
        if (pos > 0 && pos < last)
            h.rx_shift |= static_cast<std::uint16_t>(b << (pos - 1));
        if (pos < last) {
            schedule(bit_time(c, true), tag(RxBit + c, h.rx_gen));
            return;
        }
        h.receiving = false;
        const std::uint8_t v = static_cast<std::uint8_t>(h.rx_shift & ((1 << n) - 1));
        std::uint8_t errors = 0;
        if (with_parity(c) && ((h.rx_shift >> n & 1) != parity_bit(c, v)))
            errors |= 0x20;
        if (!b)
            errors |= v == 0 ? 0x80 : 0x40; // a break, or a framing error
        if (h.count == 3) {
            h.overrun = true;
            h.fifo[2] = v, h.errors[2] = errors; // the shift register overwrites the last
            warn("overrun", "a received character was lost");
        } else {
            h.fifo[h.count] = v, h.errors[h.count] = errors;
            h.count++;
        }
        update_isr();
        update_intr();
        if (!b) // a break: wait for the line to go high again before the next start bit
            h.receiving = false;
    }

    // ---- the counter/timer
    double source_ns() const { // a count, in nanoseconds
        const double period = 1e9 / hertz();
        return (acr_ & 0x10) ? period * 16 : period;
    }
    std::uint16_t preload() const { return static_cast<std::uint16_t>(ctur_ << 8 | ctlr_); }
    double timer_period() const { return preload() * source_ns(); } // half the square wave

    void timer_start() {
        timer_gen_++;
        timer_started_ = now();
        half_ = 0;
        if (clock_ <= 0)
            return;
        const double half = (acr_ & 0x40) ? timer_period() : (preload() ? preload() : 65536) * source_ns();
        if (half <= 0)
            return;
        schedule(std::max<Time>(1, ns(half)), tag(Timer, timer_gen_));
    }

    void timer_tick() {
        if (acr_ & 0x40) { // timer: the square wave, and counter-ready once a period
            ct_out_ = !ct_out_;
            if (++half_ % 2 == 0)
                isr_ |= 0x08;
            timer_started_ = now();
            schedule(std::max<Time>(1, ns(timer_period())), tag(Timer, timer_gen_));
        } else { // counter: zero, and it goes on from FFFF
            isr_ |= 0x08;
            ct_out_ = false;
            timer_started_ = now();
            schedule(std::max<Time>(1, ns(65536 * source_ns())), tag(Timer, timer_gen_));
        }
        outputs();
        update_intr();
    }

    std::uint16_t counter() const {
        if (!timer_on_)
            return count_left_;
        const double done = to_ns(now() - timer_started_) / source_ns();
        return static_cast<std::uint16_t>(static_cast<std::int64_t>(preload() - done));
    }

    // ---- the ports
    void inputs() {
        const auto now_ip = static_cast<std::uint8_t>(bus(IP0, 6));
        const std::uint8_t delta = (now_ip ^ ip_) & 15;
        ip_ = now_ip;
        if (!delta)
            return;
        ipcr_ |= static_cast<std::uint8_t>(delta << 4);
        if (acr_ & delta)
            isr_ |= 0x80;
        update_intr();
    }

    void outputs() {
        for (int i = 0; i < 8; i++) {
            bool high = !(opr_ >> i & 1);
            if (i == 3 && (opcr_ & 0x0c) == 0x04)
                high = ct_out_;
            if (high != op_[i] || !op_known_) {
                op_[i] = high;
                drive(OP0 + i, high, ns(kOut * k_));
            }
        }
        op_known_ = true;
    }

    // ---- the interrupts
    void update_isr() {
        std::uint8_t v = isr_ & 0xcc; // breaks, counter-ready and the inputs stay until cleared
        for (int c = 0; c < 2; c++) {
            const Channel &h = ch_[c];
            const bool tx = h.tx_on && !h.thr_full;
            const bool rx = (h.mr1 & 0x40) ? h.count == 3 : h.count > 0;
            v |= static_cast<std::uint8_t>((tx | rx << 1) << (4 * c));
        }
        isr_ = v;
        update_intr();
    }

    void update_intr() {
        const bool on = isr_ & imr_;
        if (on == intr_)
            return;
        intr_ = on;
        drive(INTR, on ? Level::Low : Level::Z, ns(kOut * k_));
    }

    double k_ = 1;
    Channel ch_[2];
    std::uint8_t imr_ = 0, isr_ = 0, acr_ = 0, opcr_ = 0, ipcr_ = 0, ivr_ = 0x0f, opr_ = 0, ctur_ = 0, ctlr_ = 0;
    std::uint8_t ip_ = 0;
    bool op_[8] = {}, op_known_ = false;
    bool intr_ = false, cycle_ = false, reading_ = false;
    int reg_ = 0;
    int edges_ = 0;
    Time first_edge_ = 0, clock_ = 0;
    bool timer_on_ = false, ct_out_ = true;
    std::uint32_t timer_gen_ = 0;
    Time timer_started_ = 0;
    int half_ = 0;
    std::uint16_t count_left_ = 0;
};

} // namespace

THESEUS_MODULE("mc68681", Duart, kPins)
