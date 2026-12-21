// 87C51. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../mcs51.h"

namespace {

class Chip : public theseus::Mcs51 {
  public:
    explicit Chip(const theseus::Params &p) : Mcs51(p, {128, 4096, false, true, 12}) {}
};

} // namespace

THESEUS_MODULE("87c51", Chip, theseus::kMcs51Pins)
