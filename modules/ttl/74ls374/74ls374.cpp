// 74LS374: eight D flip-flops with three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS165); the shortest delays are estimates.
#include "../register.h"

namespace {

class Chip : public theseus::Register {
  public:
    explicit Chip(const theseus::Params &) : Register({{8, 19, 28}, {10, 21, 28}, {6, 15, 28}, 15, 20}) {}
};

} // namespace

THESEUS_MODULE("74ls374", Chip, theseus::kRegisterPins)
