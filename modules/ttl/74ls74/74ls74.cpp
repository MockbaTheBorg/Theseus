// 74LS74A: two D flip-flops with preset and clear. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS119); the shortest delays are estimates.
#include "../dff74.h"

namespace {

class Chip : public theseus::FlipFlops {
  public:
    explicit Chip(const theseus::Params &) : FlipFlops({{5, 13, 25}, {10, 25, 40}, 25, 20}) {}
};

} // namespace

THESEUS_MODULE("74ls74", Chip, theseus::kDffPins)
