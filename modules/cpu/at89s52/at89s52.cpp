// AT89S52. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../mcs51.h"

namespace {

using theseus::Mcs51;

class Chip : public Mcs51 {
  public:
    explicit Chip(const theseus::Params &p) : Mcs51(p, {256, 8192, true, true, 33, Mcs51::kAuxr | Mcs51::kDp1 | Mcs51::kWatchdog}) {}
};

} // namespace

THESEUS_MODULE("at89s52", Chip, theseus::kMcs51Pins)
