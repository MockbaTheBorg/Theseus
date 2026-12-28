// 6532 RAM, I/O and timer. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the MCS6532 and R6532 datasheets (MOS Technology 1976, Rockwell 1987). The chip answers while PHI2 is
// high, when CS1 is high and CS2 low. RS low selects the 128 bytes of RAM, from A0 to A6. RS high selects the
// rest, from A0 to A4:
//
//   A2 low                 A1 A0: 0 port A, 1 its direction register, 2 port B, 3 its direction register
//   A2 high, write, A4     the timer: A1 A0 choose 1, 8, 64 or 1024 clocks a step, A3 enables its interrupt
//   A2 high, write, no A4  the edge of PA7 that sets its flag: A0 high for a rising one, A1 enables its interrupt
//   A2 high, read, A0 low  the timer, and A3 enables its interrupt
//   A2 high, read, A0 high the flags: bit 7 the timer, bit 6 PA7. Reading them clears the one of PA7
//
// The timer steps down once a clock after it is written, then once every interval. Past zero it sets its flag
// and goes on from FF once a clock, until it is read or written again. Reading port A gives the levels of its
// pins; port B gives what it drives on its outputs. Inputs have a pull-up inside. Reset clears the ports, their
// direction registers and both interrupt enables; it leaves the RAM and the timer as they are.
//
// Read data comes at most 340 ns after PHI2 rises (tCDR); a write is taken when PHI2 falls, with 100 ns of
// setup (tDSU).
#include <array>
#include <cstdint>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin { A0 = 0, D0 = 7, PA0 = 15, PB0 = 23, RS = 31, CS1, CS2, RW, PHI2, RES, IRQ, VCC, VSS };
const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5",  "A6",  "D0",   "D1",  "D2",  "D3",
                             "D4",  "D5",  "D6",  "D7",  "PA0", "PA1", "PA2", "PA3",  "PA4", "PA5", "PA6",
                             "PA7", "PB0", "PB1", "PB2", "PB3", "PB4", "PB5", "PB6",  "PB7", "RS",  "CS1",
                             "CS2", "RW",  "PHI2", "RES", "IRQ", "VCC", "VSS"};

class Riot : public Module {
  public:
    explicit Riot(const Params &) {}

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        for (auto &b : ram_)
            b = static_cast<std::uint8_t>(random());
        timer_ = static_cast<std::uint8_t>(random());
        sensitive(PHI2);
        sensitive(RES);
        sensitive(PA0 + 7);
        pa7_ = bit(PA0 + 7);
        reset();
    }

    void on_change() override {
        if (changed(RES) && !bit(RES))
            reset();
        if (changed(PA0 + 7)) {
            const bool v = bit(PA0 + 7);
            if (v != pa7_ && v == rising_edge_)
                pa7_flag_ = true;
            pa7_ = v;
            show_irq();
        }
        if (!changed(PHI2))
            return;
        if (bit(PHI2)) {
            reading_ = selected() && bit(RW);
            if (reading_)
                drive_bus(D0, 8, read(), ns(340 * k_));
            return;
        }
        if (reading_) {
            fill_bus(D0, 8, Level::Z, ns(30));
            reading_ = false;
        } else if (selected() && !bit(RW) && bit(RES)) {
            const auto v = static_cast<std::uint8_t>(
                sample(D0, 8, ns(100), "write-setup", "data was not stable before the end of the write"));
            if (write(v))
                return; // the timer was written: it steps from the next clock
        }
        tick();
    }

  private:
    bool selected() const { return bit(CS1) && !bit(CS2); }

    void reset() {
        ora_ = orb_ = ddra_ = ddrb_ = 0;
        timer_irq_ = pa7_irq_ = rising_edge_ = false;
        show_port(PA0, ora_, ddra_);
        show_port(PB0, orb_, ddrb_);
        show_irq();
    }

    std::uint8_t read() {
        const auto a = static_cast<unsigned>(bus(A0, 7));
        if (!bit(RS))
            return ram_[a];
        if (!(a & 4)) {
            switch (a & 3) {
            case 0: return static_cast<std::uint8_t>(bus(PA0, 8));
            case 1: return ddra_;
            case 2: return static_cast<std::uint8_t>((orb_ & ddrb_) | (bus(PB0, 8) & ~ddrb_));
            default: return ddrb_;
            }
        }
        if (!(a & 1)) {
            timer_irq_ = a & 8;
            if (timer_flag_) { // back to the interval it was written with
                timer_flag_ = false;
                count_ = interval_;
            }
            show_irq();
            return timer_;
        }
        const auto flags = static_cast<std::uint8_t>((timer_flag_ ? 0x80 : 0) | (pa7_flag_ ? 0x40 : 0));
        pa7_flag_ = false;
        show_irq();
        return flags;
    }

    // Whether the timer was written.
    bool write(std::uint8_t v) {
        const auto a = static_cast<unsigned>(bus(A0, 7));
        if (!bit(RS)) {
            ram_[a] = v;
            return false;
        }
        if (!(a & 4)) {
            switch (a & 3) {
            case 0: ora_ = v; show_port(PA0, ora_, ddra_); break;
            case 1: ddra_ = v; show_port(PA0, ora_, ddra_); break;
            case 2: orb_ = v; show_port(PB0, orb_, ddrb_); break;
            default: ddrb_ = v; show_port(PB0, orb_, ddrb_);
            }
            return false;
        }
        if (a & 16) {
            static constexpr int kIntervals[] = {1, 8, 64, 1024};
            interval_ = kIntervals[a & 3];
            timer_ = v;
            count_ = 1; // one step at the next clock
            timer_flag_ = false;
            timer_irq_ = a & 8;
            show_irq();
            return true;
        }
        pa7_irq_ = a & 2;
        rising_edge_ = a & 1;
        show_irq();
        return false;
    }

    void tick() {
        if (--count_ > 0)
            return;
        count_ = timer_flag_ ? 1 : interval_;
        if (timer_-- == 0) {
            timer_flag_ = true;
            count_ = 1;
            show_irq();
        }
    }

    void show_port(int first, std::uint8_t out, std::uint8_t ddr) {
        for (int i = 0; i < 8; i++) {
            if (ddr >> i & 1)
                drive(first + i, level(out >> i & 1), ns(1000 * k_));
            else
                drive(first + i, Level::High, ns(1000 * k_), Strength::Weak);
        }
    }
    void show_irq() {
        const bool low = (timer_flag_ && timer_irq_) || (pa7_flag_ && pa7_irq_);
        if (low != irq_low_)
            drive(IRQ, low ? Level::Low : Level::Z, ns(1000 * k_));
        irq_low_ = low;
    }

    double k_ = 0.6;
    std::array<std::uint8_t, 128> ram_{};
    std::uint8_t ora_ = 0, orb_ = 0, ddra_ = 0, ddrb_ = 0;
    std::uint8_t timer_ = 0;
    int interval_ = 1024, count_ = 1024;
    bool timer_flag_ = false, timer_irq_ = false;
    bool pa7_ = false, pa7_flag_ = false, pa7_irq_ = false, rising_edge_ = false;
    bool reading_ = false, irq_low_ = true;
};

} // namespace

THESEUS_MODULE("6532", Riot, kPins)
