// Reed relay: a contact in a glass tube, inside of a coil. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "relay.h"

namespace theseus {

inline constexpr RelayTiming kReedTiming{{100e3, 200e3, 400e3}, {20e3, 50e3, 100e3}, kUs};

class Reed : public Relay {
  public:
    explicit Reed(const Params &p) : Relay(p, 6, false, kReedTiming) {}
};

class ChangeoverReed : public Relay {
  public:
    explicit ChangeoverReed(const Params &p) : Relay(p, 6, true, kReedTiming) {}
};

inline constexpr const char *kReedPins[] = {"1", "14", "7", "8", "C1", "C2", "PLUS", "MINUS", "ON"};
inline constexpr const char *kChangeoverPins[] = {"1", "14", "7", "8", "C1", "C2", "PLUS", "MINUS", "ON", "OFF"};

} // namespace theseus
