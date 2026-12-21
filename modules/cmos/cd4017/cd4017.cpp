// CD4017 decade counter. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { CLK, EN, RESET, CO, Q0, VDD = 14, VSS };
const char *const kPins[] = {"CLK", "EN", "RESET", "CO", "Q0", "Q1", "Q2", "Q3",
                             "Q4",  "Q5", "Q6",    "Q7", "Q8", "Q9", "VDD", "VSS"};

class Counter : public Cd4000 {
  public:
    explicit Counter(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        for (int pin : {CLK, EN, RESET})
            sensitive(pin);
        count_ = static_cast<int>(random() % 10);
        clock_ = bit(CLK) && !bit(EN);
        show(0, 0);
    }

    void on_change() override {
        // It counts when the clock rises, or when the enable input falls while the clock is high.
        const bool clock = bit(CLK) && !bit(EN), rise = clock && !clock_;
        clock_ = clock;
        if (bit(RESET))
            count_ = 0;
        else if (rise)
            count_ = (count_ + 1) % 10;
        else
            return;
        show(at(decoded_), at(carry_));
    }

  private:
    void show(Time decoded, Time carry) {
        drive_bus(Q0, 10, 1u << count_, decoded, true, DelayMode::Inertial);
        drive(CO, count_ < 5, carry);
    }

    static constexpr Delay decoded_{170, 500, 1000};
    static constexpr Delay carry_{140, 415, 800};
    int count_ = 0;
    bool clock_ = false;
};

} // namespace

THESEUS_MODULE("cd4017", Counter, kPins)
