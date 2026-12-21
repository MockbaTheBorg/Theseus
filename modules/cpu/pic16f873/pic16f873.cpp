// PIC16F873 and 16F873A. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../pic14.h"

namespace {

class Chip : public theseus::pic14::Pic {
  public:
    explicit Chip(const theseus::Params &p) : Pic(p, false) {}
};

} // namespace

THESEUS_MODULE("pic16f873", Chip, theseus::pic14::kPins873)
