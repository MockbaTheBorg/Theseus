// 74LS393: two 4-bit binary ripple counters. Each counts at the falling edge of its A input, and is held at
// zero while its CLR is high. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS107). The outputs ripple: each one changes after its own delay.
#include "theseus/module.h"

namespace {

const char *const kPins[] = {"1A", "1CLR", "1QA", "1QB", "1QC", "1QD", "2A", "2CLR", "2QA", "2QB", "2QC", "2QD", "VCC", "GND"};
const theseus::Delay kStage[] = {{5, 13, 20}, {9, 24, 35}, {13, 32, 50}, {17, 40, 60}}, kClear{10, 24, 39};

class Chip : public theseus::Module {
  public:
    explicit Chip(const theseus::Params &) {}

    void start() override {
        for (int c = 0; c < 2; c++) {
            sensitive(6 * c, theseus::Edge::Fall);
            sensitive(6 * c + 1);
            count_[c] = random() & 15;
            show(c, 0, true, -1);
        }
    }

    void on_change() override {
        for (int c = 0; c < 2; c++) {
            const unsigned old = count_[c];
            const int a = 6 * c, clear = a + 1;
            if (bit(clear)) {
                count_[c] = 0;
                if (changed(clear))
                    show(c, old, false, kClear.at(corner()));
                continue;
            }
            if (changed(clear))
                release_[c] = now();
            if (changed(a) && !bit(a)) {
                require(now() - release_[c], theseus::ns(25), "clear-setup", "a clock came too soon after the clear ended");
                count_[c] = (count_[c] + 1) & 15;
                show(c, old, false, -1);
            }
        }
    }

  private:
    // Drives the outputs that changed, or all; a delay below zero takes each output's own.
    void show(int c, unsigned old, bool all, theseus::Time delay) {
        for (int i = 0; i < 4; i++)
            if (all || ((count_[c] ^ old) >> i & 1))
                drive(6 * c + 2 + i, (count_[c] >> i & 1) != 0, delay >= 0 ? delay : kStage[i].at(corner()));
    }

    unsigned count_[2] = {0, 0};
    theseus::Time release_[2] = {-theseus::kSec, -theseus::kSec};
};

} // namespace

THESEUS_MODULE("74ls393", Chip, kPins)
