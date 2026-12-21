// V29C51002T flash memory. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The lock of its boot block needs 12 V on two pins and is not simulated.
#include "../flash.h"

namespace {

const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5",  "A6", "A7", "A8", "A9",
                             "A10", "A11", "A12", "A13", "A14", "A15", "A16", "A17", "D0", "D1",
                             "D2",  "D3",  "D4",  "D5",  "D6",  "D7",  "CE",  "OE", "WE", "VCC", "GND"};

class Chip : public theseus::Flash {
  public:
    explicit Chip(const theseus::Params &p)
        : Flash(p,
                {.address_bits = 18, .command_mask = 0x7fff, .maker = 0x40, .device = 0x02,
                 .program = {10e3, 14e3, 20e3}, .erase = {5e6, 7e6, 10e6}, .erase_chip = {1e9, 2e9, 3e9},
                 .sector = 512, .off = 40, .pulse = 30, .setup = 25},
                kPins, std::size(kPins)) {}
};

} // namespace

THESEUS_MODULE("29c51002", Chip, kPins)
