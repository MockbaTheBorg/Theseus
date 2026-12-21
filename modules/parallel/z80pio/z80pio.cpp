// Z80 PIO, parallel input and output. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Behaviour and timing from the Zilog "Z80 Family Data Book" (1989), pages 81 to 95.
#include <algorithm>
#include <stdexcept>
#include <string>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum {
    D0 = 0, BA = 8, CD, CE, M1, IORQ, RD, CLK, INT, IEI, IEO,
    PA0 = 18, ARDY = 26, ASTB, PB0 = 28, BRDY = 36, BSTB, VCC, GND
};
const char *const kPins[] = {"D0",  "D1",  "D2",   "D3",   "D4",  "D5",  "D6",  "D7",  "B/A",  "C/D",
                             "CE",  "M1",  "IORQ", "RD",   "CLK", "INT", "IEI", "IEO", "PA0",  "PA1",
                             "PA2", "PA3", "PA4",  "PA5",  "PA6", "PA7", "ARDY", "ASTB", "PB0", "PB1",
                             "PB2", "PB3", "PB4",  "PB5",  "PB6", "PB7", "BRDY", "BSTB", "VCC", "GND"};

struct Timing {
    const char *grade;
    double clock, select, read, off, data_setup, vector, iei_low, iei_high, ready_setup, ready_high, ready_low, strobe,
        strobe_setup, port, port_setup, port_on, port_off, match, strobe_int;
};
// The CMOS chips; the NMOS ones have the same limits, but there is no 8 MHz grade, and the 4 MHz
// grade takes 40 ns longer to present a vector.
constexpr Timing kTiming[] = {
    {"4", 250, 115, 380, 110, 50, 160, 130, 160, 200, 190, 140, 150, 220, 180, 230, 210, 180, 490, 440},
    {"6", 162, 70, 300, 70, 40, 120, 120, 150, 170, 170, 120, 120, 150, 160, 190, 180, 160, 430, 350},
    {"8", 125, 60, 200, 60, 30, 80, 70, 70, 140, 150, 100, 100, 120, 140, 140, 150, 140, 360, 290}};

enum Mode { Output, Input, Bidirectional, Control };

