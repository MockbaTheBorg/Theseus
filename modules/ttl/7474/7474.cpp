// 7474: two D flip-flops with preset and clear, standard TTL. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS119); the shortest delays are estimates.
#include "../dff74.h"

namespace {

class Chip : public theseus::FlipFlops {
  public:
    explicit Chip(const theseus::Params &) : FlipFlops({{6, 14, 25}, {10, 20, 40}, 37, 20}) {}
};

} // namespace

THESEUS_MODULE("7474", Chip, theseus::kDffPins)
