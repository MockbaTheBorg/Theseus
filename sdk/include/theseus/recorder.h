// What recording instruments and their windows tell each other. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The window sends RecorderSettings on channel "arm". The instrument then records one stretch of
// time around a trigger, sends it on channel "frame" as a RecorderHeader followed by the samples,
// and rests until it is armed again. While it rests it costs the simulation nothing.
#pragma once

#include <cmath>
#include <cstdint>

namespace theseus {

struct RecorderSettings {
    std::int64_t before = 0, after = 0; // the trigger, in picoseconds
    std::int64_t timeout = 0;           // record anyway after waiting this long; 0: never
    std::uint32_t used = 0;             // channels worth recording
    std::uint32_t mask = 0, value = 0;  // levels that these channels must have
    std::int32_t channel = -1;          // whose edge triggers; -1: the levels alone do
    std::uint32_t edges = 1;            // 1 rising, 2 falling, 3 both
    std::uint32_t request = 0;          // comes back in the header, to recognise late answers
    std::uint32_t reserved = 0;
    double level = NAN;                 // of an oscilloscope's trigger, in volts; not a number: automatic

    bool possible(int channels) const { // and not just any bytes
        constexpr std::int64_t kMost = 1'000'000'000'000'000; // 1000 s
        return before >= 0 && before <= kMost && after >= 0 && after <= kMost && timeout >= 0 && timeout <= kMost &&
               channel >= -1 && channel < channels;
    }
};

struct RecorderHeader {
    std::int64_t start, trigger, end;
    std::uint32_t samples, request;
    std::uint8_t triggered; // 0: recorded because of the timeout
    std::uint8_t full;      // the memory was too small for the whole stretch
};

// The levels of all channels from this moment on. Bits in x hide those in z and val.
struct RecorderSample {
    std::int64_t time;
    std::uint32_t val, z, x;
};

// What an oscilloscope sends instead: volts, or not a number where nothing drives the net.
struct ScopeSample {
    std::int64_t time;
    float volts[4];
};

// The answer of a bench supply on channel "outputs", after a "look": for each output with a current limit, what it
// gave since the last look. Outputs without a limit have no current to tell, and `limited` 0.
struct SupplyReading {
    double volts[3], amperes[3];
    std::uint8_t limited[3]; // 1: the output has a limit, 2: it is limiting now
    std::uint8_t tag[5] = {'P', 'S', 'U', 0, 0};
};

// The answer of a probe or meter on channel "reading", after a "look".
struct ProbeReading {
    char level;         // H, L, Z or X; V or A from a meter
    bool analog = false; // the net has analog parts, so that `value` says more than the level
    double hertz = 0;   // 0: not toggling
    double value = 0;   // volts or amperes, the mean since the last look in a meter
    double ripple = 0;  // effective value of what is left without the mean
};

} // namespace theseus
