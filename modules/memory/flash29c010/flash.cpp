// AT29C010A flash memory. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The datasheet calls bytes of a page that were not loaded indeterminate; here they become FF.
#include "../page_flash.h"

namespace {

const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5",  "A6", "A7", "A8", "A9",
                             "A10", "A11", "A12", "A13", "A14", "A15", "A16", "D0", "D1", "D2",
                             "D3",  "D4",  "D5",  "D6",  "D7",  "CE",  "OE", "WE", "VCC", "GND"};

class Flash : public theseus::PageFlash {
  public:
    explicit Flash(const theseus::Params &p)
        : PageFlash(p,
                    {.memory = "FLASH", .address_bits = 17, .page = 128, .keeps_rest = false, .maker = 0x1f,
                     .device = 0xd5, .boot_block = 8192, .enable = 0.47, .off = 30, .pulse = 90, .setup = 35},
                    kPins, std::size(kPins)) {}
};

} // namespace

THESEUS_MODULE("29c010", Flash, kPins)
