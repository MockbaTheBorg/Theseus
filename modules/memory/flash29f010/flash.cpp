// Am29F010B flash memory. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../flash.h"

namespace {

const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5",  "A6", "A7", "A8", "A9",
                             "A10", "A11", "A12", "A13", "A14", "A15", "A16", "D0", "D1", "D2",
                             "D3",  "D4",  "D5",  "D6",  "D7",  "CE",  "OE", "WE", "VCC", "GND"};

class Chip : public theseus::Flash {
  public:
    explicit Chip(const theseus::Params &p)
        : Flash(p,
                {.address_bits = 17, .command_mask = 0x7ff, .maker = 0x01, .device = 0x20,
                 .program = {7e3, 7e3, 300e3}, .erase = {0.5e9, 1e9, 15e9}, .erase_chip = {0.5e9, 1e9, 15e9},
                 .sector = 16384, .amd = true, .enable = 0.42, .off = 20, .pulse = 25, .setup = 20},
                kPins, std::size(kPins)) {}
};

} // namespace

THESEUS_MODULE("29f010", Chip, kPins)
