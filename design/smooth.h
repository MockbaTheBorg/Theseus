// The last touch on the copper: round corners and teardrops. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <utility>

#include "pcb.h"

namespace theseus {

// The board keeps its straight tracks; only what is drawn, printed or made of them is smoothed. Every bend, teardrop
// and fillet keeps the clearances of the rules: it is smaller where there is less room, and left out where there is none.
struct Bend { // an arc between two tracks, in place of their corner
    Point from, to;
    std::pair<double, double> centre, middle; // of its circle; of the arc
    bool clockwise; // from `from` to `to`, as the board is seen from the front
    std::size_t track; // one of the two
};
struct Drop { // copper that widens a track into a pad or via, or fills the inner corner of a fork
    std::vector<Point> outline;
    Layer layer;
    std::string net;
};
struct Smooth {
    std::vector<Track> tracks; // those of the board, in their order, cut short where a bend begins
    std::vector<Bend> bends;
    std::vector<Drop> drops;
};
// What Pcb::rounded and Pcb::teardrops ask for; `nets` as from intended_nets().
Smooth smoothed(const Pcb &, const std::vector<PlacedPad> &, const CopperNets &nets);
// An arc as a chain of points.
std::vector<Point> points_of(const Bend &);

} // namespace theseus
