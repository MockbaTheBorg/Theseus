// Ripple counters with a flip-flop that divides by two and a second section, as the 74LS93 (divides by eight),
// the 74LS90 (divides by five, with set-to-nine inputs) and the 7492 (divides by six: QB and QC by three, then QD
// by two). Both sections count at falling edges, each output
// with its own delay. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

class Ripple : public Module {
  public:
    enum { CKA, CKB, R01, R02, QA, QB, QC, QD, R91 = 10, R92 }; // R91 and R92 come after VCC and GND
    struct Times {
        int modulus;               // of the second section: 8, 5 or 6
        bool nine;                 // has R91 and R92
        Delay qa, qb, qc, qd, reset;
    };
    explicit Ripple(const Times &t) : t_(t) {}

    void start() override {
        sensitive(CKA, Edge::Fall);
        sensitive(CKB, Edge::Fall);
        for (int pin : {R01, R02})
            sensitive(pin);
        if (t_.nine)
            for (int pin : {R91, R92})
                sensitive(pin);
        a_ = random() & 1, b_ = random() % static_cast<unsigned>(t_.modulus);
        show(0, 0, true, 0);
    }

    void on_change() override {
        const unsigned old_a = a_, old_b = b_;
        const bool zero = bit(R01) && bit(R02), nine = t_.nine && bit(R91) && bit(R92);
        if (zero || nine) {
            a_ = nine, b_ = nine ? 4 : 0; // nine is QD and QA
            show(old_a, old_b, false, t_.reset.at(corner()));
            held_ = true;
            return;
        }
        if (held_) {
            held_ = false;
            release_ = now();
            return;
        }
        if (changed(CKA) && !bit(CKA)) {
            require(now() - release_, ns(25), "reset-setup", "a clock came too soon after the reset ended");
            a_ ^= 1;
        }
        if (changed(CKB) && !bit(CKB)) {
            require(now() - release_, ns(25), "reset-setup", "a clock came too soon after the reset ended");
            b_ = (b_ + 1) % static_cast<unsigned>(t_.modulus);
        }
        show(old_a, old_b, false, -1);
    }

  private:
    // The outputs QB to QD for a count of the second section.
    unsigned outputs(unsigned b) const { return t_.modulus == 6 ? b % 3 | (b / 3) << 2 : b; }

    // Drives the outputs that changed, or all of them; a delay below zero takes each output's own.
    void show(unsigned old_a, unsigned old_b, bool all, Time delay) {
        old_b = outputs(old_b);
        const unsigned b = outputs(b_);
        if (all || a_ != old_a)
            drive(QA, a_ != 0, delay >= 0 ? delay : t_.qa.at(corner()));
        const Delay *stage[] = {&t_.qb, &t_.qc, &t_.qd};
        for (int i = 0; i < 3; i++)
            if (all || ((b ^ old_b) >> i & 1))
                drive(QB + i, (b >> i & 1) != 0, delay >= 0 ? delay : stage[i]->at(corner()));
    }

    Times t_;
    unsigned a_ = 0, b_ = 0;
    bool held_ = false;
    Time release_ = -kSec;
};

} // namespace theseus
