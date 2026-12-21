// 74LS161A: synchronous 4-bit binary counter that clears at once. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS060); the shortest delays are estimates.
#include "../synccounter.h"

namespace {

class Chip : public theseus::SyncCounter {
  public:
    explicit Chip(const theseus::Params &) : SyncCounter({false, {6, 15, 27}, {8, 20, 35}, {4, 9, 14}, {8, 20, 28}}) {}
};

} // namespace

THESEUS_MODULE("74ls161", Chip, theseus::kSyncCounterPins)
