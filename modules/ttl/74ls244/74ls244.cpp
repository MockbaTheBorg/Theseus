// 74LS244: eight buffers with three-state outputs, in two groups of four. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS144); the shortest delays are estimates.
#include "../buffers.h"

namespace {

class Chip : public theseus::Buffers {
  public:
    explicit Chip(const theseus::Params &) : Buffers({{5, 12, 18}, {7, 17, 30}, {5, 12, 25}, false, 4, 4}) {}
};

} // namespace

THESEUS_MODULE("74ls244", Chip, theseus::kBufferPins)
