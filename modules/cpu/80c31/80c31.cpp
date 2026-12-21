// 80C31. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../mcs51.h"

namespace {

class Chip : public theseus::Mcs51 {
  public:
    explicit Chip(const theseus::Params &p) : Mcs51(p, {128, 0, true, true, 16}) {}
};

} // namespace

THESEUS_MODULE("80c31", Chip, theseus::kMcs51Pins)
