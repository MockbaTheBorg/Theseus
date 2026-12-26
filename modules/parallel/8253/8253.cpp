// 8253 programmable interval timer: the counters of the 82C54, without its read-back command.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Timing from the Intel 8253 datasheet: a clock of at most 2.6 MHz.
#include "../interval_timer.h"

namespace {

class Chip : public theseus::Timer {
  public:
    explicit Chip(const theseus::Params &) : Timer({false, 400, 300, 300, 125, 400, 400, 380}) {}
};

} // namespace

THESEUS_MODULE("8253", Chip, theseus::kTimerPins)
