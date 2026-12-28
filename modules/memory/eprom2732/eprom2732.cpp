// 2732 EPROM: 4K x 8 from a single 5 V supply. SPDX-License-Identifier: AGPL-3.0-or-later
//
// In reading, OE/VPP is the output enable.
#include "../eprom.h"

static const char *const kPins[] = {"A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "A10", "A11", "D0",
                                    "D1", "D2", "D3", "D4", "D5", "D6", "D7", "CE", "OE", "VCC", "GND"};

THESEUS_MODULE("2732", theseus::Eprom<12>, kPins)
