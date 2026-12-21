// CD4046: phase comparators, and the flip-flop of the oscillator. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Two current sources in module.json copy the currents of R1 and R2. They charge the capacitor between C1A and C1B,
// one side at a time, while the other side is at ground.
#include <algorithm>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum { SIGIN, COMP, INH, PC1, PC2, PCP, VCOUT, VCOIN, DEMO, C1A, C1B, R1, R2, ZEN, VDD, VSS, SIG, HA, HB, UA, UB, LA, LB };
const char *const kPins[] = {"SIGIN", "COMPIN", "INH", "PC1", "PC2", "PCP", "VCOUT", "VCOIN", "DEMO", "C1A", "C1B",
                             "R1", "R2", "ZEN", "VDD", "VSS", "SIG", "HA", "HB", "UA", "UB", "LA", "LB"};

class Pll : public Module {
  public:
    explicit Pll(const Params &) {}

    void start() override {
        // At 5 V; the chip is faster at 10 and 15 V.
        delay_ = Delay{60, 120, 250}.at(corner());
        for (int pin : {SIG, COMP, INH, HA, HB})
            sensitive(pin);
        sig_ = is_high(in(SIG)), comp_ = bit(COMP);
        oscillate(0);
        compare(0);
    }

    void on_change() override {
        if (changed(HA) || changed(HB) || changed(INH)) {
            if (is_high(in(first_ ? HA : HB)))
                first_ = !first_;
            oscillate(delay_ / 2);
        }
        if (changed(SIG) || changed(COMP)) {
            const bool sig = is_high(in(SIG)), comp = bit(COMP);
            if (sig && !sig_)
                lead_ = std::min(lead_ + 1, 1);
            if (comp && !comp_)
                lead_ = std::max(lead_ - 1, -1);
            sig_ = sig, comp_ = comp;
            compare(delay_);
        }
    }

  private:
    void oscillate(Time t) {
        const bool on = !bit(INH, false);
        drive(UA, on && first_, t);
        drive(UB, on && !first_, t);
        drive(LA, !on || !first_, t);
        drive(LB, !on || first_, t);
        drive(VCOUT, on && first_, t);
    }
    void compare(Time t) {
        drive(PC1, sig_ != comp_, t);
        drive(PC2, lead_ > 0 ? Level::High : lead_ < 0 ? Level::Low : Level::Z, t);
        drive(PCP, lead_ == 0, t);
    }

    Time delay_ = 0;
    bool first_ = true, sig_ = false, comp_ = false;
    int lead_ = 0; // of the signal, in edges
};

} // namespace

THESEUS_MODULE("cd4046", Pll, kPins)
