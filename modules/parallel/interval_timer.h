// Programmable interval timers: the 8253 and the 82C54, which adds the read-back command.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The counters look at GATE on the rising edge of their clock and count on the falling one.
#pragma once

#include <algorithm>
#include <string>

#include "theseus/module.h"

namespace theseus {

inline const char *const kTimerPins[] = {"D0", "D1", "D2", "D3",   "D4",   "D5",   "D6",    "D7",    "A0",    "A1",   "CS",   "RD",
                             "WR", "CLK0", "CLK1", "CLK2", "GATE0", "GATE1", "GATE2", "OUT0", "OUT1", "OUT2", "VCC", "GND"};

class Timer : public Module {
    enum { D0 = 0, A0 = 8, A1, CS, RD, WR, CLK0, GATE0 = 16, OUT0 = 19, VCC = 22, GND };

  public:
    struct Model {
        bool read_back;                       // the 82C54's command 11xxxxxx
        double write_pulse, write_setup;      // nanoseconds, the shortest
        double access, release;               // from RD to data, and until it lets go
        double out_write, out_clock, clock;   // OUT after WR and after CLK; the shortest clock period
    };
    explicit Timer(const Model &m) : m_(m) {}

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        for (Counter &c : c_) { // everything is undefined until it has been programmed
            c = {};
            c.count = static_cast<int>(random() & 0xffff);
            c.out = random() & 1;
        }
        for (int i = 0; i < 3; i++)
            drive(OUT0 + i, c_[i].out, 0);
        sensitive(RD);
        sensitive(WR);
        sensitive(CS);
    }

    void on_change() override {
        for (int i = 0; i < 3; i++) {
            if (changed(GATE0 + i))
                gate_change(i);
            if (changed(CLK0 + i))
                clock_edge(i);
        }
        const bool write = !bit(CS) && !bit(WR), read = !bit(CS) && !bit(RD) && !write;
        if (write && !writing_)
            write_start_ = now();
        if (!write && writing_) {
            require(now() - write_start_, ns(m_.write_pulse), "write-pulse", "write pulse is too short");
            const auto v = static_cast<std::uint8_t>(
                sample(D0, 8, ns(m_.write_setup), "write-setup", "data was not stable before the end of the write"));
            const int address = static_cast<int>(bus(A0, 2));
            address == 3 ? write_control(v) : write_count(address, v);
        }
        writing_ = write;
        if (read && !reading_) {
            const int address = static_cast<int>(bus(A0, 2));
            if (address == 3) {
                fill_bus(D0, 8, Level::Z, 0); // the control register cannot be read
            } else {
                const std::uint8_t v = read_counter(c_[address]);
                drive_bus(D0, 8, v, 0, false);
                drive_bus(D0, 8, v, ns(m_.access * k_));
            }
        } else if (!read && reading_) {
            fill_bus(D0, 8, Level::Z, ns(m_.release * k_));
        }
        reading_ = read;
    }

  private:
    struct Counter {
        std::uint8_t control = 0; // the lower six bits of the control word
        bool programmed = false;
        int reload = 0, count = 0; // zero stands for the largest count
        int next = 0;              // the count register, being written
        bool second_write = false, second_read = false;
        bool null_count = true;    // the new count has not reached the counter
        bool load = false, load_ready = false;       // a written count waits for a whole clock pulse
        bool trigger = false, trigger_ready = false; // so does a rising GATE
        bool gate = false;         // as sampled on the rising edge
        bool counting = false, holding = false; // holding: mode 0 between two bytes
        bool armed = false;        // modes 1, 4 and 5 act at zero once per load
        bool out = false, high_half = true;
        int latched = -1, status = -1;
        Time rose = 0;

        int mode() const {
            const int m = control >> 1 & 7;
            return m > 5 ? m - 4 : m;
        }
        int access() const { return control >> 4 & 3; }
        bool bcd() const { return control & 1; }
        int modulus() const { return bcd() ? 10000 : 65536; }
        int coded(int v) const {
            return !bcd() ? v : v % 10 | v / 10 % 10 << 4 | v / 100 % 10 << 8 | v / 1000 % 10 << 12;
        }
        int decoded(int v) const {
            return !bcd() ? v : (v & 15) + (v >> 4 & 15) * 10 + (v >> 8 & 15) * 100 + (v >> 12 & 15) * 1000;
        }
    };

    void set_out(int i, bool v, double delay) {
        if (c_[i].out != v)
            drive(OUT0 + i, v, ns(delay * k_));
        c_[i].out = v;
    }

    // ---- bus
    void write_control(std::uint8_t v) {
        if (v >> 6 == 3) { // read back
            if (!m_.read_back)
                return; // the 8253 has no fourth counter and ignores it
            for (int i = 0; i < 3; i++)
                if (v >> (i + 1) & 1) {
                    if (!(v & 0x20))
                        latch(c_[i]);
                    if (!(v & 0x10) && c_[i].status < 0)
                        c_[i].status = c_[i].out << 7 | c_[i].null_count << 6 | c_[i].control;
                }
            return;
        }
        const int i = v >> 6;
        Counter &c = c_[i];
        if (!(v & 0x30)) {
            latch(c);
            return;
        }
        const int count = c.count;
        const bool out = c.out;
        c = {};
        c.control = v & 0x3f;
        c.programmed = true;
        c.count = count % c.modulus();
        c.out = out;
        c.gate = bit(GATE0 + i);
        set_out(i, c.mode() != 0, m_.out_write);
        sensitive(GATE0 + i);
        listen(i);
    }
    void latch(Counter &c) {
        if (c.latched < 0)
            c.latched = c.coded(c.count);
    }

