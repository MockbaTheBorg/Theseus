// Z80 CTC, four counters and timers. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Behaviour and timing from the Zilog product specification PS0181, Z8430 and Z84C30.
#include <algorithm>
#include <stdexcept>
#include <string>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { D0 = 0, CS0 = 8, CS1, CE, M1, IORQ, RD, RESET, CLK, INT, IEI, IEO, TRG0 = 19, ZC0 = 23, VCC = 26, GND };
const char *const kPins[] = {"D0",  "D1",  "D2",  "D3",   "D4",   "D5",   "D6",   "D7",  "CS0", "CS1",
                             "CE",  "M1",  "IORQ", "RD",  "RESET", "CLK", "INT",  "IEI", "IEO", "CLK/TRG0",
                             "CLK/TRG1", "CLK/TRG2", "CLK/TRG3", "ZC/TO0", "ZC/TO1", "ZC/TO2", "VCC", "GND"};

struct Timing {
    const char *grade;
    double clock, channel, select, control, read, off, data_setup, vector, iei_low, iei_high, interrupt, trigger_setup,
        trigger_width, zero;
};
constexpr Timing kTiming[] = {
    {"4", 250, 160, 150, 115, 200, 110, 50, 160, 130, 160, 140, 210, 200, 190},
    {"6", 162, 100, 100, 70, 130, 90, 40, 110, 100, 110, 120, 150, 120, 140},
    {"8", 125, 50, 50, 40, 90, 40, 30, 80, 70, 70, 100, 110, 90, 100},
    {"10", 100, 35, 35, 35, 90, 40, 30, 80, 70, 70, 80, 90, 90, 80}};

