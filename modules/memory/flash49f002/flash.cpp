// W49F002U flash memory. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../flash.h"

namespace {

const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5",  "A6", "A7", "A8", "A9",
                             "A10", "A11", "A12", "A13", "A14", "A15", "A16", "A17", "D0", "D1",
                             "D2",  "D3",  "D4",  "D5",  "D6",  "D7",  "CE",  "OE", "WE", "RESET", "VCC", "GND"};

class Chip : public theseus::Flash {
  public:
    explicit Chip(const theseus::Params &p)
        : Flash(p,
                {.address_bits = 18, .command_mask = 0x7fff, .maker = 0xda, .device = 0x0b,
                 .program = {35e3, 35e3, 50e3}, .erase = {0.1e9, 0.1e9, 0.2e9}, .erase_chip = {0.1e9, 0.1e9, 0.2e9},
                 .sector = 0, .boot_block = 16384, .pulse = 100, .setup = 50,
                 .sectors = {0, 0x20000, 0x38000, 0x3a000, 0x3c000, 0x40000}},
                kPins, std::size(kPins)) {}
};

} // namespace

THESEUS_MODULE("49f002", Chip, kPins)
