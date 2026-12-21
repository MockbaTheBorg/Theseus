// Buffers with three-state outputs in two groups, each with its own enable that is active low: the 74LS244 and,
// inverting, the 74LS240 (two groups of four) and the 74LS368 (four and two). The pins are the inputs of both
// groups, then the outputs in the same order, then 1OE and 2OE. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class Buffers : public Module {
  public:
    struct Times {
        Delay data, on, off;
        bool invert;
        int first, second; // buffers in each group
    };
    explicit Buffers(const Times &t) : t_(t), n_(t.first + t.second) {}

    void start() override {
        sensitive(0, n_, Edge::Both);
        sensitive(2 * n_, 2, Edge::Both);
        for (int g = 0; g < 2; g++)
            show(g, 0, true);
    }

    void on_change() override {
        for (int g = 0; g < 2; g++) {
            if (changed(2 * n_ + g))
                show(g, (bit(2 * n_ + g) ? t_.off : t_.on).at(corner()), true);
            else
                show(g, t_.data.at(corner()), false);
        }
    }

  private:
    void show(int g, Time delay, bool all) {
        const int first = g ? t_.first : 0, count = g ? t_.second : t_.first;
        if (bit(2 * n_ + g)) {
            if (all)
                fill_bus(n_ + first, count, Level::Z, delay, DelayMode::Inertial);
            return;
        }
        for (int i = first; i < first + count; i++)
            if (all || changed(i))
                drive(n_ + i, bit(i) != t_.invert, delay);
    }

    Times t_;
    int n_;
};

inline constexpr const char *kBufferPins[] = {"1A1", "1A2", "1A3", "1A4", "2A1", "2A2", "2A3", "2A4", "1Y1", "1Y2", "1Y3",
                                              "1Y4", "2Y1", "2Y2", "2Y3", "2Y4", "1OE", "2OE", "VCC", "GND"};

} // namespace theseus
