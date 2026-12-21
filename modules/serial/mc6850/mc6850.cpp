// MC6850 ACIA. SPDX-License-Identifier: AGPL-3.0-or-later
// Bus timing from the Motorola MC6850/MC68A50/MC68B50 datasheet; DCD as its status register and pin descriptions
// say: a rise of DCD is noted until the status and then the data are read, and DCD high holds the receiver.
#include <bit>
#include <utility>
#include <stdexcept>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { D0 = 0, RXD = 8, RXC, TXC, RTS, TXD, IRQ, CS0, CS2, CS1, RS, RW, E, DCD, CTS, VCC, GND };
const char *const kPins[] = {"D0",     "D1",  "D2",  "D3",  "D4",  "D5", "D6", "D7", "RXDATA", "RXCLK", "TXCLK", "RTS",
                             "TXDATA", "IRQ", "CS0", "CS2", "CS1", "RS", "RW", "E",  "DCD",    "CTS",   "VCC",   "GND"};

struct Timing {
    const char *grade;
    double setup, hold, e_high, e_low, data_out, data_setup;
};
constexpr Timing kTiming[] = {
    {"1", 80, 10, 450, 430, 290, 165}, {"a", 60, 10, 280, 280, 180, 80}, {"b", 40, 10, 220, 210, 150, 60}};

