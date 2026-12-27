// 74LS365A: six bus drivers with three-state outputs, all turned on while both G1 and G2 are low.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS155).
#include "theseus/module.h"

namespace {

enum { A1, Y1 = 6, G1 = 12, G2 };
const char *const kPins[] = {"A1", "A2", "A3", "A4", "A5", "A6", "Y1", "Y2", "Y3", "Y4", "Y5", "Y6", "G1", "G2", "VCC", "GND"};
const theseus::Delay kData{4, 10, 16}, kOn{8, 19, 40}, kOff{5, 15, 30};

class Chip : public theseus::Module {
  public:
    explicit Chip(const theseus::Params &) {}

    void start() override {
        sensitive(A1, 6, theseus::Edge::Both);
        sensitive(G1, 2, theseus::Edge::Both);
        show(0, true);
    }

    void on_change() override {
        if (changed(G1) || changed(G2))
            show((on() ? kOn : kOff).at(corner()), true);
        else
            show(kData.at(corner()), false);
    }

  private:
    bool on() const { return !bit(G1) && !bit(G2); }

    void show(theseus::Time delay, bool all) {
        if (!on()) {
            if (all)
                fill_bus(Y1, 6, theseus::Level::Z, delay, theseus::DelayMode::Inertial);
            return;
        }
        for (int i = 0; i < 6; i++)
            if (all || changed(A1 + i))
                drive(Y1 + i, bit(A1 + i), delay);
    }
};

} // namespace

THESEUS_MODULE("74ls365", Chip, kPins)
