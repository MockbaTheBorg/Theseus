// 64K x 1 dynamic memory. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../dram.h"

namespace {

const char *const kPins[] = {"A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "D", "Q", "W", "RAS", "CAS", "NC", "VCC", "VSS"};

class Chip : public theseus::Dram {
  public:
    explicit Chip(const theseus::Params &p)
        : Dram(p, {.address_pins = 8, .refresh_bits = 7, .refresh_ms = 2, .cas_before_ras = false, .longest_us = 10,
                   .grades = {{.grade = 100, .cac = 55, .off = 25, .rp = 80, .ras = 100, .cas = 55, .rah = 15, .cah = 25, .dh = 30, .wp = 30, .cp = 25},
                              {.grade = 120, .cac = 60, .off = 30, .rp = 90, .ras = 120, .cas = 60, .rah = 18, .cah = 30, .dh = 35, .wp = 35, .cp = 25},
                              {.grade = 150, .cac = 75, .off = 35, .rp = 100, .ras = 150, .cas = 75, .rah = 20, .cah = 35, .dh = 40, .wp = 45, .cp = 30}}}) {}
};

} // namespace

THESEUS_MODULE("4164", Chip, kPins)