class Acia : public Module {
  public:
    explicit Acia(const Params &p) {
        std::string grade = p.str("grade", "b");
        for (const Timing &t : kTiming)
            if (grade == t.grade)
                t_ = &t;
        if (!t_)
            throw std::runtime_error("68b50: unknown grade '" + grade + "'");
    }

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        drive(RTS, true, 0);
        drive(TXD, true, 0);
        sensitive(E);
        sensitive(CTS);
        sensitive(DCD);
    }

    void on_change() override {
        if (changed(E)) {
            if (in(E) == Level::High)
                begin_cycle();
            else if (in(E) == Level::Low && cycle_)
                end_cycle();
        } else if (changed(RW) && cycle_ && now() - e_rise_ < ns(t_->setup)) {
            begin_cycle(); // R/W arrived late, but early enough to count
        }
        if (changed(DCD) && bit(DCD)) { // a lost carrier: noted, and the receiver starts anew
            dcd_ = true;
            if (receiving_)
                rx_idle();
        }
        if (changed(CTS) || changed(DCD))
            update_irq();
        if (changed(RXD))
            start_bit();
        if (changed(RXC))
            rx_clock();
        if (changed(TXC))
            tx_clock();
    }

  private:
    // ---- bus
    void begin_cycle() {
        if (changed(E)) {
            if (e_fall_ >= 0)
                require(now() - e_fall_, ns(t_->e_low), "e-low", "E low time is too short");
            e_rise_ = now();
        }
        cycle_ = bit(CS0) && bit(CS1) && !bit(CS2);
        if (!cycle_)
            return;
        sensitive(RW);
        for (int pin : {CS0, CS1, CS2})
            require(e_rise_ - changed_at(pin), ns(t_->setup), "select-setup", "chip selects changed too close to E rising");
        require(e_rise_ - changed_at(RS), ns(t_->setup), "rs-setup", "RS changed too close to E rising");
        require(e_rise_ - changed_at(RW), ns(t_->setup), "rw-setup", "R/W changed too close to E rising");
        read_ = bit(RW);
        data_reg_ = bit(RS);
        if (read_) {
            std::uint8_t v = data_reg_ ? rdr_ : status();
            if (!data_reg_)
                dcd_read_ = dcd_;
            drive_bus(D0, 8, v, 0, false);
            drive_bus(D0, 8, v, ns(t_->data_out * k_));
        } else {
            fill_bus(D0, 8, Level::Z, 0);
        }
    }

    void end_cycle() {
        cycle_ = false;
        sensitive(RW, Edge::None);
        e_fall_ = now();
        require(now() - e_rise_, ns(t_->e_high), "e-high", "E high time is too short");
        if (changed_at(RW) > e_rise_ + ns(t_->setup))
            warn("rw-hold", "R/W changed before E fell", changed_at(RW) - now(), ns(t_->hold));
        if (read_) {
            fill_bus(D0, 8, Level::Z, ns(50 * k_));
            if (data_reg_) {
                // A read of the status and then of the data clears the note of a lost carrier.
                if (std::exchange(dcd_read_, false))
                    dcd_ = false;
                rdrf_ = overrun_ = false;
                if (overrun_pending_) {
                    overrun_ = rdrf_ = true;
                    overrun_pending_ = false;
                }
            }
        } else {
            auto v = static_cast<std::uint8_t>(
                sample(D0, 8, ns(t_->data_setup), "write-setup", "data was not stable before E fell"));
            data_reg_ ? write_data(v) : write_control(v);
        }
        update_irq();
    }

    std::uint8_t status() const {
        bool cts = bit(CTS), dcd = bit(DCD);
        return (rdrf_ && !dcd) | (tdre_ && !cts) << 1 | (dcd_ || dcd) << 2 | cts << 3 | framing_ << 4 | overrun_ << 5 | parity_ << 6 |
               irq_ << 7;
    }

    void write_control(std::uint8_t v) {
        control_ = v;
        if ((v & 3) == 3) {
            initialized_ = true;
            rdrf_ = overrun_ = overrun_pending_ = framing_ = parity_ = dcd_ = dcd_read_ = false;
            tdre_ = true;
            tx_bits_ = tx_count_ = 0;
            receiving_ = false;
            sensitive(TXC, Edge::None);
            sensitive(RXC, Edge::None);
            sensitive(RXD, Edge::None);
            drive(TXD, true, ns(1000 * k_));
            return;
        }
        if (!initialized_) {
            warn("no-master-reset", "used without the master reset that the datasheet asks for after power-up");
            initialized_ = true;
            tdre_ = true;
        }
        divide_ = (v & 3) == 0 ? 1 : (v & 3) == 1 ? 16 : 64;
        int word = v >> 2 & 7;
        data_bits_ = word < 4 ? 7 : 8;
        use_parity_ = word != 4 && word != 5;
        odd_ = word & 1;
        stop_bits_ = (word < 2 || word == 4) ? 2 : 1;
        int tx = v >> 5 & 3;
        tx_irq_ = tx == 1;
        break_ = tx == 3;
        drive(RTS, tx == 2, ns(560 * k_));
        if (!tx_bits_ && !tx_count_)
            drive(TXD, !break_, ns(1000 * k_));
        if (!receiving_)
            sensitive(RXD, Edge::Fall);
    }

    void write_data(std::uint8_t v) {
        if (!initialized_ || (control_ & 3) == 3)
            return;
        if (!tdre_)
            warn("tx-overwrite", "data written while the transmit register was full");
        tdr_ = v;
        tdre_ = false;
        if (!tx_bits_ && !tx_count_) {
            load_shifter();
            sensitive(TXC, Edge::Fall);
        }
    }

    void update_irq() {
        bool irq = ((control_ & 0x80) && ((rdrf_ && !bit(DCD)) || overrun_ || dcd_)) || (tx_irq_ && tdre_ && !bit(CTS));
        if (irq == irq_)
            return;
        irq_ = irq;
        drive(IRQ, irq ? Level::Low : Level::Z, ns(700 * k_));
    }

    bool parity_of(std::uint8_t v) const { return (std::popcount(v) & 1) ^ odd_; }

    // ---- transmitter
    void load_shifter() {
        std::uint8_t v = tdr_ & (data_bits_ == 7 ? 0x7f : 0xff);
        tx_shift_ = v << 1; // start bit
        int n = 1 + data_bits_;
        if (use_parity_)
            tx_shift_ |= parity_of(v) << n++;
        for (int i = 0; i < stop_bits_; i++)
            tx_shift_ |= 1 << n++;
        tx_bits_ = n;
        tx_count_ = 0;
        tdre_ = true;
        update_irq();
    }

    void tx_clock() {
        if (tx_count_ == 0) {
            if (tx_bits_ == 0) {
                if (tdre_) {
                    sensitive(TXC, Edge::None);
                    return;
                }
                load_shifter();
            }
            drive(TXD, !break_ && (tx_shift_ & 1), ns(460 * k_));
            tx_shift_ >>= 1;
            tx_bits_--;
            tx_count_ = divide_;
        }
        tx_count_--;
    }

    // ---- receiver. The clock is ignored while the line is idle.
    void start_bit() {
        if (bit(DCD))
            return; // the receiver is held while the carrier is lost
        receiving_ = true;
        sensitive(RXD, Edge::None);
        sensitive(RXC, Edge::Rise);
        rx_count_ = divide_ == 1 ? 1 : divide_ / 2;
        rx_pos_ = 0;
        rx_shift_ = 0;
    }

    void rx_idle() {
        receiving_ = false;
        sensitive(RXC, Edge::None);
        sensitive(RXD, Edge::Fall);
    }

    void rx_clock() {
        if (--rx_count_)
            return;
        rx_count_ = divide_;
        bool b = bit(RXD);
        int pos = rx_pos_++;
        if (pos == 0) {
            if (b)
                rx_idle(); // noise, not a start bit
            return;
        }
        if (pos <= data_bits_) {
            rx_shift_ |= b << (pos - 1);
            return;
        }
        if (use_parity_ && pos == data_bits_ + 1) {
            rx_parity_bit_ = b;
            return;
        }
        rx_idle();
        if (rdrf_) {
            overrun_pending_ = true; // reported after the unread character is read
            warn("overrun", "a received character was lost");
        } else {
            rdr_ = rx_shift_;
            framing_ = !b;
            parity_ = use_parity_ && rx_parity_bit_ != parity_of(rx_shift_);
            rdrf_ = true;
        }
        update_irq();
    }

    const Timing *t_ = nullptr;
    double k_ = 1;
    Time e_rise_ = 0, e_fall_ = -1;
    bool cycle_ = false, read_ = false, data_reg_ = false;

    std::uint8_t control_ = 0, tdr_ = 0, rdr_ = 0;
    bool initialized_ = false, rdrf_ = false, tdre_ = false, framing_ = false, overrun_ = false,
         overrun_pending_ = false, parity_ = false, dcd_ = false, dcd_read_ = false, irq_ = false, tx_irq_ = false, break_ = false;
    int divide_ = 1, data_bits_ = 8, stop_bits_ = 1;
    bool use_parity_ = false, odd_ = false;

    unsigned tx_shift_ = 0;
    int tx_bits_ = 0, tx_count_ = 0;
    bool receiving_ = false, rx_parity_bit_ = false;
    std::uint8_t rx_shift_ = 0;
    int rx_count_ = 0, rx_pos_ = 0;
};

} // namespace

THESEUS_MODULE("68b50", Acia, kPins)