class Ctc : public Module {
  public:
    explicit Ctc(const Params &p) {
        const std::string grade = p.str("grade", "8");
        const bool nmos = p.str("variant", "cmos") == "nmos";
        for (const Timing &t : kTiming)
            if (grade == t.grade && !(nmos && t.clock < 162))
                t_ = &t;
        if (!t_)
            throw std::runtime_error("z80-ctc: there is no grade '" + grade + "'" + (nmos ? " of the NMOS chip" : ""));
    }

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        for (int pin : {IORQ, IEI, RESET})
            sensitive(pin);
        for (int i = 0; i < 4; i++) // nothing counts before it has been programmed
            c_[i] = {};
        for (int i = 0; i < 3; i++)
            drive(ZC0 + i, false, 0);
        drive(IEO, bit(IEI), 0);
        held_ = !bit(RESET);
    }

    void on_change() override {
        if (changed(RESET)) {
            held_ = !bit(RESET);
            if (held_) {
                reset_at_ = now();
                reset();
            } else if (last_rise_) {
                require(now() - reset_at_, 3 * ns(t_->clock), "reset-width", "RESET was low for less than three clocks");
            }
        }
        if (held_)
            return;
        if (changed(IORQ))
            io_request();
        if (changed(RD))
            read_strobe();
        for (int i = 0; i < 4; i++)
            if (changed(TRG0 + i))
                trigger_pin(i);
        if (changed(CLK))
            clock_edge();
        if (changed(IEI))
            update_interrupts(ns((bit(IEI) ? t_->iei_high : t_->iei_low) * k_));
    }

  private:
    struct Channel {
        std::uint8_t control = 0;
        int constant = 256, count = 0;
        int prescaler = 0;       // clocks until the next step of a timer
        int edges = 0;           // trigger edges that wait for the clock
        int start_in = 0;        // clocks until a timer begins
        int pulse = 0;           // falling clock edges until ZC/TO ends
        Time edge_at = 0;
        bool running = false, waits_trigger = false, expects_constant = false;
        bool pending = false, under_service = false;

        bool interrupts() const { return control & 0x80; }
        bool counter() const { return control & 0x40; }
        int divide() const { return control & 0x20 ? 256 : 16; }
        bool rising() const { return control & 0x10; }
        bool by_trigger() const { return control & 0x08; }
    };

    void reset() {
        for (int i = 0; i < 4; i++) {
            c_[i] = {};
            sensitive(TRG0 + i, Edge::None);
            if (i < 3)
                drive(ZC0 + i, false, ns(t_->zero * k_));
        }
        armed_ = accepted_ = snooping_ = false;
        prefix_ = 0;
        sensitive(RD, Edge::None);
        float_bus();
        listen_to_clock();
        update_interrupts(0);
    }

    // ---- bus. Reads and writes are accepted on a rising edge of the clock.
    void io_request() {
        if (bit(IORQ)) {
            if (armed_ && !accepted_ && !bit(CE))
                warn("bus-clock", "IORQ ended before a rising edge of the clock, so nothing happened", 0, 1);
            armed_ = accepted_ = false;
            float_bus();
        } else if (!bit(M1)) {
            acknowledge();
        } else {
            armed_ = true;
        }
        listen_to_clock();
    }

    void accept() {
        if (now() - changed_at(IORQ) < ns(t_->control))
            return; // seen on the next edge
        if (bit(CE)) {
            armed_ = false; // another chip is meant
            return;
        }
        accepted_ = true;
        require(now() - changed_at(CE), ns(t_->select), "select-setup", "CE changed too close to the clock edge");
        require(now() - newest_change(CS0, 2), ns(t_->channel), "select-setup", "CS0 or CS1 changed too close to the clock edge");
        const int i = static_cast<int>(bus(CS0, 2));
        if (!bit(RD)) {
            const auto v = static_cast<std::uint8_t>(c_[i].count);
            drive_bus(D0, 8, v, 0, false);
            drive_bus(D0, 8, v, ns(t_->read * k_));
            driving_ = true;
        } else {
            write(i, static_cast<std::uint8_t>(
                         sample(D0, 8, ns(t_->data_setup), "write-setup", "data was not stable before the clock edge")));
        }
    }

    void float_bus() {
        if (driving_)
            fill_bus(D0, 8, Level::Z, ns(t_->off * k_));
        driving_ = false;
    }

    void write(int i, std::uint8_t v) {
        Channel &c = c_[i];
        if (c.expects_constant) {
            c.expects_constant = false;
            c.constant = v ? v : 256;
            if (!c.running && !c.waits_trigger) {
                c.count = c.constant;
                c.prescaler = c.divide();
                if (c.counter()) {
                    c.running = true;
                } else if (c.by_trigger()) {
                    c.waits_trigger = true;
                } else {
                    c.start_in = 3; // the second edge of the next machine cycle
                }
            }
        } else if (!(v & 1)) {
            if (i == 0)
                vector_ = v & 0xf8;
            else
                warn("vector", "the interrupt vector belongs to channel 0 only");
            return;
        } else {
            const bool slope_changed = (c.control ^ v) & 0x10, was_counter = c.counter();
            c.control = v;
            if (v & 2) {
                c.running = c.waits_trigger = false;
                c.start_in = c.edges = 0;
                if (c.pulse) {
                    c.pulse = 0;
                    drive(ZC0 + i, false, ns(t_->zero * k_));
                }
            } else if (slope_changed && (c.running || c.waits_trigger)) {
                trigger(c); // counts as an edge
            }
            if (c.counter() != was_counter)
                c.prescaler = c.divide();
            c.expects_constant = v & 4;
            if (!c.interrupts())
                c.pending = false;
            update_interrupts(0);
        }
        // Only counters, and timers that wait for their trigger, look at the pin.
        sensitive(TRG0 + i, c.counter() ? (c.running ? Edge::Both : Edge::None) : c.waits_trigger ? Edge::Both : Edge::None);
    }

    // ---- counting
    void trigger_pin(int i) {
        Channel &c = c_[i];
        const bool up = bit(TRG0 + i);
        if (c.edge_at)
            require(now() - c.edge_at, ns(t_->trigger_width), "trigger-width", "the pulse on CLK/TRG is too short");
        c.edge_at = now();
        if (up == c.rising())
            trigger(c);
    }
    void trigger(Channel &c) {
        c.edge_at = now();
        if (c.counter() || c.waits_trigger)
            c.edges++;
        listen_to_clock();
    }

    void zero(int i) {
        Channel &c = c_[i];
        c.count = c.constant;
        if (i < 3) {
            drive(ZC0 + i, true, ns(t_->zero * k_));
            c.pulse = 2;
        }
        if (c.interrupts()) {
            c.pending = true;
            update_interrupts(ns((t_->interrupt + (c.counter() ? 0 : t_->clock)) * k_));
        }
    }

    void count_clock(int i) {
        Channel &c = c_[i];
        if (c.start_in && !--c.start_in)
            c.running = true;
        else if (c.running && !c.counter() && !--c.prescaler) {
            c.prescaler = c.divide();
            if (!--c.count)
                zero(i);
        }
        if (c.edges && now() - c.edge_at >= ns(t_->trigger_setup * k_)) {
            c.edges = 0;
            if (c.waits_trigger) {
                c.waits_trigger = false;
                c.start_in = 1;
                sensitive(TRG0 + i, Edge::None);
            } else if (c.running && c.counter() && !--c.count) {
                zero(i);
            }
        }
    }

    void listen_to_clock() {
        bool rise = (armed_ && !accepted_) || snooping_, fall = false;
        for (const Channel &c : c_) {
            rise |= c.edges || c.start_in || (c.running && !c.counter());
            fall |= c.pulse;
        }
        if (!rise)
            last_rise_ = 0;
        sensitive(CLK, rise && fall ? Edge::Both : rise ? Edge::Rise : fall ? Edge::Fall : Edge::None);
    }

    void clock_edge() {
        if (bit(CLK)) {
            if (last_rise_)
                require(now() - last_rise_ + 1, ns(t_->clock), "clock", "the clock is too fast for this grade");
            last_rise_ = now();
            if (snooping_)
                opcode_ = static_cast<int>(bus(D0, 8));
            for (int i = 0; i < 4; i++)
                count_clock(i);
            if (armed_ && !accepted_)
                accept();
        } else {
            for (int i = 0; i < 3; i++)
                if (c_[i].pulse && !--c_[i].pulse)
                    drive(ZC0 + i, false, ns(t_->zero * k_));
        }
        listen_to_clock();
    }

    // ---- interrupts: channel 0 comes first
    bool serving() const {
        return std::any_of(std::begin(c_), std::end(c_), [](const Channel &c) { return c.under_service; });
    }
    int highest() const {
        for (int i = 0; i < 4 && !c_[i].under_service; i++)
            if (c_[i].pending)
                return i;
        return -1;
    }
    void update_interrupts(Time delay) {
        const bool waits = highest() >= 0, request = waits && bit(IEI);
        if (request != requesting_) {
            requesting_ = request;
            drive(INT, request ? Level::Low : Level::Z, delay);
        }
        // While ED is decoded, chips that only wait let the one under service see RETI.
        const bool enable = bit(IEI) && !serving() && (!waits || prefix_ == 0xed);
        if (enable != enable_out_) {
            enable_out_ = enable;
            drive(IEO, enable, ns((enable ? t_->iei_high : t_->iei_low) * k_));
        }
    }
    void acknowledge() {
        const int i = highest();
        if (i < 0 || !bit(IEI))
            return;
        const auto v = static_cast<std::uint8_t>(vector_ | i << 1);
        drive_bus(D0, 8, v, 0, false);
        drive_bus(D0, 8, v, ns(t_->vector * k_));
        driving_ = true;
        c_[i].pending = false;
        c_[i].under_service = true;
        prefix_ = 0;
        sensitive(RD);
        update_interrupts(0);
    }

    // While an interrupt is under service the chip reads the program along with the CPU, to see RETI.
    void read_strobe() {
        if (!bit(RD)) {
            snooping_ = !bit(M1) && bit(IORQ) && serving();
            opcode_ = -1;
        } else if (snooping_) {
            snooping_ = false;
            if (prefix_ == 0xed && opcode_ == 0x4d && bit(IEI)) {
                for (Channel &c : c_)
                    if (c.under_service) {
                        c.under_service = false;
                        break;
                    }
                if (!serving())
                    sensitive(RD, Edge::None);
            }
            prefix_ = serving() && prefix_ != 0xcb && prefix_ != 0xed ? opcode_ : 0; // CB ED is not a prefix
            update_interrupts(0);
        }
        listen_to_clock();
    }

    const Timing *t_ = nullptr;
    double k_ = 1;
    Channel c_[4];
    std::uint8_t vector_ = 0;
    bool held_ = false, armed_ = false, accepted_ = false, driving_ = false, snooping_ = false;
    bool requesting_ = false, enable_out_ = true;
    int opcode_ = -1, prefix_ = 0;
    Time last_rise_ = 0, reset_at_ = 0;
};

} // namespace

THESEUS_MODULE("z80-ctc", Ctc, kPins)
