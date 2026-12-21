// CD4512: eight-channel data selector with an inhibit and a three-state output. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI (Harris) datasheet SCHS073C. The shortest delays are estimates.
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { D0, A = 8, B, C, INH, DIS, Z, VDD, VSS };
const char *const kPins[] = {"D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7",
                             "A",  "B",  "C",  "INH", "DIS", "Z",  "VDD", "VSS"};

class Selector : public Cd4000 {
  public:
    explicit Selector(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        sensitive(D0, 8, Edge::Both);
        sensitive(A, 3, Edge::Both);
        sensitive(INH);
        sensitive(DIS);
        on_change();
    }

    void on_change() override {
        if (bit(DIS)) { // 3-state disable wins over everything
            drive(Z, Level::Z, at({20, 60, 120}));
            return;
        }
        // The delay of the slowest input that changed: select, data, inhibit or the output turning on.
        Time delay = at({50, 140, 280});
        if (changed(A) || changed(B) || changed(C))
            delay = at({70, 200, 400});
        else if (!changed(INH))
            delay = at({60, 180, 360});
        if (changed(DIS))
            delay = std::max(delay, at({20, 60, 120}));
        if (bit(INH)) {
            drive(Z, false, delay);
            return;
        }
        if (!bus_known(A, 3)) {
            drive(Z, Level::X, delay);
            return;
        }
        const Level l = in(D0 + static_cast<int>(bus(A, 3)));
        drive(Z, l == Level::Z ? Level::X : l, delay); // a floating CMOS input is unknown
    }
};

} // namespace

THESEUS_MODULE("cd4512", Selector, kPins)
