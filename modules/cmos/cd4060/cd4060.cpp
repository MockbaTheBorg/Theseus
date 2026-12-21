// CD4060 counter with two inverters for an oscillator. SPDX-License-Identifier: AGPL-3.0-or-later
//
// OSC1 is the input, OSC2 its inverse and OSC3 the same as OSC1. With a resistor from OSC2 and a
// capacitor from OSC3 it oscillates. A crystal needs the inverter as an amplifier, which this is not.
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { RESET, OSC1, OSC2, OSC3, Q4, VDD = 14, VSS };
const char *const kPins[] = {"RESET", "OSC1", "OSC2", "OSC3", "Q4",  "Q5",  "Q6",  "Q7",
                             "Q8",    "Q9",   "Q10",  "Q12",  "Q13", "Q14", "VDD", "VSS"};
constexpr int kStages[] = {4, 5, 6, 7, 8, 9, 10, 12, 13, 14};

class Counter : public Cd4000 {
  public:
    explicit Counter(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        sensitive(RESET);
        sensitive(OSC1);
        count_ = static_cast<unsigned>(random()) & 0x3fff;
        for (int i = 0; i < 10; i++)
            drive(Q4 + i, level(count_ >> (kStages[i] - 1) & 1), 0);
        oscillator();
    }

    void on_change() override {
        if (changed(RESET) && bit(RESET))
            count(0);
        if (changed(OSC1) && !bit(OSC1) && !bit(RESET))
            count((count_ + 1) & 0x3fff);
        oscillator();
    }

  private:
    void oscillator() {
        const bool high = bit(OSC1) && !bit(RESET);
        drive(OSC2, !high, at(inverter_));
        drive(OSC3, level(high), 2 * at(inverter_), Strength::Strong, DelayMode::Transport);
    }
    void count(unsigned to) {
        const unsigned change = to ^ count_;
        count_ = to;
        for (int i = 0; i < 10; i++)
            if (const int s = kStages[i]; change >> (s - 1) & 1) // a ripple counter
                drive(Q4 + i, level(to >> (s - 1) & 1), to ? at(first_) + (s - 4) * at(stage_) : at(reset_));
    }

    static constexpr Delay inverter_{30, 90, 180};
    static constexpr Delay first_{180, 550, 1300};
    static constexpr Delay stage_{50, 150, 330};
    static constexpr Delay reset_{70, 200, 450};
    unsigned count_ = 0;
};

} // namespace

THESEUS_MODULE("cd4060", Counter, kPins)
