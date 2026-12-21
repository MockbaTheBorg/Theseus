// Ripple counters of the CD4000 series, as the CD4020 (14 stages), CD4024 (7) and CD4040 (12). Each falling edge
// of CLK counts; each stage is the clock of the next, so an output changes a stage delay after the one before. A
// high RESET clears all. The pins are CLK, RESET, the outputs, VDD and VSS; `stages` gives the stage number, from
// 1, of each output. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <vector>

#include "theseus/cmos.h"

namespace theseus {

class Ripple4000 : public Cd4000 {
  public:
    enum { CLK, RESET, Q };
    explicit Ripple4000(int count, std::vector<int> stages) : count_(count), stages_(std::move(stages)) {}

    void start() override {
        const int n = static_cast<int>(stages_.size());
        measure_supply(Q + n, Q + n + 1);
        sensitive(CLK);
        sensitive(RESET);
        value_ = bit(RESET) ? 0 : static_cast<unsigned>(random()) & mask();
        for (int i = 0; i < n; i++)
            drive(Q + i, stage(value_, i), 0);
    }

    void on_change() override {
        const int n = static_cast<int>(stages_.size());
        if (bit(RESET)) {
            for (int i = 0; i < n; i++)
                if (stage(value_, i))
                    drive(Q + i, false, at(reset_));
            value_ = 0;
        } else if (changed(CLK) && !bit(CLK)) {
            require(now() - edge_, limit(335), "clock-pulse", "the clock was high for too short a time");
            const unsigned next = (value_ + 1) & mask();
            for (int i = 0; i < n; i++)
                if (stage(next, i) != stage(value_, i))
                    drive(Q + i, level(stage(next, i)), at(first_) + (stages_[i] - 1) * at(stage_), Strength::Strong,
                          DelayMode::Transport);
            value_ = next;
        }
        if (changed(CLK))
            edge_ = edge_time();
    }

  private:
    unsigned mask() const { return (1u << count_) - 1; }
    bool stage(unsigned v, int i) const { return v >> (stages_[i] - 1) & 1; }

    static constexpr Delay first_{85, 250, 550};
    static constexpr Delay stage_{50, 150, 330};
    static constexpr Delay reset_{70, 200, 450};
    int count_;
    std::vector<int> stages_;
    Time edge_ = -kSec;
    unsigned value_ = 0;
};

} // namespace theseus
