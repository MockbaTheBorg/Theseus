// Bus keeper: each line keeps, as a weak drive, the last level that something else gave it.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

namespace {

const char *const kPins[] = {"D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7"};

class Keeper : public theseus::Module {
  public:
    explicit Keeper(const theseus::Params &) {}

    void start() override { sensitive(0, 8, theseus::Edge::Both); }

    void on_change() override {
        for (int i = 0; i < 8; i++) {
            if (!changed(i))
                continue;
            theseus::Strength strength;
            const theseus::Level l = others(i, strength);
            if ((l == theseus::Level::Low || l == theseus::Level::High) && l != held_[i]) {
                held_[i] = l;
                drive(i, l, 0, theseus::Strength::Weak, theseus::DelayMode::Transport);
            }
        }
    }

  private:
    theseus::Level held_[8] = {theseus::Level::Z, theseus::Level::Z, theseus::Level::Z, theseus::Level::Z,
                               theseus::Level::Z, theseus::Level::Z, theseus::Level::Z, theseus::Level::Z};
};

} // namespace

THESEUS_MODULE("bus-keeper", Keeper, kPins)
