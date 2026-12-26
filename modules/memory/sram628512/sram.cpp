// AS6C4008 static RAM, 512K x 8. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Limits from the AS6C4008 datasheet, as fractions of the 55 ns access time: OE to data 30 ns, to high impedance
// 20 ns, write pulse 45 ns and data setup 25 ns.
#include "../sram.h"

namespace {

const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5",  "A6", "A7", "A8", "A9", "A10",
                             "A11", "A12", "A13", "A14", "A15", "A16", "A17", "A18", "D0", "D1", "D2",
                             "D3",  "D4",  "D5",  "D6",  "D7",  "CS",  "OE",  "WE", "VCC", "GND"};

class Ram : public theseus::Sram {
  public:
    explicit Ram(const theseus::Params &p) : Ram(p.num("access_ns", 55)) {}

  private:
    explicit Ram(double t)
        : Sram(kPins, std::size(kPins), 19, 8, {t, t, t * 0.55, std::min(20.0, t * 0.36), t * 0.82, t * 0.45}) {}
};

} // namespace

THESEUS_MODULE("628512", Ram, kPins)
