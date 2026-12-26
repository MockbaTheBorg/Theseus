// SST39SF040 flash memory. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../flash.h"

namespace {

const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5",  "A6", "A7", "A8", "A9",
                             "A10", "A11", "A12", "A13", "A14", "A15", "A16", "A17", "A18", "D0", "D1", "D2",
                             "D3",  "D4",  "D5",  "D6",  "D7",  "CE",  "OE", "WE", "VCC", "GND"};

class Chip : public theseus::Flash {
  public:
    explicit Chip(const theseus::Params &p)
        : Flash(p,
                {.address_bits = 19, .command_mask = 0x7fff, .maker = 0xbf, .device = 0xb7,
                 .program = {10e3, 14e3, 20e3}, .erase = {5e6, 7e6, 10e6}, .erase_chip = {10e6, 15e6, 20e6},
                 .sector = 4096},
                kPins, std::size(kPins)) {}
};

} // namespace

THESEUS_MODULE("39sf040", Chip, kPins)
