// 62256 static RAM. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Limits are fractions of the access time that fit the datasheets of the slow KM62256C (55 and 70 ns) and of
// the fast IS61C256AH, W24257A and CY7C199 (8 to 45 ns). They are the shortest that any of those allows, within
// a nanosecond or two.
#include "../sram.h"

namespace {

const char *const kPins[] = {"A0", "A1",  "A2",  "A3",  "A4",  "A5", "A6", "A7", "A8", "A9",
                             "A10", "A11", "A12", "A13", "A14", "D0", "D1", "D2", "D3", "D4",
                             "D5", "D6",  "D7",  "CS",  "OE",  "WE", "VCC", "GND"};

class Ram : public theseus::Sram {
  public:
    explicit Ram(const theseus::Params &p) : Ram(p.num("access_ns", 70)) {}

  private:
    explicit Ram(double t)
        : Sram(kPins, std::size(kPins), 15, 8, {t, t, t * 0.5, std::min(30.0, t * 0.5), t * 0.7, t * 0.43}) {}
};

} // namespace

THESEUS_MODULE("62256", Ram, kPins)
