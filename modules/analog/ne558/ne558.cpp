// NE558 quad timer. SPDX-License-Identifier: AGPL-3.0-or-later
//
// A falling edge at TR starts a timer: its output opens and the capacitor at TIM charges to 63 % of the
// supply, which takes R * C. Reset ends all pulses. The output sinks current at rest.
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"TRA", "TRB", "TRC", "TRD", "OUTA", "OUTB", "OUTC", "OUTD", "TIMA", "TIMB", "TIMC", "TIMD", "RESET", "CV", "VCC", "GND", "FULLA", "FULLB", "FULLC", "FULLD", "EMPTYA", "EMPTYB", "EMPTYC", "EMPTYD"};
enum { TR = 0, OUT = 4, RESET = 12, FULL = 16, EMPTY = 20 };

class Timers : public Module {
  public:
    explicit Timers(const Params &) {}

    void start() override {
        sensitive(RESET);
        for (int i = 0; i < 4; i++) {
            sensitive(TR + i);
            sensitive(FULL + i);
            high_[i] = bit(TR + i);
            show(i, 0);
        }
    }

    void on_change() override {
        const bool reset = !bit(RESET);
        for (int i = 0; i < 4; i++) {
            const bool high = bit(TR + i), fell = high_[i] && !high;
            high_[i] = high;
            const bool before = runs_[i];
            if (reset || (runs_[i] && is_high(in(FULL + i))))
                runs_[i] = false;
            else if (fell)
                runs_[i] = true;
            if (runs_[i] != before)
                show(i, ns(1000));
        }
    }

  private:
    void show(int i, Time delay) {
        drive(OUT + i, runs_[i] ? Level::Z : Level::Low, delay);
        drive(EMPTY + i, !runs_[i], 0);
    }

    bool runs_[4] = {}, high_[4] = {};
};

} // namespace

THESEUS_MODULE("ne558", Timers, kPins)
