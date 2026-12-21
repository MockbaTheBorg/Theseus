// Routing that may also move the parts. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "route.h"

namespace theseus {

struct RoomProgress {
    int tries = 0, better = 0; // placements routed, and those that were better than all before
    int left = 0;              // connections without a way on the best board so far
    double length = 0;         // of its tracks, in millimetres
    bool finishing = false;    // the best placement is being routed with care
};
struct RoomMade {
    Routed routed;
    int moved = 0;                         // parts that are elsewhere now
    std::size_t left_before = 0;           // connections without a way where the parts were
    double before = 0, after = 0;          // copper_length() where the parts were, and now
};
// Routes the whole board again, moving and turning the parts that are not locked where the tracks are crowded. A
// placement stays only if its board has more connections or, with all of them, shorter tracks and fewer vias. The edge of
// the board stays. All tracks and vias are taken up first. `control` gives the time and Stop; its own progress is not used.
RoomMade make_room(const Schematic &, Pcb &, const SymbolStore &, const RouteControl &,
                   const std::function<void(const RoomProgress &)> &progress = {});

} // namespace theseus
