// 256K x 1 dynamic memory. SPDX-License-Identifier: AGPL-3.0-or-later
// Many makers sold it; the times are those of the HM50256, whose datasheet is typical.
#include "../dram.h"

namespace {

const char *const kPins[] = {"A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "D", "Q", "W", "RAS", "CAS", "VCC", "VSS"};

class Chip : public theseus::Dram {
  public:
    explicit Chip(const theseus::Params &p)
        : Dram(p, {.address_pins = 9, .refresh_bits = 8, .refresh_ms = 4, .cas_before_ras = true, .longest_us = 10,
                   .grades = {{.grade = 120, .cac = 60, .off = 30, .rp = 90, .ras = 120, .cas = 60, .rah = 15, .cah = 20, .dh = 40, .wp = 40, .cp = 50},
                              {.grade = 150, .cac = 75, .off = 40, .rp = 100, .ras = 150, .cas = 75, .rah = 15, .cah = 25, .dh = 45, .wp = 45, .cp = 60},
                              {.grade = 200, .cac = 100, .off = 50, .rp = 120, .ras = 200, .cas = 100, .rah = 20, .cah = 30, .dh = 55, .wp = 55, .cp = 80}}}) {}
};

} // namespace

THESEUS_MODULE("41256", Chip, kPins)
