// Editing the tracks of a printed circuit board: dragging a piece of track or a via while what joins it stays
// joined, and finding the copper that belongs together. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <map>
#include <optional>

#include "pcb.h"

namespace theseus {

// How far a track goes when the mouse moves by `by`: square to its own direction, in whole steps of `grid`, so that
// a track at 0, 45 or 90 degrees stays at that angle. A track at another angle follows the mouse.
Point drag_step(const Track &, Point by, int grid);

// Moves track `index` by `by`. A single track that joins it at an end, where there is no pad or via, is shortened or
// lengthened along its own direction to meet it; elsewhere a new piece of track joins the old end to the new one.
// Tracks that end up with no length go. Returns the index of the dragged track afterwards, or -1 if it went too.
int drag_track(Pcb &, const SymbolStore &, std::size_t index, Point by);

// Push and shove: the same moves, while tracks of other nets that come closer than their clearance are pushed
// aside, square to their own direction and in steps of `grid`, keeping their joints, and they push others in turn.
// Pads, vias, holes for screws and the edge of the board do not move. `nets` are those of the board before the
// change, as copper_nets() or intended_nets() give them. When the way cannot be cleared, nothing changes and the
// result is empty. Otherwise shove_drag gives what drag_track gives.
std::optional<int> shove_drag(Pcb &, const SymbolStore &, const CopperNets &nets, std::size_t index, Point by, int grid);
// Adds `tracks` of net `net` (empty for none) and pushes the others out of their way.
bool shove_route(Pcb &, const SymbolStore &, const CopperNets &nets, const std::vector<Track> &tracks,
                 const std::string &net, int grid);

// Moves via `index`, and with it the ends of the tracks on either side that end on it.
void drag_via(Pcb &, std::size_t index, Point by);

// The tracks and vias that touch one another, starting from a track (`via` false) or a via, without going through
// pads: what is usually called one track, from pad to pad.
struct Linked {
    std::vector<std::size_t> tracks, vias;
};
Linked linked_copper(const Pcb &, bool via, std::size_t index);

// One track, from a pad or fork to the next: its segments, with the vias it goes through. Copper before `first_track`
// and `first_via` in the lists of the board ends it too. Made once for a board, and good until that changes.
class Runs {
  public:
    struct Run {
        std::vector<std::size_t> tracks, vias;
        std::vector<Point> ends; // on pads, at forks, or on older copper; fewer than two when it ends nowhere or is a loop
    };
    Runs(const Pcb &, const std::vector<PlacedPad> &, std::size_t first_track = 0, std::size_t first_via = 0);
    Run of(bool via, std::size_t index) const;

  private:
    bool ends_at(Point, int sides) const;
    const Pcb &b_;
    const std::vector<PlacedPad> &pads_;
    std::size_t first_track_, first_via_;
    std::map<Point, std::vector<std::size_t>> tracks_, vias_; // by the points where they end
};

// Cuts every segment in two where another track or a via of its side ends on the middle of it, so that forks are
// ends of all that meets there; a segment that is there twice stays once. Returns the index that the segment `first` has afterwards.
std::size_t split_at_forks(Pcb &, std::size_t first = 0);

} // namespace theseus
