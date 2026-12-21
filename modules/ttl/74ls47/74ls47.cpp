// 74LS47: BCD to seven-segment decoder and driver, open collector outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS111); the delays are estimates near those of the datasheet. A segment output pulls
// low to light its segment. Inputs 10 to 14 show the odd shapes of the chip and 15 shows nothing; 6 and 9 have
// no tails. LT low lights all segments. BI/RBO is a wired input and output: pulled low from outside it blanks
// the display; the chip pulls it low itself when it blanks a zero because RBI is low, so that leading zeros
// blank one after the other.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { A, LT = 4, RBI, BI, SA };
const char *const kPins[] = {"A", "B", "C", "D", "LT", "RBI", "BI/RBO", "a", "b", "c", "d", "e", "f", "g", "VCC", "GND"};

// Segments a to g, bit 0 to bit 6, for 0 to 15.
constexpr unsigned char kShapes[16] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7c, 0x07,
                                       0x7f, 0x67, 0x58, 0x4c, 0x62, 0x69, 0x78, 0x00};

class Decoder : public Module {
  public:
    explicit Decoder(const Params &) {}

    void start() override {
        sensitive(A, 7, Edge::Both);
        update(0);
    }

    void on_change() override { update(delay_.at(corner())); }

  private:
    void update(Time delay) {
        const unsigned n = static_cast<unsigned>(bus(A, 4));
        const bool ripple = bit(LT) && !bit(RBI) && n == 0;
        drive(BI, ripple ? Level::Low : Level::High, delay, ripple ? Strength::Strong : Strength::Weak);
        // BI low wins over LT, as in the function table.
        const unsigned lit = ripple || !bit(BI) ? 0 : !bit(LT) ? 0x7f : kShapes[n];
        for (int i = 0; i < 7; i++)
            drive(SA + i, lit >> i & 1 ? Level::Low : Level::Z, delay);
    }

    const Delay delay_{40, 70, 100};
};

} // namespace

THESEUS_MODULE("74ls47", Decoder, kPins)
