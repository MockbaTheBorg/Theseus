// Analog multiplexers, as the 74HC4051 (one of eight), 74HC4052 (two of four) and 74HC4053 (three of two). The
// select inputs, then the enable that is active low, choose which switches are closed; the native code drives
// one internal pin for each switch, and the switches themselves are analog parts in module.json. A switch that
// opens does so faster than one that closes, so that the chip breaks before it makes. The pins are the module's
// own, and `control` is the first select input. The same code serves the CD4051 and CD4053; `Base` is FixedTimes
// or Cd4000. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

template <class Base> class AnalogMux : public Base {
  public:
    using Choice = unsigned (*)(unsigned select); // the switches that are closed for a select value
    struct Times {
        int control, selects, first_switch, switches, power, ground;
        Choice choice;
        Delay on, off;
    };
    explicit AnalogMux(const Times &t) : t_(t) {}

    void start() override {
        this->measure_supply(t_.power, t_.ground);
        this->sensitive(t_.control, t_.selects + 1, Edge::Both);
        update(0, 0, true);
    }

    void on_change() override { update(this->at(t_.on), this->at(t_.off), false); }

  private:
    void update(Time on, Time off, bool all) {
        const auto select = static_cast<unsigned>(this->bus(t_.control, t_.selects));
        const unsigned closed = this->bit(t_.control + t_.selects) ? 0 : t_.choice(select);
        for (int i = 0; i < t_.switches; i++) {
            const bool c = closed >> i & 1;
            if (c != (closed_ >> i & 1) || all)
                this->drive(t_.first_switch + i, c, c ? on : off);
        }
        closed_ = closed;
    }

    Times t_;
    unsigned closed_ = 0;
};

} // namespace theseus
