// 6N137 optocoupler. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { A, K, NC1, NC4, VO, EN, VCC, GND };
const char *const kPins[] = {"A", "K", "NC1", "NC4", "VO", "EN", "VCC", "GND"};

class Fast : public Module {
  public:
    explicit Fast(const Params &) {}

    void start() override {
        t_fall_ = Delay{25, 45, 75}.at(corner()); // 350 ohm pull-up
        t_rise_ = Delay{20, 45, 75}.at(corner());
        sensitive(A);
        sensitive(K);
        sensitive(EN);
    }

    void on_change() override {
        // Light pulls the output low. An open enable input counts as high.
        const bool low = is_high(in(A)) && is_low(in(K)) && bit(EN);
        if (low != low_)
            drive(VO, low ? Level::Low : Level::Z, low ? t_fall_ : t_rise_);
        low_ = low;
    }

  private:
    Time t_rise_ = 0, t_fall_ = 0;
    bool low_ = false;
};

} // namespace

THESEUS_MODULE("6n137", Fast, kPins)
