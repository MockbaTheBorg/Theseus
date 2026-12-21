// CD4029: presettable counter, up or down, binary or decade. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../updown4000.h"

namespace {

const char *const kPins[] = {"PE",  "J1", "J2", "J3", "J4", "CI", "B/D", "U/D",
                             "CLK", "Q1", "Q2", "Q3", "Q4", "CO", "VDD", "VSS"};

class Counter : public theseus::UpDown4000 {
  public:
    explicit Counter(const theseus::Params &) : UpDown4000(false) {}
};

} // namespace

THESEUS_MODULE("cd4029", Counter, kPins)
