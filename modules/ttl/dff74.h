// Two D flip-flops with preset and clear, at the rising clock edge, as the 74LS74A and the 7474.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// PRE and CLR are active low and act at once; with both low, both outputs are high, and which one wins when they
// return together cannot be known.
#pragma once

#include "theseus/module.h"

namespace theseus {

inline const char *const kDffPins[] = {"1CLK", "1PRE", "1CLR", "1D", "1Q", "1QN", "2CLK", "2PRE",
                                      "2CLR", "2D", "2Q", "2QN", "VCC", "GND"};

class FlipFlops : public Module {
    enum { CLK, PRE, CLR, D, Q, QN }; // and six more for the second, then VCC and GND

  public:
    struct Times {
        Delay rise, fall;
        double pulse, setup; // nanoseconds: the shortest low clock, and D before the rising clock
    };
    explicit FlipFlops(const Times &t) : t_(t) {}

    void start() override {
        for (int f : {0, 6}) {
            for (int pin : {CLK, PRE, CLR})
                sensitive(f + pin);
            q_[f > 0] = random() & 1;
            show(f, 0, 0);
        }
    }

    void on_change() override {
        for (int f : {0, 6}) {
            bool &q = q_[f > 0];
            const bool set = !bit(f + PRE), clear = !bit(f + CLR);
            if (changed(f + PRE) || changed(f + CLR)) {
                if (both_[f > 0] && !set && !clear)
                    q = random() & 1;
                else if (set || clear)
                    q = set;
                both_[f > 0] = set && clear;
                show(f, t_.rise.at(corner()), t_.fall.at(corner()));
            }
            if (!changed(f + CLK))
                continue;
            if (!bit(f + CLK)) {
                fell_[f > 0] = now();
            } else if (!set && !clear && fell_[f > 0] >= 0) { // a clock that comes up high at power-on is no edge
                require(now() - fell_[f > 0], ns(t_.pulse), "clock-pulse", "the clock was low for too short a time");
                const bool d = sample(f + D, 1, ns(t_.setup), "setup", "D changed too close to the rising clock");
                if (d != q) {
                    q = d;
                    show(f, t_.rise.at(corner()), t_.fall.at(corner()));
                }
            }
        }
    }

  private:
    void show(int f, Time up, Time down) {
        const bool set = !bit(f + PRE), clear = !bit(f + CLR); // with both, both outputs are high
        const bool q = q_[f > 0] || set, qn = !q_[f > 0] || clear;
        drive(f + Q, q, q ? up : down);
        drive(f + QN, qn, qn ? up : down);
    }

    Times t_;
    Time fell_[2] = {-kSec, -kSec};
    bool q_[2] = {}, both_[2] = {};
};

} // namespace theseus