    void write_count(int i, std::uint8_t v) {
        Counter &c = c_[i];
        if (!c.programmed) {
            warn("not-programmed", "a count was written before the control word");
            return;
        }
        if (c.access() == 3 && !c.second_write) {
            c.second_write = true;
            c.next = v;
            if (c.mode() == 0) { // the first byte stops the count
                c.holding = true;
                set_out(i, false, m_.out_write);
            }
            return;
        }
        c.next = c.access() == 1 ? v : c.access() == 2 ? v << 8 : c.next | v << 8;
        c.second_write = c.holding = false;
        c.reload = c.decoded(c.next) % c.modulus();
        c.null_count = true;
        const int m = c.mode();
        if ((m == 2 || m == 3) && c.reload == 1)
            warn("count", "modes 2 and 3 need a count of 2 or more");
        if (m == 0) {
            set_out(i, false, m_.out_write);
            c.counting = false;
        }
        // Mode 2 and 3 take a new count at the end of a cycle, modes 1 and 5 with the next trigger.
        if (m == 0 || m == 4 || ((m == 2 || m == 3) && !c.counting)) {
            c.load = true;
            c.load_ready = false;
        }
        listen(i);
    }

    std::uint8_t read_counter(Counter &c) {
        if (c.status >= 0) {
            const auto v = static_cast<std::uint8_t>(c.status);
            c.status = -1;
            return v;
        }
        const int v = c.latched >= 0 ? c.latched : c.coded(c.count);
        const bool high = c.access() == 2 || (c.access() == 3 && c.second_read);
        if (c.access() == 3)
            c.second_read = !c.second_read;
        if (c.access() != 3 || high)
            c.latched = -1;
        return static_cast<std::uint8_t>(high ? v >> 8 : v);
    }

    // ---- counting
    void listen(int i) {
        const Counter &c = c_[i];
        const bool active = c.programmed && (c.counting || c.load || c.trigger || c.trigger_ready || !c.out);
        sensitive(CLK0 + i, active ? Edge::Both : Edge::None);
    }

    void gate_change(int i) {
        Counter &c = c_[i];
        const int m = c.mode();
        if (bit(GATE0 + i)) {
            if (m != 0 && m != 4) {
                c.trigger = true;
                c.trigger_ready = false;
            }
        } else if (m == 2 || m == 3) {
            set_out(i, true, m_.out_clock);
        }
        listen(i);
    }

    void load(Counter &c) {
        c.count = c.reload;
        if (c.mode() == 3) {
            c.count &= ~1;
            c.high_half = true;
        }
        c.null_count = false;
        c.counting = c.armed = true;
    }

    void clock_edge(int i) {
        Counter &c = c_[i];
        if (bit(CLK0 + i)) {
            if (c.rose)
                require(now() - c.rose + 1, ns(m_.clock), "clock", "the clock is too fast for this chip");
            c.rose = now();
            c.gate = bit(GATE0 + i);
            c.load_ready = c.load;
            if (c.trigger) {
                c.trigger = false;
                c.trigger_ready = true;
            }
            return;
        }
        const int m = c.mode();
        const bool loads = c.load_ready || c.trigger_ready;
        if (loads) {
            const bool by_trigger = c.trigger_ready;
            c.load = c.load_ready = c.trigger_ready = false;
            load(c);
            if (m == 1)
                set_out(i, false, m_.out_clock);
            else if (by_trigger || m >= 2)
                set_out(i, true, m_.out_clock);
        } else if (c.counting && !c.holding && (m == 1 || m == 5 || c.gate)) {
            step(i, c, m);
        } else if (m >= 4) {
            set_out(i, true, m_.out_clock); // the strobe lasts one clock
        }
        if (!c.counting && !c.load)
            c.rose = 0;
        listen(i);
    }

    void step(int i, Counter &c, int m) {
        const int full = c.modulus();
        if (m == 2) {
            if (c.count == 1) {
                load(c);
                set_out(i, true, m_.out_clock);
            } else {
                c.count = (c.count + full - 1) % full;
                if (c.count == 1)
                    set_out(i, false, m_.out_clock);
            }
        } else if (m == 3) {
            // An odd count gives one clock more to the high half.
            if (c.count == (c.high_half && (c.reload & 1) ? 0 : 2)) {
                const bool high = !c.high_half;
                load(c);
                c.high_half = high;
                set_out(i, high, m_.out_clock);
            } else {
                c.count = (c.count + full - 2) % full;
            }
        } else {
            c.count = (c.count + full - 1) % full;
            const bool zero = c.count == 0 && c.armed;
            if (zero)
                c.armed = false;
            if (m < 2 ? zero : true)
                set_out(i, m < 2 || !zero, m_.out_clock);
        }
    }

    Model m_;
    double k_ = 1;
    Counter c_[3];
    Time write_start_ = 0;
    bool writing_ = false, reading_ = false;
};

} // namespace theseus
