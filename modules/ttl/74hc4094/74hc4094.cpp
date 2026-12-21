// 74HC4094: an 8-stage shift register with a storage latch and three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SCHS211F), at 4.5 V; the shortest delays are estimates.
#include "../shiftlatch.h"
#include "../timing.h"

namespace {

const char *const kPins[] = {"STROBE", "DATA", "CP", "Q0", "Q1", "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "QS1", "QS2", "OE", "VCC", "GND"};

class Chip : public theseus::ShiftLatch<theseus::FixedTimes> {
  public:
    explicit Chip(const theseus::Params &)
        : ShiftLatch({{5, 12, 30}, {5, 11, 27}, {7, 16, 39}, {7, 16, 36}, {6, 14, 35}, {5, 10, 25}, 16, 10}) {}
};

} // namespace

THESEUS_MODULE("74hc4094", Chip, kPins)
