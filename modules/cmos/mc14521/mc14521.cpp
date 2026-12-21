// MC14521: divider of 24 stages with gates for an oscillator. SPDX-License-Identifier: AGPL-3.0-or-later
//
// OUT1 follows IN1 and is high during a reset, which stops an RC oscillator. The inverter from IN2 to OUT2
// has supply pins of its own; in an analog circuit the loader makes it of transistors. The test mode, in
// which those supply pins are exchanged, is not here.
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { RESET, IN1, OUT1, IN2, OUT2, Q18, VDD = 12, VSS };
const char *const kPins[] = {"RESET", "IN1", "OUT1", "IN2", "OUT2", "Q18", "Q19",  "Q20",
                             "Q21",   "Q22", "Q23",  "Q24", "VDD",  "VSS", "VDD'", "VSS'"};

class Divider : public Cd4000 {
  public:
    explicit Divider(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        for (int pin : {RESET, IN1, IN2})
            sensitive(pin);
        count_ = bit(RESET) ? 0 : static_cast<unsigned>(random()) & 0xffffff;
        drive_bus(Q18, 7, count_ >> 17, 0);
        drive(OUT1, bit(IN1) || bit(RESET), 0);
        drive(OUT2, !bit(IN2), 0);
    }

    void on_change() override {
        if (changed(IN1) || changed(RESET))
            drive(OUT1, bit(IN1) || bit(RESET), at(gate_));
        if (changed(IN2))
            drive(OUT2, !bit(IN2), at(gate_));
        if (bit(RESET)) {
            if (count_)
                drive_bus(Q18, 7, 0, at({450, 1300, 2600}));
            count_ = 0;
        } else if (changed(IN2) && !bit(IN2)) {
            const unsigned next = (count_ + 1) & 0xffffff, change = (next ^ count_) >> 17;
            for (int i = 0; i < 7 && change; i++)
                if (change >> i & 1)
                    drive(Q18 + i, level(next >> (17 + i) & 1), at(first_) + i * at(stage_), Strength::Strong, DelayMode::Transport);
            count_ = next;
        }
    }

  private:
    static constexpr Delay gate_{50, 150, 300}; // an estimate, the datasheet does not tell
    static constexpr Delay first_{1500, 4500, 9000};
    static constexpr Delay stage_{85, 250, 500};
    unsigned count_ = 0;
};

} // namespace

THESEUS_MODULE("mc14521", Divider, kPins)
