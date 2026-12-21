// 27128 EPROM. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../eprom.h"

static const char *const kPins[] = {
    "A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "A10", "A11", "A12", "A13", "D0", "D1",
    "D2", "D3", "D4", "D5", "D6", "D7", "CE", "OE", "PGM", "VPP", "VCC", "GND"};

THESEUS_MODULE("27128", theseus::Eprom<14>, kPins)
