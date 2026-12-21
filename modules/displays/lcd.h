// What all LCD modules here share: how dark their dots get, and how the window and the command line see them.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "theseus/module.h"

namespace theseus {

// A multiplexed LCD gives all of its dots a voltage. Those that should be dark only get more of it, and the more
// rows there are, the smaller is the difference. So the voltage must be right: too low, and nothing is seen; too
// high, and everything gets dark.
struct Glass {
    double rows, bias;        // 1/rows duty, 1/bias bias
    double threshold, width;  // effective volts at which dots start to show, and from there to black
    std::uint8_t darkness(double volts, bool on) const {
        const double a = on ? bias : bias - 2;
        const double effective = std::abs(volts) / bias * std::sqrt((a * a + rows - 1) / rows);
        const double x = std::clamp((effective - threshold) / width, 0.0, 1.0); // not a number: 0
        return static_cast<std::uint8_t>(std::isnan(x) ? 0 : std::lround(255 * x * x * (3 - 2 * x)));
    }
};

// From 0 to 255, by the voltage at the lamp and its resistor.
inline std::uint8_t backlight(double volts, double forward, double ohms) {
    const double amperes = (volts - forward) / ohms;
    return static_cast<std::uint8_t>(amperes > 0 ? std::min(255.0, 255 * std::sqrt(amperes / 0.015)) : 0); // NaN: 0
}

// The message "frame": columns (two bytes, the low one first), rows, width and height of a character or 0,
// backlight, then the darkness of each dot, row by row.
inline std::vector<std::uint8_t> frame(int columns, int rows, int wide, int high, std::uint8_t light) {
    std::vector<std::uint8_t> f{static_cast<std::uint8_t>(columns), static_cast<std::uint8_t>(columns >> 8), static_cast<std::uint8_t>(rows),
                                static_cast<std::uint8_t>(wide), static_cast<std::uint8_t>(high), light};
    f.resize(6 + static_cast<std::size_t>(columns) * rows);
    return f;
}

} // namespace theseus
