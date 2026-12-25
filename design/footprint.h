// The copper and outline of a part on a printed circuit board. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "symbol.h"

namespace theseus {

struct Pad {
    enum Shape { Round, Rect, Oval };
    std::string number;
    Point at;              // the centre, from the origin of the footprint
    int width = 0, height = 0;
    Shape shape = Round;
    int drill = 0; // 0: a pad on the surface of the front, without a hole
    bool bare = false; // nothing is soldered to it: no solder paste
};

// Positions are in the units of the sheet, y downwards, as in KiCad. The origin is pad 1 for parts with leads.
struct Footprint {
    std::string name;
    std::vector<Pad> pads;
    std::vector<std::pair<Point, Point>> silk; // lines of the outline on the silkscreen
    Box body;     // what the part covers; parts on one side must not overlap
    bool guessed = false; // the name is not known: a row of pins for every pin of the module
};

// Made from the name of the footprint in KiCad's libraries, which module.json gives. A part without a footprint,
// such as an instrument, gets a pin header to plug it in; a supply symbol one pad for the wire of the supply.
// `footprint` chooses one of its packages; empty, or one it does not have: the first. Made once for each.
const Footprint &footprint_of(const ModuleInfo &, const std::string &footprint = {});
bool is_smd(const Footprint &); // no pad has a hole
bool is_bare(const Footprint &); // only copper to touch with a probe, and no part to mount
// The first package with surface mount pads, or with holes; empty when that is the first package, or none is.
// Bare pads are only taken when they are asked for.
std::string preferred_footprint(const ModuleInfo &, bool smd);

} // namespace theseus
