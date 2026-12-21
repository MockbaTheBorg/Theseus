// 74LS245: eight bus transceivers with three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS146); the shortest delays are estimates. DIR high sends A to B, low B to A; OE high
// turns both sides off. The side that receives is only read, so the chip does not hear its own outputs; an open
// input counts as high, as in any LS chip.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { A1, B1 = 8, DIR = 16, OE };
const char *const kPins[] = {"A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "B1",  "B2", "B3",
                             "B4", "B5", "B6", "B7", "B8", "DIR", "OE", "VCC", "GND"};

class Transceiver : public Module {
  public:
    explicit Transceiver(const Params &) {}

    void start() override {
        sensitive(DIR);
        sensitive(OE);
        turn(0);
    }

    void on_change() override {
        if (changed(DIR) || changed(OE))
            turn((bit(OE) ? off_ : on_).at(corner()));
        else if (!bit(OE))
            for (int i = 0; i < 8; i++)
                if (changed(from_ + i))
                    drive(to_ + i, bit(from_ + i), data_.at(corner()));
    }

  private:
    void turn(Time delay) {
        // The side that sent so far lets go of its pins first, then the other side drives.
        fill_bus(to_, 8, Level::Z, off_.at(corner()), DelayMode::Inertial);
        sensitive(A1, 16, Edge::None);
        if (bit(OE))
            return;
        from_ = bit(DIR) ? A1 : B1;
        to_ = bit(DIR) ? B1 : A1;
        sensitive(from_, 8, Edge::Both);
        for (int i = 0; i < 8; i++)
            drive(to_ + i, bit(from_ + i), delay);
    }

    const Delay data_{4, 8, 12}, on_{10, 26, 40}, off_{6, 15, 28};
    int from_ = A1, to_ = B1;
};

} // namespace

THESEUS_MODULE("74ls245", Transceiver, kPins)
