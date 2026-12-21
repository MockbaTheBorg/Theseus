// Chips whose outputs are a function of their inputs alone, such as decoders, adders and comparators. The pins are
// the inputs, then the outputs; `outputs` gives each output's bit of the function's result, from bit 0 up. An open
// input reads high, as in any TTL chip; open collector outputs let go when high. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class Combinational : public Module {
  public:
    using Function = std::uint64_t (*)(std::uint64_t inputs);
    struct Times {
        int inputs, outputs;
        Function function;
        Delay delay;
        std::uint64_t open_collector = 0; // the outputs that only pull low
    };
    explicit Combinational(const Times &t) : t_(t) {}

    void start() override {
        sensitive(0, t_.inputs, Edge::Both);
        show(0, true);
    }

    void on_change() override { show(t_.delay.at(corner()), false); }

  private:
    void show(Time delay, bool all) {
        std::uint64_t in = 0;
        for (int i = 0; i < t_.inputs; i++)
            in |= std::uint64_t(bit(i)) << i;
        const std::uint64_t out = t_.function(in);
        for (int i = 0; i < t_.outputs; i++)
            if (all || ((out ^ shown_) >> i & 1)) {
                const bool high = out >> i & 1;
                if (t_.open_collector >> i & 1)
                    drive(t_.inputs + i, high ? Level::Z : Level::Low, delay);
                else
                    drive(t_.inputs + i, high, delay);
            }
        shown_ = out;
    }

    Times t_;
    std::uint64_t shown_ = 0;
};

} // namespace theseus
