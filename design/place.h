// Putting the parts of a printed circuit board where their connections are short. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>

#include "pcb.h"

namespace theseus {

struct Arranged {
    double before = 0, after = 0; // the length of the connections, as the half perimeter of each net, in mm
    bool grown = false;           // the board was made bigger, as the parts did not fit
};

// Moves and turns every part that is not locked, so that the nets get short while the parts keep a gap of
// `gap` between their bodies, by simulated annealing for about `seconds`. Locked parts stay and count, and the holes
// for screws stay where they are, with nothing over them.
// The parts stay on their side and inside the board. With `keep_size`, the board keeps its size, and when the parts
// do not fit on it with room for their tracks this throws, telling the size needed, and changes nothing; without,
// the board becomes as big as the parts need, for a board whose outline is not yet drawn.
// Big nets, such as the supplies, count for less, as they usually go to planes or wide tracks.
// The tracks and vias go, as the pads they met have moved; copper planes stay.
Arranged arrange_parts(const Schematic &, Pcb &, const SymbolStore &, double seconds = 20, int gap = 254,
                       const std::atomic<bool> *stop = nullptr, bool keep_size = true);
// The width and height of a board of the shape of this one that arrange_parts() finds big enough for its parts.
Point room_for_parts(const Pcb &, const SymbolStore &, int gap = 254);

} // namespace theseus
