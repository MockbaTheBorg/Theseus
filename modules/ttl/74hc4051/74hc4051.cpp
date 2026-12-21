// 74HC4051: analog multiplexer, one of eight. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SCHS122); delays at 5 V, the shortest ones estimates. S2 S1 S0 connect COM to one of
// Y0..Y7 while E is low. The signals may swing from VEE up to VCC.
#include "../analogmux.h"
#include "../timing.h"

namespace {

const char *const kPins[] = {"Y0", "Y1", "Y2", "Y3", "Y4", "Y5", "Y6", "Y7", "COM", "S0", "S1", "S2", "E", "VCC", "GND", "VEE",
                             "W0", "W1", "W2", "W3", "W4", "W5", "W6", "W7"};

unsigned one_of_eight(unsigned s) { return 1u << s; }

class Chip : public theseus::AnalogMux<theseus::FixedTimes> {
  public:
    explicit Chip(const theseus::Params &) : AnalogMux({9, 3, 16, 8, 13, 14, one_of_eight, {7, 19, 38}, {5, 27, 54}}) {}
};

} // namespace

THESEUS_MODULE("74hc4051", Chip, kPins)
