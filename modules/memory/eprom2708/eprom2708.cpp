// 2708 EPROM, the same as the 8708: 1K x 8 with three supplies, and CS alone turns the outputs on.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../eprom.h"

static const char *const kPins[] = {"A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "D0", "D1",
                                    "D2", "D3", "D4", "D5", "D6", "D7", "CS", "PROGRAM", "VCC", "VDD", "VBB", "GND"};

THESEUS_MODULE("2708", (theseus::Eprom<10, false>), kPins)
