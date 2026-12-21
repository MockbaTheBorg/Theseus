// 74LS76A: two JK flip-flops with set and clear. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../jkflipflop.h"

namespace {

class Chip : public theseus::JkFlipFlops {
  public:
    explicit Chip(const theseus::Params &) : JkFlipFlops({6, 15, 20}) {}
};

} // namespace

THESEUS_MODULE("74ls76", Chip, theseus::kJkPins)
