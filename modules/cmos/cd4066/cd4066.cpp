// CD4066: passes the control inputs on to the analog switches. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"1A", "1B", "1C", "2A", "2B", "2C", "3A",  "3B",  "3C",
                             "4A", "4B", "4C", "VDD", "VSS", "1S", "2S", "3S", "4S"};

class Switches : public Module {
  public:
    explicit Switches(const Params &) {}
    void start() override {
        delay_ = Delay{10, 35, 70}.at(corner()); // at 5 V
        for (int i = 0; i < 4; i++) {
            sensitive(control(i));
            drive(14 + i, bit(control(i), false), 0);
        }
    }
    void on_change() override {
        for (int i = 0; i < 4; i++)
            if (changed(control(i)))
                drive(14 + i, bit(control(i), false), delay_);
    }

  private:
    static int control(int i) { return 3 * i + 2; }
    Time delay_ = 0;
};

} // namespace

THESEUS_MODULE("cd4066", Switches, kPins)
