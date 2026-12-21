// CD4027: two J-K flip-flops with set and reset. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4027B); the shortest delays are estimates.
#include "../flipflops4000.h"

namespace {

const char *const kPins[] = {"1J", "1K", "1CLK", "1S", "1R", "1Q", "1QN", "2J", "2K", "2CLK", "2S", "2R", "2Q", "2QN", "VDD", "VSS"};

class Chip : public theseus::FlipFlops4000 {
  public:
    explicit Chip(const theseus::Params &) : FlipFlops4000(true) {}
};

} // namespace

THESEUS_MODULE("cd4027", Chip, kPins)
