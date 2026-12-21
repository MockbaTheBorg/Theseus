// Teledyne 643-1: an oscillator drives a transformer whose rectified output turns on a transistor.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { DRIVEN = 4, ON };
const char *const kPins[] = {"IN+", "IN-", "OUT-", "OUT+", "DRIVEN", "ON"};

class TransformerRelay : public Module {
  public:
    explicit TransformerRelay(const Params &) {}
    void start() override {
        sensitive(DRIVEN);
        drive(ON, is_high(in(DRIVEN)), 0);
    }
    void on_change() override {
        const bool driven = is_high(in(DRIVEN));
        drive(ON, driven, (driven ? Delay{300, 500, 1000} : Delay{2000, 3000, 5000}).at(corner()));
    }
};

} // namespace

THESEUS_MODULE("643-1", TransformerRelay, kPins)
