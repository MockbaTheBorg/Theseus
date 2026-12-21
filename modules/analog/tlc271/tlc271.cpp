// TLC271: the bias pin chooses one of three amplifiers. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"+", "-", "OUT", "BIAS", "N1", "N2", "V+", "V-", "ABOVE", "BELOW", "HIGH", "MEDIUM", "LOW"};
enum { ABOVE = 8, BELOW, HIGH, MEDIUM, LOW };

class Tlc271 : public Module {
  public:
    explicit Tlc271(const Params &) {}

    void start() override {
        sensitive(ABOVE);
        sensitive(BELOW);
        on_change();
    }

    void on_change() override {
        const bool above = is_high(in(ABOVE)), below = is_high(in(BELOW)); // BIAS above GND, below VDD
        drive(HIGH, !above, 0);
        drive(MEDIUM, above && below, 0);
        drive(LOW, above && !below, 0);
    }
};

} // namespace

THESEUS_MODULE("tlc271", Tlc271, kPins)