class Pio : public Module {
  public:
    explicit Pio(const Params &p) {
        const std::string grade = p.str("grade", "8");
        nmos_ = p.str("variant", "cmos") == "nmos";
        for (const Timing &t : kTiming)
            if (grade == t.grade && !(nmos_ && grade == "8"))
                t_ = &t;
        if (!t_)
            throw std::runtime_error("z80-pio: there is no grade '" + grade + "'" + (nmos_ ? " of the NMOS chip" : ""));
    }

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        sensitive(IORQ);
        sensitive(M1);
        sensitive(IEI);
        reset();
        drive(IEO, bit(IEI), 0);
    }

    void on_change() override {
        if (changed(IORQ))
            io_request();
        if (changed(RD))
            read_strobe();
        if (changed(CE) && selected_ && !bit(CE) && !bit(RD)) // decoded late
            read();
        if (changed(M1))
            fetch();
        if (changed(CLK))
            clock_edge();
        for (Port *p : {&a_, &b_}) {
            if (changed(p->strobe))
                strobe_change(*p);
            if (p->watching)
                for (int i = 0; i < 8; i++)
                    if (changed(p->data + i)) {
                        look_for_match(*p);
                        break;
                    }
        }
        if (changed(IEI))
            update_interrupts(ns((bit(IEI) ? t_->iei_high : t_->iei_low) * k_));
    }

  private:
    struct Port {
        int data, ready, strobe;
        Mode mode = Input;
        std::uint8_t output = 0, input = 0;
        std::uint8_t inputs = 0xff;  // mode 3: which pins are inputs
        std::uint8_t ignored = 0xff; // mode 3: which of them do not interrupt
        std::uint8_t vector = 0;
        bool all = false, active_high = false; // mode 3: when to interrupt
        bool expects_inputs = false, expects_mask = false; // the next control word
        bool enabled = false, enabling = false, pending = false, under_service = false;
        bool strobe_low = false;
        bool matched = false, watching = false;
        bool is_ready = false, ready_next = false, ready_waits = false; // the output follows the clock
        Time ready_asked = 0, strobe_fell = 0;
    };

    // ---- bus
    void io_request() {
        if (!bit(IORQ)) {
            if (!bit(M1)) {
                acknowledge();
                return;
            }
            selected_ = true;
            written_ = false;
            sensitive(RD);
            sensitive(CE);
            if (!bit(RD) && !bit(CE))
                read();
            listen_to_clock();
            return;
        }
        if (selected_) {
            if (written_ && !control_) {
                Port &p = *port_;
                show(p, ns(t_->port * k_));
                if (p.mode == Output || p.mode == Bidirectional)
                    set_ready(p, true);
            }
            if (reading_ && !control_ && is_input(*port_))
                set_ready(incoming(*port_), true);
            if (!written_ && !reading_ && !bit(CE))
                warn("write-clock", "IORQ ended before a rising edge of the clock, so nothing was written", 0, 1);
        }
        selected_ = reading_ = false;
        sensitive(CE, Edge::None);
        if (!serving())
            sensitive(RD, Edge::None);
        float_bus();
        listen_to_clock();
    }

    void select() {
        control_ = bit(CD);
        port_ = bit(BA) ? &b_ : &a_;
    }

    void read() {
        if (reading_ || written_)
            return;
        reading_ = true;
        select();
        Port &p = *port_;
        const auto pins = static_cast<std::uint8_t>(bus(p.data, 8));
        std::uint8_t v = p.output;
        if (control_)
            v = 0xff; // control registers cannot be read
        else if (p.mode == Control)
            v = static_cast<std::uint8_t>((pins & p.inputs) | (p.output & ~p.inputs));
        else if (is_input(p))
            v = p.mode == Input && !bit(p.strobe) ? pins : p.input;
        drive_bus(D0, 8, v, 0, false);
        drive_bus(D0, 8, v, ns(t_->read * k_));
        driving_ = true;
    }

    void write() {
        select();
        written_ = true;
        require(now() - std::max({changed_at(CD), changed_at(BA), changed_at(CE)}), ns(t_->select), "select-setup",
                "CE, C/D or B/A changed too close to the clock edge");
        const auto v = static_cast<std::uint8_t>(
            sample(D0, 8, ns(t_->data_setup), "write-setup", "data was not stable before the clock edge"));
        if (control_) {
            write_control(*port_, v);
            return;
        }
        port_->output = v;
        if (port_->is_ready && (port_->mode == Output || port_->mode == Bidirectional))
            set_ready(*port_, false);
    }

    void float_bus() {
        if (driving_)
            fill_bus(D0, 8, Level::Z, ns(t_->off * k_));
        driving_ = false;
    }

    void listen_to_clock() {
        const bool rise = (selected_ && !reading_ && !written_) || snooping_, fall = a_.ready_waits || b_.ready_waits;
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
            if (selected_ && !reading_ && !written_ && bit(RD) && now() - changed_at(IORQ) >= ns(t_->select)) {
                if (bit(CE))
                    selected_ = false; // another chip is meant
                else
                    write();
            }
        } else {
            for (Port *p : {&a_, &b_})
                if (p->ready_waits && (!p->ready_next || now() - p->ready_asked >= ns(t_->ready_setup))) {
                    p->ready_waits = false;
                    p->is_ready = p->ready_next;
                    drive(p->ready, p->is_ready, ns((p->is_ready ? t_->ready_high : t_->ready_low) * k_));
                }
        }
        listen_to_clock();
    }

    // ---- the ports
    bool is_input(const Port &p) const { return p.mode == Input || p.mode == Bidirectional; }
    // In mode 2 the handshake lines of port B belong to the input of port A.
    Port &incoming(Port &p) { return p.mode == Bidirectional ? b_ : p; }

    // Puts the output register on the pins that are outputs.
    void show(Port &p, Time delay) {
        for (int i = 0; i < 8; i++) {
            const bool out = p.mode == Output || (p.mode == Control && !(p.inputs >> i & 1)) ||
                             (p.mode == Bidirectional && !bit(p.strobe));
            drive(p.data + i, out ? level(p.output >> i & 1) : Level::Z, delay);
        }
    }

    void set_ready(Port &p, bool on) {
        if (p.ready_waits ? p.ready_next == on : p.is_ready == on)
            return;
        p.ready_waits = p.is_ready != on;
        p.ready_next = on;
        p.ready_asked = now();
        listen_to_clock();
    }

    void strobe_change(Port &p) {
        const bool up = bit(p.strobe);
        if (up && !p.strobe_low)
            return; // it was never low
        p.strobe_low = !up;
        if (up)
            require(now() - p.strobe_fell, ns(t_->strobe), "strobe-width", "the strobe pulse was too short");
        else
            p.strobe_fell = now();
        const bool takes = &p == &b_ && a_.mode == Bidirectional; // this strobe loads port A
        Port &target = takes ? a_ : p;
        if (!takes && p.mode == Bidirectional)
            show(p, ns((up ? t_->port_off : t_->port_on) * k_));
        if (!up)
            return;
        if (takes || p.mode == Input)
            target.input = static_cast<std::uint8_t>(
                sample(target.data, 8, ns(t_->port_setup), "port-setup", "port data was not stable before the strobe ended"));
        set_ready(p, false);
        request(p, t_->strobe_int);
    }

    void request(Port &p, double delay) {
        if (!p.enabled)
            return;
        p.pending = true;
        update_interrupts(ns(delay * k_));
    }

    // Mode 3: an interrupt occurs when the condition becomes true.
    void look_for_match(Port &p) {
        const auto care = static_cast<std::uint8_t>(p.inputs & ~p.ignored);
        const auto pins = static_cast<std::uint8_t>(bus(p.data, 8));
        const auto active = static_cast<std::uint8_t>((p.active_high ? pins : ~pins) & care);
        const bool match = care && (p.all ? active == care : active != 0);
        if (match && !p.matched)
            request(p, t_->match);
        p.matched = match;
    }

    void listen_to_pins(Port &p) {
        const bool blocked = &p == &b_ && a_.mode == Bidirectional; // port B then has to be polled
        const bool watch = p.mode == Control && p.enabled && !blocked;
        const auto care = static_cast<std::uint8_t>(watch ? p.inputs & ~p.ignored : 0);
        for (int i = 0; i < 8; i++)
            sensitive(p.data + i, care >> i & 1 ? Edge::Both : Edge::None);
        p.watching = watch;
        const bool handshake = p.mode != Control || blocked;
        sensitive(p.strobe, handshake ? Edge::Both : Edge::None);
        p.strobe_fell = now();
        p.strobe_low = handshake && !bit(p.strobe);
        if (watch)
            look_for_match(p);
    }

    void write_control(Port &p, std::uint8_t v) {
        if (p.expects_inputs) {
            p.expects_inputs = false;
            p.inputs = v;
            show(p, ns(t_->port * k_));
            listen_to_pins(p);
        } else if (p.expects_mask) {
            p.expects_mask = false;
            p.ignored = v;
            p.matched = false;
            listen_to_pins(p);
        } else if (!(v & 1)) {
            p.vector = v;
        } else if ((v & 15) == 15) {
            const auto mode = static_cast<Mode>(v >> 6);
            if (mode == Bidirectional && &p == &b_) {
                warn("mode", "port B has no bidirectional mode");
                return;
            }
            p.mode = mode;
            p.expects_inputs = mode == Control;
            p.ready_waits = false;
            p.is_ready = false;
            drive(p.ready, false, ns(t_->ready_low * k_));
            if (mode != Control)
                show(p, ns(t_->port * k_));
            for (Port *q : {&a_, &b_})
                listen_to_pins(*q);
            listen_to_clock();
        } else if ((v & 15) == 7) {
            p.all = v & 0x40;
            p.active_high = v & 0x20;
            p.expects_mask = v & 0x10;
            if (v & 0x10)
                p.pending = false;
            enable(p, v & 0x80);
        } else if ((v & 15) == 3) {
            enable(p, v & 0x80);
        }
    }

    // The port may interrupt after the next M1 only.
    void enable(Port &p, bool on) {
        p.enabling = on && !p.enabled;
        if (!on)
            p.enabled = false;
        listen_to_pins(p);
        update_interrupts(0);
    }

    // ---- interrupts
    bool serving() const { return a_.under_service || b_.under_service; }
    Port *highest() {
        if (a_.under_service)
            return nullptr;
        if (a_.pending && a_.enabled)
            return &a_;
        return !b_.under_service && b_.pending && b_.enabled ? &b_ : nullptr;
    }
    void update_interrupts(Time delay) {
        const bool waits = highest(), request = waits && bit(IEI);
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
        Port *p = highest();
        if (!p || !bit(IEI))
            return;
        const double vector = t_->vector + (nmos_ && t_->clock == 250 ? 40 : 0);
        drive_bus(D0, 8, p->vector, 0, false);
        drive_bus(D0, 8, p->vector, ns(vector * k_));
        driving_ = true;
        p->pending = false;
        p->under_service = true;
        prefix_ = 0;
        sensitive(RD);
        update_interrupts(0);
    }

    // While an interrupt is under service the chip reads the program along with the CPU, to see RETI.
    void read_strobe() {
        if (!bit(RD)) {
            if (selected_ && !bit(CE))
                read();
            snooping_ = !bit(M1) && bit(IORQ) && serving();
            opcode_ = -1;
        } else if (snooping_) {
            snooping_ = false;
            if (prefix_ == 0xed && opcode_ == 0x4d && bit(IEI)) {
                (a_.under_service ? a_ : b_).under_service = false;
                if (!serving())
                    sensitive(RD, Edge::None);
            }
            prefix_ = serving() && prefix_ != 0xcb && prefix_ != 0xed ? opcode_ : 0; // CB ED is not a prefix
            update_interrupts(0);
        }
        listen_to_clock();
    }

    void fetch() {
        if (!bit(M1)) {
            m1_fell_ = now();
            return;
        }
        // M1 without RD or IORQ is a reset.
        if (bit(RD) && bit(IORQ) && changed_at(RD) < m1_fell_ && changed_at(IORQ) < m1_fell_) {
            require(now() - m1_fell_, 2 * ns(t_->clock), "reset-width", "M1 was low for less than two clocks");
            reset();
            return;
        }
        for (Port *p : {&a_, &b_})
            if (p->enabling) {
                p->enabling = false;
                p->enabled = true;
                listen_to_pins(*p);
                update_interrupts(0);
            }
    }

    void reset() {
        for (Port *p : {&a_, &b_}) {
            const std::uint8_t vector = p->vector; // a reset does not touch it
            const int data = p->data, ready = p->ready, strobe = p->strobe;
            *p = Port{data, ready, strobe};
            p->vector = vector;
            fill_bus(data, 8, Level::Z, ns(t_->port * k_), DelayMode::Inertial);
            drive(ready, false, ns(t_->ready_low * k_));
            listen_to_pins(*p);
        }
        selected_ = reading_ = written_ = snooping_ = false;
        prefix_ = 0;
        float_bus();
        listen_to_clock();
        update_interrupts(0);
    }

    const Timing *t_ = nullptr;
    double k_ = 1;
    bool nmos_ = false;
    Port a_{PA0, ARDY, ASTB}, b_{PB0, BRDY, BSTB};
    Port *port_ = &a_;
    bool selected_ = false, control_ = false, reading_ = false, written_ = false, driving_ = false;
    bool requesting_ = false, enable_out_ = true, snooping_ = false;
    int opcode_ = -1, prefix_ = 0;
    Time last_rise_ = 0, m1_fell_ = 0;
};

} // namespace

THESEUS_MODULE("z80-pio", Pio, kPins)
