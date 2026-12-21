// Two JK flip-flops with preset and clear that act at the falling clock edge, as the 74LS76A and the 74LS112A.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class JkFlipFlops : public Module {
  public:
    enum { CLK, PRE, CLR, J, K, Q, QN }; // and seven more for the second
    explicit JkFlipFlops(const Delay &delay) : times_(delay) {}

    void start() override {
        delay_ = times_.at(corner());
        for (int f : {0, 7}) {
            for (int pin : {CLK, PRE, CLR})
                sensitive(f + pin);
            q_[f > 0] = random() & 1;
            show(f, 0);
        }
    }

    void on_change() override {
        for (int f : {0, 7}) {
            bool &q = q_[f > 0];
            const bool set = !bit(f + PRE), clear = !bit(f + CLR);
            if (changed(f + PRE) || changed(f + CLR)) {
                if (both_[f > 0] && !set && !clear) // nobody knows which one wins
                    q = random() & 1;
                else if (set || clear)
                    q = set;
                both_[f > 0] = set && clear;
                show(f, delay_);
            }
            if (!changed(f + CLK))
                continue;
            if (bit(f + CLK)) {
                rise_[f > 0] = now();
            } else if (!set && !clear) {
                require(now() - rise_[f > 0], ns(20), "clock-pulse", "the clock was high for too short a time");
                const bool j = sample(f + J, 1, ns(20), "setup", "J changed too close to the falling clock");
                const bool k = sample(f + K, 1, ns(20), "setup", "K changed too close to the falling clock");
                q = q ? !k : j;
                show(f, delay_);
            }
        }
    }

  private:
    void show(int f, Time delay) {
        const bool set = !bit(f + PRE), clear = !bit(f + CLR); // with both, both outputs are high
        drive(f + Q, q_[f > 0] || set, delay);
        drive(f + QN, !q_[f > 0] || clear, delay);
    }

    Delay times_;
    Time delay_ = 0, rise_[2] = {-kSec, -kSec};
    bool q_[2] = {}, both_[2] = {};
};

inline constexpr const char *kJkPins[] = {"1CLK", "1PRE", "1CLR", "1J", "1K", "1Q", "1QN", "2CLK",
                                          "2PRE", "2CLR", "2J", "2K", "2Q", "2QN", "VCC", "GND"};

} // namespace theseus
