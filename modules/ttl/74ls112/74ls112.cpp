// 74LS112A: two JK flip-flops with set and clear. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS011): the same flip-flops as the 74LS76A, with other pins.
#include "../jkflipflop.h"

namespace {

class Chip : public theseus::JkFlipFlops {
  public:
    explicit Chip(const theseus::Params &) : JkFlipFlops({6, 15, 20}) {}
};

} // namespace

THESEUS_MODULE("74ls112", Chip, theseus::kJkPins)
