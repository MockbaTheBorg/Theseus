// Relay: a coil that pulls contacts over, after a while, and lets them go. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "theseus/module.h"

namespace theseus {

// How a kind of relay moves: the time from the coil's current to the contact, and how its springs bounce.
struct RelayTiming {
    Delay operate, release; // until the normally open contact closes; until it opens again
    Time bounce_step;       // the springs hit each other after 20, 35, 50 and 57 of these
};

// The current of the coil is compared in module.json, for both directions, into PLUS and MINUS. ON drives the
// normally open contacts. A changeover (form C) relay also has normally closed contacts, driven by OFF, that open
// before the others close, and close after they open. The pins of the module come before PLUS, MINUS, ON and OFF.
class Relay : public Module {
  public:
    Relay(const Params &p, int plus, bool changeover, RelayTiming timing)
        : plus_(plus), bounces_(p.flag("bounce", true)), changeover_(changeover), timing_(timing) {}

    void start() override {
        sensitive(plus_);
        sensitive(plus_ + 1);
        drive(plus_ + 2, false, 0);
        if (changeover_)
            drive(plus_ + 3, true, 0);
        on_change();
    }
    void on_change() override {
        const bool pulled = is_high(in(plus_)) || is_high(in(plus_ + 1));
        if (pulled == pulled_)
            return;
        pulled_ = pulled;
        const int on = plus_ + 2, off = plus_ + 3;
        const Time first = (pulled ? timing_.operate : timing_.release).at(corner());
        drive(on, pulled, first);
        if (changeover_) // the blade leaves one contact before it reaches the other
            drive(off, !pulled, pulled ? first / 2 : first + first / 2);
        if (pulled && bounces_) // the springs hit each other a few times
            for (const auto &[at, v] : {std::pair{20, false}, {35, true}, {50, false}, {57, true}})
                drive(on, level(v), first + at * timing_.bounce_step, Strength::Strong, DelayMode::Transport);
    }

  private:
    int plus_;
    bool bounces_, changeover_, pulled_ = false;
    RelayTiming timing_;
};

} // namespace theseus
