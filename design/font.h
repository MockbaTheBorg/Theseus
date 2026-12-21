// A font of straight strokes, for the silkscreen of printed circuit boards. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "symbol.h"

namespace theseus {

// The strokes of a line of text in capitals, centred on `place.at`, `height` tall, turned and mirrored as `place`
// says. A stroke from a point to itself is a dot.
std::vector<std::pair<Point, Point>> text_strokes(const std::string &, const Placement &place, int height);
// How wide a line of text is.
int text_width(const std::string &, int height);

} // namespace theseus
