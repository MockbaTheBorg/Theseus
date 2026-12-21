// 74LS157: four switches with two inputs each. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../selector.h"

namespace {

class Chip : public theseus::Selector {
  public:
    explicit Chip(const theseus::Params &) : Selector({{3, 9, 14}, {6, 17, 27}, {5, 14, 21}, false}) {}
};

} // namespace

THESEUS_MODULE("74ls157", Chip, theseus::kSelectorPins)
