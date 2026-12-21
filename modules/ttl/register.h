// Eight D flip-flops with three-state outputs, as the 74LS374 and the 74HC574. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class Register : public Module {
  public:
    enum { D0, Q0 = 8, CLK = 16, OE };
    struct Times {
        Delay clock, on, off;  // CLK to Q, and the outputs
        double pulse, setup;   // nanoseconds
    };
    explicit Register(const Times &t) : t_(t) {}

    void start() override {
        sensitive(CLK);
        sensitive(OE);
        data_ = random() & 0xff;
        enable(0);
    }

    void on_change() override {
        if (changed(CLK)) {
            if (bit(CLK)) {
                require(now() - edge_, ns(t_.pulse), "clock-pulse", "the clock was low for too short a time");
                data_ = sample(D0, 8, ns(t_.setup), "setup", "data changed too close to the rising clock");
                if (!bit(OE))
                    drive_bus(Q0, 8, data_, t_.clock.at(corner()));
            }
            edge_ = now();
        }
        if (changed(OE))
            enable(bit(OE) ? t_.off.at(corner()) : t_.on.at(corner()));
    }

  private:
    void enable(Time delay) {
        if (bit(OE))
            fill_bus(Q0, 8, Level::Z, delay);
        else
            drive_bus(Q0, 8, data_, delay);
    }

    Times t_;
    Time edge_ = -kSec;
    std::uint64_t data_ = 0;
};

inline constexpr const char *kRegisterPins[] = {"D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "Q0", "Q1",
                                                "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "CLK", "OE", "VCC", "GND"};

} // namespace theseus
