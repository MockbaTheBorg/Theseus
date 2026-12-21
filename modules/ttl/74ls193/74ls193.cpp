// 74LS193: synchronous 4-bit up/down binary counter with two clocks. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS074); the shortest delays are estimates. A rising edge of UP counts up while DOWN is
// high, and the other way round. A high CLR clears it and a low LOAD sets it to A..D, both at once. CO goes low
// while UP is low at 15, BO while DOWN is low at 0, so that they clock the next counter up or down.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { A, UP = 4, DOWN, CLR, LOAD, QA, CO = 12, BO };
const char *const kPins[] = {"A", "B", "C", "D", "UP", "DOWN", "CLR", "LOAD", "QA", "QB", "QC", "QD", "CO", "BO", "VCC", "GND"};

class Counter : public Module {
  public:
    explicit Counter(const Params &) {}

    void start() override {
        for (int pin : {UP, DOWN, CLR, LOAD})
            sensitive(pin);
        q_ = random() & 15;
        follow();
        show(0, 0);
    }

    void on_change() override {
        if (changed(LOAD) || changed(CLR))
            follow();
        Time delay = -1;
        if (bit(CLR)) {
            if (q_ || changed(CLR))
                delay = clear_.at(corner());
            q_ = 0;
        } else if (!bit(LOAD)) {
            const auto d = bus(A, 4);
            if (d != q_ || changed(LOAD))
                delay = load_.at(corner());
            q_ = d;
        } else if (changed(UP) && bit(UP) && bit(DOWN)) {
            q_ = (q_ + 1) & 15, delay = count_.at(corner());
        } else if (changed(DOWN) && bit(DOWN) && bit(UP)) {
            q_ = (q_ + 15) & 15, delay = count_.at(corner());
        }
        show(delay, carry_.at(corner()));
    }

  private:
    void follow() { sensitive(A, 4, bit(LOAD) || bit(CLR) ? Edge::None : Edge::Both); }
    void show(Time delay, Time carry) {
        if (delay >= 0)
            drive_bus(QA, 4, q_, delay);
        const Time later = std::max<Time>(delay, 0) + carry;
        drive(CO, bit(UP) || q_ != 15, later);
        drive(BO, bit(DOWN) || q_ != 0, later);
    }

    const Delay count_{8, 20, 32}, carry_{7, 17, 26}, clear_{10, 20, 35}, load_{10, 27, 40};
    std::uint64_t q_ = 0;
};

} // namespace

THESEUS_MODULE("74ls193", Counter, kPins)
