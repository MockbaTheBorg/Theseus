// PIC16F84A. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../pic14.h"

namespace {

class Chip : public theseus::pic14::Pic {
  public:
    explicit Chip(const theseus::Params &p) : Pic(p, true) {}
};

} // namespace

THESEUS_MODULE("pic16f84a", Chip, theseus::pic14::kPins84)
