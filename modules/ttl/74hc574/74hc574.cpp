// 74HC574: eight D flip-flops with three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The datasheet has only limits, at 4.5 V; the other corners are estimates.
#include "../register.h"

namespace {

class Chip : public theseus::Register {
  public:
    explicit Chip(const theseus::Params &) : Register({{6, 15, 32}, {5, 13, 28}, {5, 14, 30}, 15, 10}) {}
};

} // namespace

THESEUS_MODULE("74hc574", Chip, theseus::kRegisterPins)
