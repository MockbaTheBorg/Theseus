// 2716 EPROM: 2K x 8 from a single 5 V supply. SPDX-License-Identifier: AGPL-3.0-or-later
//
// In reading, VPP is at 5 V and CE/PGM is the chip enable.
#include "../eprom.h"

static const char *const kPins[] = {"A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "A10", "D0", "D1",
                                    "D2", "D3", "D4", "D5", "D6", "D7", "CE", "OE", "VPP", "VCC", "GND"};

THESEUS_MODULE("2716", theseus::Eprom<11>, kPins)
