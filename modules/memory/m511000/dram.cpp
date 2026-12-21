// 1M x 1 dynamic memory, OKI. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../dram.h"

namespace {

const char *const kPins[] = {"A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "D", "Q", "W", "RAS", "CAS", "NC", "VCC", "VSS"};

class Chip : public theseus::Dram {
  public:
    explicit Chip(const theseus::Params &p)
        : Dram(p, {.address_pins = 10, .refresh_bits = 9, .refresh_ms = 8, .cas_before_ras = true, .longest_us = 100,
                   .grades = {{.grade = 70, .cac = 20, .aa = 35, .off = 20, .rp = 60, .ras = 70, .cas = 20, .rah = 10, .cah = 15, .dh = 15, .wp = 15, .cp = 10},
                              {.grade = 80, .cac = 20, .aa = 40, .off = 20, .rp = 70, .ras = 80, .cas = 20, .rah = 12, .cah = 15, .dh = 15, .wp = 15, .cp = 10},
                              {.grade = 100, .cac = 25, .aa = 50, .off = 20, .rp = 80, .ras = 100, .cas = 25, .rah = 15, .cah = 20, .dh = 20, .wp = 20, .cp = 10}}}) {}
};

} // namespace

THESEUS_MODULE("m511000", Chip, kPins)
