// 74LS191: synchronous 4-bit up/down binary counter with one clock. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS072); the shortest delays are estimates. A low LOAD sets the count to A..D at once.
// At the rising clock, with CTEN low, it counts up while D/U is low and down while it is high. MAX/MIN is high at
// 15 going up or at 0 going down; RCO goes low for the low half of the clock while CTEN is low and MAX/MIN high.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { A, CLK = 4, CTEN, DU, LOAD, QA, MAXMIN = 12, RCO };
const char *const kPins[] = {"A", "B", "C", "D", "CLK", "CTEN", "D/U", "LOAD", "QA", "QB", "QC", "QD", "MAX/MIN", "RCO", "VCC", "GND"};

class Counter : public Module {
  public:
    explicit Counter(const Params &) {}

    void start() override {
        for (int pin : {CLK, CTEN, DU, LOAD})
            sensitive(pin);
        q_ = random() & 15;
        follow();
        show(0, 0);
    }

    void on_change() override {
        if (changed(LOAD))
            follow();
        if (!bit(LOAD)) {
            const auto d = bus(A, 4);
            if (d != q_ || changed(LOAD)) {
                q_ = d;
                show(load_.at(corner()), load_.at(corner()));
            }
        } else if (changed(CLK) && bit(CLK)) {
            if (!sample(CTEN, 1, ns(20), "enable-setup", "CTEN changed too close to the rising clock")) {
                const bool down = sample(DU, 1, ns(30), "direction-setup", "D/U changed too close to the rising clock");
                q_ = (q_ + (down ? 15 : 1)) & 15;
                show(clock_.at(corner()), extreme_.at(corner()));
                return;
            }
        }
        if (changed(DU))
            show(-1, direction_.at(corner()));
        drive(RCO, !(!bit(CLK) && !bit(CTEN) && extreme()), ripple_.at(corner()));
    }

  private:
    bool extreme() const { return bit(DU) ? q_ == 0 : q_ == 15; }
    void follow() { sensitive(A, 4, bit(LOAD) ? Edge::None : Edge::Both); }
    void show(Time delay, Time max) {
        if (delay >= 0)
            drive_bus(QA, 4, q_, delay);
        drive(MAXMIN, extreme(), max);
        drive(RCO, !(!bit(CLK) && !bit(CTEN) && extreme()), max);
    }

    const Delay clock_{8, 20, 36}, load_{10, 25, 40}, extreme_{10, 28, 42}, direction_{8, 21, 33}, ripple_{5, 13, 21};
    std::uint64_t q_ = 0;
};

} // namespace

THESEUS_MODULE("74ls191", Counter, kPins)
