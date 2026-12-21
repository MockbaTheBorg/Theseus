// DS1287 real time clock. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../rtc.h"

namespace {

const char *const kPins[] = {"MOT", "AD0", "AD1", "AD2", "AD3",   "AD4", "AD5", "AD6", "AD7",
                             "CS",  "AS",  "R/W", "DS",  "RESET", "IRQ", "SQW", "VCC", "GND"};

class Clock : public theseus::RtcModule {
  public:
    explicit Clock(const theseus::Params &p) : RtcModule(p, kPins, std::size(kPins), 6, 0) {}
};

} // namespace

THESEUS_MODULE("ds1287", Clock, kPins)
