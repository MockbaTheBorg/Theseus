// A diode between logic signals. SPDX-License-Identifier: AGPL-3.0-or-later
//
// A low cathode pulls the anode low, which is enough for diode logic with pull-up resistors. All
// other circuits use the analog device in module.json.
#include "theseus/module.h"

namespace {

enum { K, A };
const char *const kPins[] = {"K", "A"};

class Diode : public theseus::Module {
  public:
    explicit Diode(const theseus::Params &) {}
    void start() override { sensitive(K); }
    void on_change() override {
        drive(A, is_low(in(K)) ? theseus::Level::Low : theseus::Level::Z, theseus::ns(4));
    }
};

} // namespace

THESEUS_MODULE("1n4148", Diode, kPins)
