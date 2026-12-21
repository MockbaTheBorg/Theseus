// 74LS257B: four switches with two inputs each and three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS148); the shortest delays are estimates.
#include "../selector.h"

namespace {

class Chip : public theseus::Selector {
  public:
    explicit Chip(const theseus::Params &) : Selector({{4, 10, 15}, {7, 17, 24}, {8, 19, 30}, true}) {}
};

} // namespace

THESEUS_MODULE("74ls257", Chip, theseus::kSelectorOePins)
