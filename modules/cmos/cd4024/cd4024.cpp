// CD4024: ripple counter of seven stages. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4020B), whose times are those of the CD4040.
#include "../ripple4000.h"

namespace {

const char *const kPins[] = {"CLK", "RESET", "Q1", "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "VDD", "VSS"};

class Counter : public theseus::Ripple4000 {
  public:
    explicit Counter(const theseus::Params &) : Ripple4000(7, {1, 2, 3, 4, 5, 6, 7}) {}
};

} // namespace

THESEUS_MODULE("cd4024", Counter, kPins)
