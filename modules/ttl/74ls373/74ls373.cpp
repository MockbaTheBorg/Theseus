// 74LS373. The limits are from datasheets; the other corners are estimates.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../latch.h"

namespace {

class Chip : public theseus::Latch {
  public:
    explicit Chip(const theseus::Params &) : Latch({{5, 12, 18}, {8, 19, 30}, {6, 17, 36}, {5, 14, 25}, 15, 5}) {}
};

} // namespace

THESEUS_MODULE("74ls373", Chip, theseus::kLatchPins)
