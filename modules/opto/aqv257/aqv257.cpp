// AQV257: light slowly charges the gates of two transistors. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { LIT = 6, ON };
const char *const kPins[] = {"A", "K", "NC", "S", "D1", "D2", "LIT", "ON"};

class PhotoMos : public Module {
  public:
    explicit PhotoMos(const Params &) {}
    void start() override {
        sensitive(LIT);
        drive(ON, is_high(in(LIT)), 0);
    }
    void on_change() override {
        const bool lit = is_high(in(LIT));
        drive(ON, lit, (lit ? Delay{0.8e6, 1.5e6, 3e6} : Delay{0.04e6, 0.08e6, 0.2e6}).at(corner()));
    }
};

} // namespace

THESEUS_MODULE("aqv257", PhotoMos, kPins)
