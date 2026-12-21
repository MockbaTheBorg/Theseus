// CD4510: presettable BCD counter, up or down, with reset. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4510B); times as those of the CD4029. A high RESET clears it at once and wins over PE.
#include "../updown4000.h"

namespace {

const char *const kPins[] = {"PE",  "J1", "J2", "J3", "J4", "CI", "RESET", "U/D",
                             "CLK", "Q1", "Q2", "Q3", "Q4", "CO", "VDD",   "VSS"};

class Counter : public theseus::UpDown4000 {
  public:
    explicit Counter(const theseus::Params &) : UpDown4000(true) {}
};

} // namespace

THESEUS_MODULE("cd4510", Counter, kPins)
