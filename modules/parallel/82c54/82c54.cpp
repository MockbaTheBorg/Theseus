// 82C54 programmable interval timer. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Behaviour and timing from the Toshiba TMP82C54P-2 datasheet (1989).
#include "../interval_timer.h"

namespace {

class Chip : public theseus::Timer {
  public:
    explicit Chip(const theseus::Params &) : Timer({true, 95, 95, 85, 65, 240, 100, 100}) {}
};

} // namespace

THESEUS_MODULE("82c54", Chip, theseus::kTimerPins)
