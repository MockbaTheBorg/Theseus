// MC10531 (MC10131) dual master-slave D flip-flop of MECL 10K. The inputs, which compare with the inner VBB,
// and the emitter-follower outputs are analog devices in module.json; this code is the flip-flops between them.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

const char *const kPins[] = {"VCC1", "Q1",  "Q1N", "R1",  "S1",  "CE1", "D1",  "VEE", "CC",  "D2",  "CE2",
                             "S2",   "R2",  "Q2N", "Q2",  "VCC2", "D1H", "CE1H", "S1H", "R1H", "D2H", "CE2H",
                             "S2H",  "R2H", "CCH", "LQ1", "LQ1N", "LQ2", "LQ2N"};
enum { IN = 16, CCH = 24, LOW = 25 };

class FlipFlops : public Module {
  public:
    explicit FlipFlops(const Params &) {}

    void start() override {
        sensitive(IN, 9, Edge::Both);
        for (int f = 0; f < 2; f++) {
            q_[f] = random() & 1;
            clock_[f] = clocked(f);
        }
        update(0);
    }

    void on_change() override { update(Delay{1.8, 3, 4.5}.at(corner())); }

  private:
    bool high(int pin) const { return is_high(in(pin)); }
    // The clock of a flip-flop is its CE or the common CC.
    bool clocked(int f) const { return high(IN + 4 * f + 1) || high(CCH); }

    void update(Time delay) {
        for (int f = 0; f < 2; f++) {
            const int base = IN + 4 * f;
            const bool set = high(base + 2), reset = high(base + 3), c = clocked(f);
            bool q = q_[f], qn = !q_[f];
            if (set || reset) { // they override the clock; both at once is not defined: both outputs go high
                q = set, qn = reset;
                q_[f] = set && !reset;
            } else if (c && !clock_[f]) { // the slave takes the master at the rising edge
                q_[f] = high(base);
                q = q_[f], qn = !q_[f];
            }
            clock_[f] = c;
            // A closed switch pulls the output low.
            drive(LOW + 2 * f, !q, delay);
            drive(LOW + 2 * f + 1, !qn, delay);
        }
    }

    bool q_[2] = {}, clock_[2] = {};
};

} // namespace

THESEUS_MODULE("mc10531", FlipFlops, kPins)
