// What the CD4000 series has in common. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

#include "theseus/module.h"

namespace theseus {

// Datasheets of the CD4000 series give times at 5, 10 and 15 V, in proportions of about 1, 0.45 and 0.3.
// This is the factor for a supply in volts.
inline double cd4000_slowness(double volts) {
    return std::isfinite(volts) ? std::pow(std::clamp(volts, 2.0, 20.0) / 5, -1.1) : 1;
}

// A clocked chip of the series: times are written as those at 5 V.
class Cd4000 : public Module {
  protected:
    void measure_supply(int vdd, int vss) { // in start()
        began_ = now();
        vdd_ = vdd;
        vss_ = vss;
    }
    Time at(Delay d) { return static_cast<Time>(static_cast<double>(d.at(corner())) * slowness()); }
    Time limit(double nanoseconds) { return static_cast<Time>(static_cast<double>(ns(nanoseconds)) * slowness()); }
    // When a clock has changed, for checks of its width. The first levels after power-up do not count.
    Time edge_time() { return now() - began_ > kUs ? now() : -kSec; }

  private:
    double slowness() { // the supply may still be rising when the chip wakes up
        if (const double volts = voltage(vdd_) - voltage(vss_); volts != volts_) {
            volts_ = volts;
            slowness_ = cd4000_slowness(volts);
        }
        return slowness_;
    }

    double volts_ = 5, slowness_ = 1;
    int vdd_ = 0, vss_ = 0;
    Time began_ = 0;
};

} // namespace theseus
