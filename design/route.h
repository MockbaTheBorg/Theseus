// Lays the tracks that a printed circuit board still misses. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>

#include "pcb.h"

namespace theseus {

struct Routed {
    int made = 0;                // connections laid
    std::vector<Missing> failed; // those for which no way was found
};

// Lays tracks and vias for the connections of the sheet that the board still misses, shortest first, on a grid
// of 1.27 mm and at 45 degrees. A track joins its net at the nearest copper, a pad or the middle of a track.
// Connections that find no way there are tried on grids of 0.635 and 0.3175 mm. The front prefers to run across and the
// back along, as boards with two sides are usually routed; with one side there are wire jumpers instead of vias. What is
// on the board stays, and the new copper keeps to its rules.
struct RouteProgress {
    int laid = 0, total = 0; // connections of this round
    int taken_up = 0;        // connections taken up to make room, so far
    int round = 1;
    bool fewer_vias = false; // in the last pass, which lays connections with vias again
    bool improving = false;  // after all is laid: `laid` of `total` connections tried again for a shorter way
    int better = 0;          // connections that found one, so far
};
// For a router that runs on its own thread: `progress` is called from that thread now and then, and when `stop`
// becomes true the router ends soon, with the board that had the most connections so far. After `seconds` it ends
// as well: what time is left once everything is laid goes to making the tracks shorter and the vias fewer, first
// one connection at a time, then by laying everything again in other orders until three tries gain nothing.
struct RouteControl {
    std::function<void(const RouteProgress &)> progress;
    const std::atomic<bool> *stop = nullptr;
    double seconds = 60;
    std::vector<std::string> only{}; // nets to lay, when not all
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max(); // set by autoroute
    bool stopped() const {
        return (stop && stop->load(std::memory_order_relaxed)) || std::chrono::steady_clock::now() > deadline;
    }
};
Routed autoroute(const Schematic &, Pcb &, const SymbolStore &, const RouteControl & = {});
// The same without looking for shorter ways, and with one round only, to compare boards; `control.deadline` is the end.
// Each `order` other than 0 lays the connections in another order.
Routed route_quickly(const Schematic &, Pcb &, const SymbolStore &, const RouteControl &, unsigned order = 0);
// What the router makes small: the length of all tracks, with each via as so much of it.
double via_length(const Pcb &);
double copper_length(const Pcb &);

// Ways for tracks drawn by hand, around the copper of other nets, on a grid of 0.635 mm and at 45 degrees. It is
// made once for a board, which takes a moment, and then asked as often as the mouse moves.
class Wayfinder {
  public:
    Wayfinder(const Pcb &, const SymbolStore &, const Netlist &sheet);
    ~Wayfinder();
    // Tracks of `net` (empty: a net of its own) from `from` to `to`: on `side` only, or with vias when `vias`. The
    // search keeps within `window` of the box around both ends. Nothing when there is no way.
    struct Way {
        std::vector<Track> tracks;
        std::vector<Via> vias;
    };
    std::optional<Way> find(Point from, Point to, Layer side, const std::string &net, bool vias, int window = 1000) const;

  private:
    struct Data;
    std::unique_ptr<Data> d_;
};

// Finishing a track drawn by hand: from `from`, the end of copper of `net`, to the nearest pad of the same net
// that this copper does not reach yet, with vias if need be. Nothing when there is no such pad or no way to it.
std::optional<Wayfinder::Way> finish_track(const Pcb &, const SymbolStore &, const Netlist &sheet, const Wayfinder &,
                                           Point from, Layer side, const std::string &net);

} // namespace theseus
