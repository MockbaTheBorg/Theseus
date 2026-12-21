// CD4020: ripple counter of fourteen stages; the second and third have no pins. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4020B), whose times are those of the CD4040.
#include "../ripple4000.h"

namespace {

const char *const kPins[] = {"CLK", "RESET", "Q1",  "Q4",  "Q5",  "Q6",  "Q7",  "Q8",
                             "Q9",  "Q10",   "Q11", "Q12", "Q13", "Q14", "VDD", "VSS"};

class Counter : public theseus::Ripple4000 {
  public:
    explicit Counter(const theseus::Params &) : Ripple4000(14, {1, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14}) {}
};

} // namespace

THESEUS_MODULE("cd4020", Counter, kPins)
