// CD4015: two shift registers of four stages, serial in and parallel out. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI (Harris) datasheet SCHS025D. The shortest delays are estimates.
#include "theseus/cmos.h"

using namespace theseus;

namespace {

// Pins of register A, then those of register B in the same order.
enum { DATA, CLK, RESET, Q1, VDD = 14, VSS };
constexpr int kOne = 7; // pins in one register
const char *const kPins[] = {"DATA_A", "CLK_A", "RESET_A", "Q1A", "Q2A", "Q3A", "Q4A",
                             "DATA_B", "CLK_B", "RESET_B", "Q1B", "Q2B", "Q3B", "Q4B", "VDD", "VSS"};

class ShiftRegisters : public Cd4000 {
  public:
    explicit ShiftRegisters(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        for (int r = 0; r < 2; r++) {
            sensitive(r * kOne + CLK);
            sensitive(r * kOne + RESET);
            data_[r] = bit(r * kOne + RESET) ? 0 : static_cast<unsigned>(random()) & 15;
            drive_bus(r * kOne + Q1, 4, data_[r], 0);
        }
    }

    void on_change() override {
        for (int r = 0; r < 2; r++) {
            const int p = r * kOne;
            if (bit(p + RESET)) {
                if (changed(p + RESET)) {
                    data_[r] = 0;
                    drive_bus(p + Q1, 4, 0, at({70, 200, 400}));
                }
            } else if (changed(p + RESET)) {
                require(now() - reset_[r], limit(200), "reset-pulse", "the reset was high for too short a time");
            } else if (changed(p + CLK) && bit(p + CLK)) {
                require(now() - edge_[r], limit(180), "clock-pulse", "the clock was low for too short a time");
                const auto d = sample(p + DATA, 1, limit(70), "setup", "data changed too close to the rising clock");
                data_[r] = (data_[r] << 1 & 15) | static_cast<unsigned>(d & 1);
                drive_bus(p + Q1, 4, data_[r], at({60, 160, 320}));
            }
            if (changed(p + CLK))
                edge_[r] = edge_time();
            if (changed(p + RESET))
                reset_[r] = edge_time();
        }
    }

  private:
    unsigned data_[2] = {};
    Time edge_[2] = {-kSec, -kSec}, reset_[2] = {-kSec, -kSec};
};

} // namespace

THESEUS_MODULE("cd4015", ShiftRegisters, kPins)
