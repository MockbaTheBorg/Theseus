// 74LS163A: synchronous 4-bit binary counter that clears at the next rising clock. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS060); the shortest delays are estimates.
#include "../synccounter.h"

namespace {

class Chip : public theseus::SyncCounter {
  public:
    explicit Chip(const theseus::Params &) : SyncCounter({true, {6, 15, 27}, {8, 20, 35}, {4, 9, 14}, {8, 20, 28}}) {}
};

} // namespace

THESEUS_MODULE("74ls163", Chip, theseus::kSyncCounterPins)
