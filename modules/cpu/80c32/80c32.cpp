// 80C32. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../mcs51.h"

namespace {

class Chip : public theseus::Mcs51 {
  public:
    explicit Chip(const theseus::Params &p) : Mcs51(p, {256, 0, true, false, 16}) {}
};

} // namespace

THESEUS_MODULE("80c32", Chip, theseus::kMcs51Pins)
