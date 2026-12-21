// 8-stage shift registers with a storage latch and three-state outputs, as the 74HC4094 and CD4094. DATA enters
// the first stage at each rising edge of CP, and the stages move on. While STROBE is high the latch follows the
// stages; OE high shows the latch at Q0..Q7, OE low turns them off. QS1 is the last stage, and QS2 the same half a
// clock later, at the falling edge, for chains whose clock is slow. Both serial outputs stay on whatever OE does.
// `Base` is FixedTimes or Cd4000. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

template <class Base> class ShiftLatch : public Base {
  public:
    enum { STROBE, DATA, CP, Q0, QS1 = 11, QS2, OE, POWER, GROUND };
    struct Times {
        Delay qs1, qs2, clock, strobe, on, off;
        double pulse, setup; // nanoseconds
    };
    explicit ShiftLatch(const Times &t) : t_(t) {}

    void start() override {
        this->measure_supply(POWER, GROUND);
        this->sensitive(CP);
        this->sensitive(STROBE);
        this->sensitive(OE);
        stages_ = this->random() & 0xff, latch_ = this->random() & 0xff;
        if (this->bit(STROBE))
            latch_ = stages_;
        this->drive(QS1, (stages_ >> 7) != 0, 0);
        this->drive(QS2, (stages_ >> 7) != 0, 0);
        show(0);
    }

    void on_change() override {
        if (this->changed(CP)) {
            if (this->bit(CP)) {
                this->require(this->now() - edge_, this->limit(t_.pulse), "clock-pulse", "the clock was low for too short a time");
                const auto data = this->sample(DATA, 1, this->limit(t_.setup), "setup", "DATA changed too close to the rising clock");
                stages_ = ((stages_ << 1) | data) & 0xff;
                this->drive(QS1, (stages_ >> 7) != 0, this->at(t_.qs1));
                if (this->bit(STROBE)) {
                    latch_ = stages_;
                    show(this->at(t_.clock));
                }
            } else {
                this->drive(QS2, (stages_ >> 7) != 0, this->at(t_.qs2));
            }
            edge_ = this->now();
        }
        if (this->changed(STROBE) && this->bit(STROBE) && latch_ != stages_) {
            latch_ = stages_;
            show(this->at(t_.strobe));
        }
        if (this->changed(OE))
            show(this->at(this->bit(OE) ? t_.on : t_.off));
    }

  private:
    void show(Time delay) {
        if (this->bit(OE))
            this->drive_bus(Q0, 8, latch_, delay);
        else
            this->fill_bus(Q0, 8, Level::Z, delay);
    }

    Times t_;
    std::uint64_t stages_ = 0, latch_ = 0;
    Time edge_ = -kSec;
};

} // namespace theseus
