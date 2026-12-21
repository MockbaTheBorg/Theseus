// SN75C189 line receivers. The thresholds are analog devices in module.json. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"1A", "1CONT", "1Y", "2A", "2CONT", "2Y", "3A", "3CONT", "3Y", "4A", "4CONT", "4Y", "VCC", "GND", "HIGH1", "HIGH2", "HIGH3", "HIGH4"};
enum { Y = 2, HIGH = 14 };

class Receivers : public Module {
  public:
    explicit Receivers(const Params &) {}

    void start() override {
        for (int i = 0; i < 4; i++)
            sensitive(HIGH + i);
        show(0);
    }

    void on_change() override { show(Delay{1000, 2000, 6000}.at(corner())); } // shorter pulses are filtered out

  private:
    void show(Time delay) {
        for (int i = 0; i < 4; i++)
            drive(Y + 3 * i, !is_high(in(HIGH + i)), delay);
    }
};

} // namespace

THESEUS_MODULE("75c189", Receivers, kPins)
