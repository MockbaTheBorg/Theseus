// Presettable up/down counters of the CD4000 series: the CD4029 (binary or decade, by B/D) and the CD4510
// (decade, with RESET in the place of B/D). While PE is high the jam inputs go straight through; else at the
// rising clock, while CI is low, it counts up when U/D is high and down when it is low. CO goes low at the last
// count, 9 or 15 going up and 0 going down, while CI is low, so that it can be the CI of the next counter.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/cmos.h"

namespace theseus {

class UpDown4000 : public Cd4000 {
  public:
    // BD is B/D on the CD4029 and RESET on the CD4510.
    enum { PE, J1, CI = 5, BD, UD, CLK, Q1, CO = 13, VDD, VSS };
    explicit UpDown4000(bool reset) : reset_(reset) {}

    void start() override {
        measure_supply(VDD, VSS);
        sensitive(PE, 9, Edge::Both);
        count_ = static_cast<unsigned>(random()) & 15;
        if (bit(PE))
            count_ = static_cast<unsigned>(bus(J1, 4));
        if (reset_ && bit(BD))
            count_ = 0;
        show(0, 0);
    }

    void on_change() override {
        if (reset_ && bit(BD)) { // RESET wins over all
            if (count_ || changed(BD)) {
                count_ = 0;
                show(at({70, 200, 400}), at({110, 320, 640}));
            }
        } else if (bit(PE)) { // the jam inputs go straight through
            count_ = static_cast<unsigned>(bus(J1, 4));
            show(at({100, 285, 570}), at({140, 400, 800}));
        } else if (changed(CLK) && bit(CLK)) {
            require(now() - edge_, limit(320), "clock-pulse", "the clock was low for too short a time");
            if (sample(CI, 3, limit(360), "setup", "CI, U/D, B/D or RESET changed too close to the rising clock") & 1) {
                edge_ = edge_time();
                return;
            }
            const bool up = bit(UD);
            if (binary())
                count_ = (count_ + (up ? 1 : 15)) & 15;
            else if (up)
                count_ = count_ == 9 ? 0 : (count_ + 1) & 15;
            else
                count_ = count_ == 0 ? 9 : count_ - 1;
            show(at({70, 200, 400}), at({110, 320, 640}));
        } else if (changed(CI) || changed(BD) || changed(UD)) {
            show(0, at({90, 265, 530}));
        }
        if (changed(CLK))
            edge_ = edge_time();
    }

  private:
    bool binary() { return !reset_ && bit(BD); }
    void show(Time outputs, Time carry) {
        if (count_ != shown_ || !outputs)
            drive_bus(Q1, 4, count_, outputs);
        shown_ = count_;
        const unsigned last = !bit(UD) ? 0 : binary() ? 15 : 9;
        drive(CO, bit(CI) || count_ != last, carry); // low at the last count
    }

    bool reset_;
    Time edge_ = -kSec;
    unsigned count_ = 0, shown_ = 16;
};

} // namespace theseus
