// MT8806: 32 latches that open and close the crosspoints. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { AX0, AY0 = 2, DATA = 5, STROBE, CS, RESET, VDD, X0, Y0 = X0 + 4, VSS = Y0 + 8, VEE, FIRST };
const char *const kPins[] = {"AX0", "AX1", "AY0", "AY1", "AY2", "DATA", "STROBE", "CS", "RESET", "VDD",
                             "X0", "X1", "X2", "X3", "Y0", "Y1", "Y2", "Y3", "Y4", "Y5", "Y6", "Y7", "VSS", "VEE",
                             "C00", "C01", "C02", "C03", "C04", "C05", "C06", "C07",
                             "C10", "C11", "C12", "C13", "C14", "C15", "C16", "C17",
                             "C20", "C21", "C22", "C23", "C24", "C25", "C26", "C27",
                             "C30", "C31", "C32", "C33", "C34", "C35", "C36", "C37"};

class Crosspoints : public Module {
  public:
    explicit Crosspoints(const Params &) {}

    void start() override {
        // The latches wake up at random. RESET is there to be used.
        for (int i = 0; i < 32; i++)
            on_[i] = random() & 1;
        for (int pin = AX0; pin <= RESET; pin++)
            sensitive(pin);
        for (int i = 0; i < 32; i++)
            drive(FIRST + i, on_[i], 0);
        update();
    }
    void on_change() override { update(); }

  private:
    void update() {
        const bool open = bit(CS, false) && bit(STROBE, false);
        if (bit(RESET, false)) {
            for (int i = 0; i < 32; i++)
                set(i, false, Delay{15, 35, 100});
            open_ = false;
            return;
        }
        const int at = static_cast<int>(bus(AX0, 2) << 3 | bus(AY0, 3));
        if (open) {
            if (!bus_known(AX0, 6))
                warn("address", "written while an address or DATA is undefined");
            if (open_ && at != at_)
                warn("address-hold", "the address changed while STROBE was high: both switches are written");
            else if (!open_)
                require(now() - newest_change(AX0, 5), ns(10), "address-setup", "address changed too late before STROBE");
            set(at, bit(DATA), Delay{20, 45, 100});
            at_ = at;
        } else if (open_) {
            require(now() - changed_at(DATA), ns(10), "data-setup", "DATA changed too late before the end of STROBE");
        }
        open_ = open;
    }
    void set(int i, bool v, const Delay &d) {
        if (on_[i] != v)
            drive(FIRST + i, on_[i] = v, d.at(corner()));
    }

    bool on_[32] = {}, open_ = false;
    int at_ = 0;
};

} // namespace

THESEUS_MODULE("mt8806", Crosspoints, kPins)
