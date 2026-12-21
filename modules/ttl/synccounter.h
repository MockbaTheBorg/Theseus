// Synchronous 4-bit binary counters, as the 74LS161A (clear at once) and the 74LS163A (clear at the next clock).
// At the rising clock: a low LOAD takes A to D, else ENP and ENT both high count up. RCO is high while ENT is high
// and the count is 15. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class SyncCounter : public Module {
  public:
    enum { CLR, CLK, A, ENP = 6, LOAD, ENT, RCO, QA };
    struct Times {
        bool synchronous_clear;
        Delay clock, carry, enable, clear; // CLK to Q, CLK to RCO, ENT to RCO, CLR to Q
    };
    explicit SyncCounter(const Times &t) : t_(t) {}

    void start() override {
        sensitive(CLK);
        sensitive(CLR);
        sensitive(ENT);
        q_ = random() & 15;
        show(0, 0);
    }

    void on_change() override {
        if (changed(CLR) && !bit(CLR) && !t_.synchronous_clear && q_) {
            q_ = 0;
            show(t_.clear.at(corner()), t_.clear.at(corner()));
        }
        if (changed(CLK) && bit(CLK) && (t_.synchronous_clear || bit(CLR))) {
            const unsigned old = q_;
            if (!sample(CLR, 1, ns(20), "clear-setup", "CLR changed too close to the rising clock"))
                q_ = 0;
            else if (!sample(LOAD, 1, ns(25), "load-setup", "LOAD changed too close to the rising clock"))
                q_ = static_cast<unsigned>(sample(A, 4, ns(20), "setup", "data changed too close to the rising clock"));
            else if (sample(ENP, 1, ns(20), "enable-setup", "ENP changed too close to the rising clock") &&
                     sample(ENT, 1, ns(20), "enable-setup", "ENT changed too close to the rising clock"))
                q_ = (q_ + 1) & 15;
            if (q_ != old)
                show(t_.clock.at(corner()), t_.carry.at(corner()));
        }
        if (changed(ENT))
            drive(RCO, bit(ENT) && q_ == 15, t_.enable.at(corner()));
    }

  private:
    void show(Time delay, Time carry) {
        drive_bus(QA, 4, q_, delay);
        drive(RCO, bit(ENT) && q_ == 15, carry);
    }

    Times t_;
    unsigned q_ = 0;
};

inline constexpr const char *kSyncCounterPins[] = {"CLR", "CLK", "A",  "B",  "C",  "D",  "ENP", "LOAD", "ENT",
                                                   "RCO", "QA",  "QB", "QC", "QD", "VCC", "GND"};

} // namespace theseus
