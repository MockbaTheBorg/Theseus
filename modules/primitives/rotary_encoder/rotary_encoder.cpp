// Rotary encoder. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../encoder.h"

namespace {
using Encoder = theseus::RotaryEncoder<3, false>;
const char *const kPins[] = {"A", "B", "C", "CLOSE_A", "CLOSE_B"};
} // namespace

THESEUS_MODULE("rotary-encoder", Encoder, kPins)
