// Rotary encoder with a button under its knob. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../encoder.h"

namespace {
using Encoder = theseus::RotaryEncoder<5, true>;
const char *const kPins[] = {"A", "B", "C", "S1", "S2", "CLOSE_A", "CLOSE_B", "CLOSE_S"};
} // namespace

THESEUS_MODULE("rotary-encoder-button", Encoder, kPins)
