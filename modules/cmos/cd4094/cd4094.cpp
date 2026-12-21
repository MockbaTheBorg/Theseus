// CD4094: an 8-stage shift register with a storage latch and three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4094B), at 5 V and slower or faster with VDD; the shortest delays are estimates.
#include "../../ttl/shiftlatch.h"
#include "theseus/cmos.h"

namespace {

const char *const kPins[] = {"STROBE", "DATA", "CP", "Q0", "Q1", "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "QS1", "QS2", "OE", "VDD", "VSS"};

class Chip : public theseus::ShiftLatch<theseus::Cd4000> {
  public:
    explicit Chip(const theseus::Params &)
        : ShiftLatch({{100, 300, 600}, {80, 230, 460}, {140, 420, 840}, {100, 290, 580}, {50, 140, 280}, {35, 100, 200}, 100, 60}) {}
};

} // namespace

THESEUS_MODULE("cd4094", Chip, kPins)
