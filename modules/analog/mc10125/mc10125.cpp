// MC10125 translators from ECL to TTL. The differential inputs and VBB are analog devices in module.json; a
// small offset makes open inputs give a low output, as in the chip. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"VBB", "AINN", "AIN", "AOUT", "BOUT", "BINN", "BIN", "VEE", "VCC", "CINN", "CIN",
                             "COUT", "DOUT", "DINN", "DIN", "GND", "HIGHA", "HIGHB", "HIGHC", "HIGHD"};
enum { HIGH = 16 };
constexpr int kOut[4] = {3, 4, 11, 12};

class Translators : public Module {
  public:
    explicit Translators(const Params &) {}

    void start() override {
        sensitive(HIGH, 4, Edge::Both);
        show(0);
    }

    void on_change() override { show(Delay{1, 4.5, 6}.at(corner())); }

  private:
    void show(Time delay) {
        for (int i = 0; i < 4; i++)
            drive(kOut[i], is_high(in(HIGH + i)), delay);
    }
};

} // namespace

THESEUS_MODULE("mc10125", Translators, kPins)
