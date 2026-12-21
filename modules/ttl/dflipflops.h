// D flip-flops with a common clock and a common clear that is active low, as the 74LS174 (six), the 74LS175
// (four, with inverted outputs too) and the 74LS273 (eight). The pins are D1 to Dn, Q1 to Qn, then QN1 to QNn when
// there are any, CLK and CLR. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class DFlipFlops : public Module {
  public:
    struct Times {
        int count;
        bool inverted; // has QN outputs
        Delay clock, clear;
        double pulse, setup; // nanoseconds
    };
    explicit DFlipFlops(const Times &t) : t_(t), clk_(t.count * (t.inverted ? 3 : 2)), clr_(clk_ + 1) {}

    void start() override {
        sensitive(clk_);
        sensitive(clr_);
        data_ = random() & ((1ull << t_.count) - 1);
        show(0);
    }

    void on_change() override {
        if (changed(clr_)) {
            if (!bit(clr_)) {
                data_ = 0;
                show(t_.clear.at(corner()));
            } else {
                released_ = now();
            }
        }
        if (changed(clk_)) {
            if (bit(clk_) && bit(clr_)) {
                require(now() - fell_, ns(t_.pulse), "clock-pulse", "the clock was low for too short a time");
                require(now() - released_, ns(t_.setup), "clear-setup", "the clock came too soon after the clear");
                const std::uint64_t d = sample(0, t_.count, ns(t_.setup), "setup", "data changed too close to the rising clock");
                if (d != data_) {
                    data_ = d;
                    show(t_.clock.at(corner()));
                }
            } else if (!bit(clk_)) {
                fell_ = now();
            }
        }
    }

  private:
    void show(Time delay) {
        drive_bus(t_.count, t_.count, data_, delay);
        if (t_.inverted)
            drive_bus(2 * t_.count, t_.count, ~data_ & ((1ull << t_.count) - 1), delay);
    }

    Times t_;
    int clk_, clr_;
    std::uint64_t data_ = 0;
    Time fell_ = -kSec, released_ = -kSec;
};

} // namespace theseus
