// CD4013: two D flip-flops with set and reset. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4013B); the shortest delays are estimates.
#include "../flipflops4000.h"

namespace {

const char *const kPins[] = {"1D", "1CLK", "1S", "1R", "1Q", "1QN", "2D", "2CLK", "2S", "2R", "2Q", "2QN", "VDD", "VSS"};

class Chip : public theseus::FlipFlops4000 {
  public:
    explicit Chip(const theseus::Params &) : FlipFlops4000(false) {}
};

} // namespace

THESEUS_MODULE("cd4013", Chip, kPins)
