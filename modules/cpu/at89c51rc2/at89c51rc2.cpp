// AT89C51RC2. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../mcs51.h"

namespace {

using theseus::Mcs51;

class Chip : public Mcs51 {
  public:
    explicit Chip(const theseus::Params &p) : Mcs51(p, {256, 32768, true, true, 40, Mcs51::kPhilips | Mcs51::kWatchdog | Mcs51::kWdtPrescaler | Mcs51::kPca | Mcs51::kX2, 1024}) {}
};

} // namespace

THESEUS_MODULE("at89c51rc2", Chip, theseus::kMcs51Pins)
