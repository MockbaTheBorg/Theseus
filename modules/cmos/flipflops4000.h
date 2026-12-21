// Two flip-flops of the CD4000 series with SET and RESET that are active high, clocked at the rising edge: the
// CD4013 (D) and CD4027 (J-K). SET and RESET act at once and win over the clock; both high make Q and QN both
// high. The pins of each flip-flop are D (or J and K), CLK, S, R, Q and QN; then VDD and VSS.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/cmos.h"

namespace theseus {

class FlipFlops4000 : public Cd4000 {
  public:
    explicit FlipFlops4000(bool jk) : inputs_(jk ? 2 : 1), width_(inputs_ + 5) {}

    void start() override {
        measure_supply(2 * width_, 2 * width_ + 1);
        for (int f = 0; f < 2; f++) {
            for (int pin : {clk(f), s(f), r(f)})
                sensitive(pin);
            q_[f] = random() & 1;
            show(f, 0);
        }
    }

    void on_change() override {
        for (int f = 0; f < 2; f++) {
            const int o = f * width_;
            if (bit(s(f)) || bit(r(f))) {
                if (changed(s(f)) || changed(r(f))) {
                    q_[f] = bit(s(f));
                    show(f, at(bit(r(f)) && !bit(s(f)) ? reset_ : set_));
                }
            } else if (changed(s(f)) || changed(r(f))) {
                show(f, at(set_)); // from both high back to one of them
                released_[f] = now();
            } else if (changed(clk(f)) && bit(clk(f))) {
                require(now() - fell_[f], limit(70), "clock-pulse", "the clock was low for too short a time");
                require(now() - released_[f], limit(40), "set-reset-setup", "the clock came too soon after S or R");
                const auto in = sample(o, inputs_, limit(40), "setup", "data changed too close to the rising clock");
                const bool next = inputs_ == 1 ? in != 0 : ((in & 1) && !q_[f]) || (!(in & 2) && q_[f]);
                if (next != q_[f]) {
                    q_[f] = next;
                    show(f, at(clock_));
                }
            } else if (changed(clk(f))) {
                fell_[f] = edge_time();
            }
        }
    }

  private:
    int clk(int f) const { return f * width_ + inputs_; }
    int s(int f) const { return clk(f) + 1; }
    int r(int f) const { return clk(f) + 2; }
    void show(int f, Time delay) {
        const bool both = bit(s(f)) && bit(r(f));
        drive(clk(f) + 3, q_[f] || both, delay);
        drive(clk(f) + 4, !q_[f] || both, delay);
    }

    static constexpr Delay clock_{50, 150, 300}, set_{50, 150, 300}, reset_{65, 200, 400};
    int inputs_, width_;
    bool q_[2] = {};
    Time fell_[2] = {-kSec, -kSec}, released_[2] = {-kSec, -kSec};
};

} // namespace theseus
