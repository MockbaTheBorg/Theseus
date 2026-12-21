// CD4040: ripple counter of twelve stages. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../ripple4000.h"

namespace {

const char *const kPins[] = {"CLK", "RESET", "Q1", "Q2", "Q3",  "Q4",  "Q5",  "Q6",
                             "Q7",  "Q8",    "Q9", "Q10", "Q11", "Q12", "VDD", "VSS"};

class Counter : public theseus::Ripple4000 {
  public:
    explicit Counter(const theseus::Params &) : Ripple4000(12, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}) {}
};

} // namespace

THESEUS_MODULE("cd4040", Counter, kPins)
