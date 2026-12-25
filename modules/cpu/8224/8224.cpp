// 8224 clock generator and driver for the 8080A. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From its data sheet in Intel's MCS-80 User's Manual (October 1977). The crystal runs at nine times the clock of
// the CPU, and its oscillator is counted in nines:
//
//   0      PHI1 rises
//   2      PHI1 falls, PHI2 and PHI2 (TTL) rise: tD3 = 2 tCY / 9
//   7      PHI2 falls: PHI2 is 5 tCY / 9 long. READY and RESET take RDYIN and RESIN here, 4 tCY / 9 before
//          PHI2 rises again
//   8      STSTB goes low for tCY / 9 when SYNC is high: 6 tCY / 9 after PHI2 rises
//
// OSC follows the oscillator. RESIN has a Schmitt trigger; RESET is high while it is low.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin { RESET, RESIN, RDYIN, READY, SYNC, PHI2TTL, STSTB, PHI2, PHI1, OSC, TANK, XTAL2, XTAL1 };
const char *const kPins[] = {"RESET", "RESIN", "RDYIN", "READY", "SYNC",  "PHI2TTL", "STSTB",
                             "PHI2",  "PHI1",  "OSC",   "TANK",  "XTAL2", "XTAL1",   "GND", "VCC", "VDD"};

constexpr double kDelay = 15; // of the outputs after the oscillator, an estimate within the data sheet's limits

class Clock : public Module {
  public:
    explicit Clock(const Params &) {}

    void start() override {
        for (int pin : {PHI1, PHI2, PHI2TTL})
            put(pin, false);
        for (int pin : {STSTB, READY})
            put(pin, true);
        put(RESET, !bit(RESIN));
        put(OSC, bit(XTAL1));
        sensitive(XTAL1);
    }

    void on_change() override {
        put(OSC, bit(XTAL1));
        if (!bit(XTAL1))
            return;
        count_ = count_ == 8 ? 0 : count_ + 1;
        switch (count_) {
        case 0:
            put(PHI1, true);
            put(STSTB, true);
            break;
        case 2:
            put(PHI1, false);
            put(PHI2, true);
            put(PHI2TTL, true);
            break;
        case 7:
            put(PHI2, false);
            put(PHI2TTL, false);
            put(READY, bit(RDYIN));
            put(RESET, !bit(RESIN));
            break;
        case 8:
            if (bit(SYNC))
                put(STSTB, false);
            break;
        default: break;
        }
    }

  private:
    void put(int pin, bool v) { drive(pin, level(v), ns(kDelay), Strength::Strong, DelayMode::Transport); }

    int count_ = 8;
};

} // namespace

THESEUS_MODULE("8224", Clock, kPins)
