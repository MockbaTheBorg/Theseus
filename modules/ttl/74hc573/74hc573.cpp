// 74HC573. The limits are from datasheets; the other corners are estimates.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../latch.h"

namespace {

class Chip : public theseus::Latch {
  public:
    explicit Chip(const theseus::Params &) : Latch({{6, 15, 30}, {6, 15, 30}, {5, 13, 30}, {5, 14, 30}, 16, 10}) {}
};

} // namespace

THESEUS_MODULE("74hc573", Chip, theseus::kLatchPins)
