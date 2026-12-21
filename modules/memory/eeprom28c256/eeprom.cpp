// 28C256 EEPROM in the manner of the AT28C256. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../page_flash.h"

namespace {

const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4", "A5", "A6", "A7", "A8", "A9", "A10", "A11", "A12", "A13",
                             "A14", "D0",  "D1",  "D2",  "D3", "D4", "D5", "D6", "D7", "CE", "OE",  "WE",  "VCC", "GND"};

class Eeprom : public theseus::PageFlash {
  public:
    explicit Eeprom(const theseus::Params &p)
        : PageFlash(p, {.memory = "EEPROM", .address_bits = 15, .page = 64, .keeps_rest = true}, kPins, std::size(kPins)) {}
};

} // namespace

THESEUS_MODULE("28c256", Eeprom, kPins)
