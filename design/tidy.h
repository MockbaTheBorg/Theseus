// Making tracks shorter and straighter once they are laid. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <memory>

#include "pcb.h"

namespace theseus {

// Where new copper of a net may go: the clearance of the rules to the copper of every other net, the edge of the
// board, and nothing over a hole of another net. Copper can be left out, as if it had been taken away, and new
// copper added as it is laid.
class Clearance {
  public:
    Clearance(const Pcb &, const SymbolStore &, const CopperNets &nets);
    Clearance(const Pcb &, const std::vector<PlacedPad> &, const CopperNets &nets);
    ~Clearance();
    // A track from a to c of this width, on one side, for `net` (empty: a net of its own).
    bool fits_track(Point a, Point c, int width, Layer side, const std::string &net) const;
    bool fits_via(Point at, int size, const std::string &net) const;
    void leave_out_track(std::size_t index);
    void add_track(const Track &, const std::string &net);

  private:
    struct Data;
    std::unique_ptr<Data> d_;
};

// The runs of track between pads, vias and forks, on one side, of the tracks from `first` on: each run is redrawn
// with the fewest pieces at 0, 45 and 90 degrees that keep clear of other nets and are not longer. Corners that a
// grid left behind go, and so do the odd angles near pads. Then corners of 90 degrees and sharper ones are cut off at 45
// degrees where there is room. Returns how many tracks were taken away.
int pull_tight(Pcb &, const SymbolStore &, const Netlist &sheet, std::size_t first = 0);

} // namespace theseus
