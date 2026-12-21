// Panasonic TQ2-5V: signal relay with two changeover contacts. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../relay.h"

namespace theseus {

// Operate time max. 3 ms (approx. 2 ms), release time max. 3 ms (approx. 1 ms), from the TQ datasheet.
class Tq2 : public Relay {
  public:
    explicit Tq2(const Params &p) : Relay(p, 8, true, {{1e6, 2e6, 3e6}, {0.5e6, 1e6, 3e6}, 10 * kUs}) {}
};

inline constexpr const char *kTq2Pins[] = {"A1", "A2", "11", "12", "14", "21", "22", "24", "PLUS", "MINUS", "ON", "OFF"};

} // namespace theseus

THESEUS_MODULE("tq2-5v", theseus::Tq2, theseus::kTq2Pins)
