// CD4518: two synchronous BCD up counters. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (CD4518B); the shortest delays are estimates. A counter counts at a rising CLK while EN is
// high, or at a falling EN while CLK is low; so either input can be the clock, and the other an enable. A high
// RESET clears it at once. For more digits, Q4 goes to the EN of the next counter, whose CLK is held low.
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { CLK, EN, RESET, Q1, WIDTH = 7, VDD = 14, VSS };
const char *const kPins[] = {"1CLK", "1EN", "1RESET", "1Q1", "1Q2", "1Q3", "1Q4", "2CLK", "2EN", "2RESET", "2Q1", "2Q2", "2Q3", "2Q4", "VDD", "VSS"};

class Counters : public Cd4000 {
  public:
    explicit Counters(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        for (int u = 0; u < 2; u++) {
            for (int pin : {CLK, EN, RESET})
                sensitive(u * WIDTH + pin);
            count_[u] = bit(u * WIDTH + RESET) ? 0 : static_cast<unsigned>(random()) % 10;
            drive_bus(u * WIDTH + Q1, 4, count_[u], 0);
        }
    }

    void on_change() override {
        for (int u = 0; u < 2; u++) {
            const int o = u * WIDTH;
            if (bit(o + RESET)) {
                if (count_[u])
                    drive_bus(o + Q1, 4, count_[u] = 0, at({50, 140, 280}));
                continue;
            }
            const bool clock = changed(o + CLK) && bit(o + CLK) && bit(o + EN);
            const bool enable = changed(o + EN) && !bit(o + EN) && !bit(o + CLK);
            if (clock || enable) {
                require(now() - edge_[u], limit(200), "clock-pulse", "the clock was too short");
                count_[u] = count_[u] >= 9 ? 0 : count_[u] + 1;
                drive_bus(o + Q1, 4, count_[u], at({90, 280, 560}));
            }
            if (changed(o + CLK) || changed(o + EN))
                edge_[u] = edge_time();
        }
    }

  private:
    unsigned count_[2] = {};
    Time edge_[2] = {-kSec, -kSec};
};

} // namespace

THESEUS_MODULE("cd4518", Counters, kPins)
