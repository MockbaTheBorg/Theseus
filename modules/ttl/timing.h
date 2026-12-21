// Times of chips whose delays do not depend much on the supply, as 74HC and 74LS chips, written so that the same
// code can serve a CD4000 chip, whose base class Cd4000 has the same three functions and scales them with VDD.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class FixedTimes : public Module {
  protected:
    void measure_supply(int, int) {}
    Time at(Delay d) { return d.at(corner()); }
    Time limit(double nanoseconds) { return ns(nanoseconds); }
};

} // namespace theseus
