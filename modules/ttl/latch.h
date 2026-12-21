// Eight transparent latches with three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class Latch : public Module {
  public:
    enum { D0, Q0 = 8, LE = 16, OE };
    struct Times {
        Delay data, enable, on, off; // D to Q, LE to Q, and the outputs
        double pulse, setup;         // nanoseconds
    };
    explicit Latch(const Times &t) : t_(t) {}

    void start() override {
        data_ = random() & 0xff;
        sensitive(LE);
        sensitive(OE);
        follow();
        output(0);
    }

    void on_change() override {
        if (changed(LE)) {
            if (!bit(LE)) {
                // Only the end of a pulse that was driven high is checked; a floating enable that becomes low
                // just keeps what it had.
                if (opened_) {
                    require(now() - rise_, ns(t_.pulse), "latch-pulse", "the enable pulse was too short");
                    data_ = sample(D0, 8, ns(t_.setup), "setup", "data changed too close to the end of the enable pulse");
                }
                opened_ = false;
            } else {
                rise_ = now();
                opened_ = is_valid(in(LE));
            }
            follow();
        }
        if (bit(LE)) {
            const std::uint64_t v = bus(D0, 8);
            if (v != data_ || changed(LE)) {
                data_ = v;
                if (!bit(OE))
                    drive_bus(Q0, 8, data_, (changed(LE) ? t_.enable : t_.data).at(corner()));
            }
        }
        if (changed(OE))
            output(bit(OE) ? t_.off.at(corner()) : t_.on.at(corner()));
    }

  private:
    void follow() {
        sensitive(D0, 8, bit(LE) ? Edge::Both : Edge::None);
        if (bit(LE))
            data_ = bus(D0, 8);
    }
    void output(Time delay) {
        if (bit(OE))
            fill_bus(Q0, 8, Level::Z, delay);
        else
            drive_bus(Q0, 8, data_, delay);
    }

    Times t_;
    std::uint64_t data_ = 0;
    Time rise_ = -kSec;
    bool opened_ = false;
};

inline constexpr const char *kLatchPins[] = {"D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "Q0", "Q1",
                                             "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "LE", "OE", "VCC", "GND"};

} // namespace theseus
