// Printed circuit boards with copper on both sides. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <filesystem>

#include "board.h"
#include "footprint.h"

namespace theseus {

enum Layer { Front, Back };

// Nets of the sheet that want their own track width and clearance, such as the supplies.
struct NetClass {
    std::string name;
    int track = 25, clearance = 20;
    std::vector<std::string> nets;
};

// Sizes in the units of the sheet, hundredths of a millimetre. Made for boards from a small factory.
struct Rules {
    int track = 25;      // the narrowest track, and the width of new ones
    int clearance = 20;  // between copper of different nets
    int via = 70, via_drill = 35;
    int edge = 30;       // from copper to the edge of the board
    int ring = 13;       // the least copper around a hole
    std::vector<NetClass> classes;

    // The class of a net, or null for the nets that have the sizes above.
    const NetClass *class_of(const std::string &net) const {
        for (const NetClass &c : classes)
            for (const std::string &n : c.nets)
                if (!net.empty() && n == net)
                    return &c;
        return nullptr;
    }
    int track_of(const std::string &net) const { return class_of(net) ? class_of(net)->track : track; }
    int clearance_of(const std::string &net) const { return class_of(net) ? class_of(net)->clearance : clearance; }
    // Between copper of two nets: the larger of their clearances.
    int clearance_between(const std::string &a, const std::string &b) const {
        return std::max(clearance_of(a), clearance_of(b));
    }
    int widest_clearance() const {
        int out = clearance;
        for (const NetClass &c : classes)
            out = std::max(out, c.clearance);
        return out;
    }
};

// A part on the board. `place.mirror` puts it on the back: turned over, seen through the board.
using PcbPart = Part;

struct Track {
    Point a, b;
    int width = 25;
    Layer layer = Front;
};

struct Via {
    Point at;
    int size = 70, drill = 35;
};

// A hole for a screw that holds the board, without copper. The head of the screw and its nut or spacer cover a
// circle `clear` across on both sides, which copper and parts keep away from, copper by its clearance as well.
struct Hole {
    Point at;
    int drill = 320, clear = 600;
};
// The holes for the usual screws, with their heads.
struct Screw {
    const char *name;
    int drill, clear;
};
inline constexpr Screw kScrews[] = {{"M2", 220, 400}, {"M2.5", 270, 500}, {"M3", 320, 600}, {"M4", 430, 800}};
inline Box keepout_of(const Hole &h) {
    const int r = (h.clear + 1) / 2;
    return {h.at.x - r, h.at.y - r, h.at.x + r, h.at.y + r};
}

// A copper plane over one whole side of the board, for one net of the sheet, wherever the clearance to the copper
// of other nets allows. Pads of its net join it with four spokes, its tracks and vias join it fully.
struct Zone {
    std::string net;
    Layer layer = Back;
};

// Text on the silkscreen, centred on `at`, `size` tall. On the back it reads from the back, so seen from the
// front it is mirrored.
struct PcbText {
    std::string text;
    Point at;
    int size = 120;
    int rotation = 0; // quarter turns
    Layer layer = Front;
};

// On a board with one layer all copper is on the back, the parts with leads on the front and surface mount parts on the
// back. A track on the front is then a wire jumper: a straight piece of wire between two vias, which are its holes.
constexpr int kJumper = 60;          // the thickness of the wire
constexpr int kShortestJumper = 508; // between its holes

struct Pcb {
    int layers = 2;      // of copper, 2 or 1
    bool jumpers = true; // with one layer: the router may lay wire jumpers
    Box outline{0, 0, 10000, 8000}; // the edge of the board
    std::vector<PcbPart> parts;
    std::vector<Track> tracks;
    std::vector<Via> vias;
    std::vector<Hole> holes; // for screws
    std::vector<Zone> zones;
    std::vector<PcbText> texts; // on the silkscreen
    Rules rules;
    bool smd = false; // new parts take their first package with surface mount pads, if they have one
    bool names = true; // the silkscreen shows what the parts are, not only their references
    bool rounded = false;   // the copper is made with round corners; the tracks here keep theirs
    bool teardrops = false; // and widens where tracks meet pads, vias and each other
    int route_seconds = 60; // how long the router may take, most of it spent on shorter tracks once all is laid

    bool empty() const { return parts.empty() && tracks.empty() && vias.empty() && holes.empty(); }
    bool single() const { return layers == 1; }
    Box bounds(const SymbolStore &) const;
};

// Changes the number of layers. Tracks, vias and planes go when it changes, the parts move to the side that suits them,
// and vias get the size that a wire needs or, for two layers, the usual one.
void suit_side(const Pcb &, PcbPart &, const SymbolStore &);
void set_layers(Pcb &, const SymbolStore &, int layers, bool jumpers);
// Tracks and gaps wide enough to etch at home, or those that a small factory makes. The net classes grow with them.
void set_home_rules(Rules &);
void set_factory_rules(Rules &);

// Where the pads of the parts are, turned and moved as the parts are placed.
struct PlacedPad {
    int part;
    const Pad *pad;
    Point at;
    int width, height; // turned
    bool front, back;  // the sides with copper
    int pin;           // index into ModuleInfo::pins, or -1
};
std::vector<PlacedPad> placed_pads(const Pcb &, const SymbolStore &);
Box body_of(const PcbPart &, const SymbolStore &);
const Footprint &footprint_of(const PcbPart &, const SymbolStore &); // null module: throws
// Gives every part its first surface mount package, or its first with holes, and keeps that for new parts.
void prefer_packages(Pcb &, const SymbolStore &, bool smd);
// Changes the package of a part, its middle staying where it was.
void set_footprint(PcbPart &, const SymbolStore &, const std::string &footprint);
// A line of the silkscreen of a part, where it is on the board.
std::vector<std::pair<Point, Point>> silk_of(const PcbPart &, const SymbolStore &);
// The dashes that mark where a wire jumper goes, on the silkscreen of the front. They stop short of the solder
// rings at its ends.
std::vector<std::pair<Point, Point>> jumper_dashes(const Pcb &, const Track &);
// What a parts list calls a part: its first setting that is a number, such as 10k, or else its module.
std::string value_of(const PcbPart &);
// What the silkscreen calls a part, in short: "Z80" or "74LS32", and "4.7K" for a resistor. Empty for parts that need no
// name, such as supplies, switches and LEDs.
std::string silk_name(const PcbPart &, const SymbolStore &);
// All the text of the silkscreen: the reference of every part above it, the names of the parts in or below their
// outlines, and the texts of the board.
struct SilkText : PcbText {
    enum Kind { Reference, Name, Own } kind = Own;
    std::size_t index = 0; // of the part, or among the texts of the board
};
std::vector<SilkText> silk_texts(const Pcb &, const SymbolStore &);
std::vector<std::pair<Point, Point>> strokes_of(const PcbText &);
int pen_of(const PcbText &); // the width of its strokes
Box box_of(const PcbText &);

// The supply symbols of the sheet become one pad for each supply, with "#" and the net as reference. The board is
// as big as arranging its parts needs, with the parts on shelves in its corner.
Pcb pcb_from_sheet(const Schematic &, const SymbolStore &);
// Parts of the board take over values and compatible modules from the parts of the sheet with their reference.
void follow_sheet(const Schematic &, Pcb &, const SymbolStore &);
// Adds what the sheet has and the board not yet, beside what is there, and takes over values from the sheet.
Pcb with_sheet(const Schematic &, Pcb, const SymbolStore &);

// The copper decides what is connected: everything that touches on one side, and holes join both sides.
Netlist extract_netlist(const Pcb &, const SymbolStore &, const Netlist *sheet = nullptr);
// How the board differs from the sheet; `missing` are the lines of connections still to make.
Comparison compare(const Schematic &, const Pcb &, const SymbolStore &);
// The design rules, and what is too close or not on the board.
// With the sheet, the net classes count too.
std::vector<Problem> check_rules(const Pcb &, const SymbolStore &, const Netlist *sheet = nullptr);
// Of every track and via: the net it belongs to, by the names of the sheet. Empty when it touches no pad.
struct CopperNets {
    std::vector<std::string> pads, tracks, vias;
};
CopperNets copper_nets(const Pcb &, const SymbolStore &, const Netlist *sheet = nullptr);
// The net of the sheet that every piece of copper is meant for: a pad by its pin, a track or via by the pads that
// it touches through copper. Empty where there is none, or more than one.
CopperNets intended_nets(const Pcb &, const SymbolStore &, const Netlist &sheet);

// What the zones are made of, in order: dark strokes add copper, clear ones take it away again. A stroke is a box, or
// a line with round ends; a line from a point to itself is a disc.
struct Stroke {
    Point a, b;
    int width = 0;
    bool box = false; // then `area` is all of it
    Box area;
    bool dark = true;
};
struct ZoneFill {
    Layer layer = Back;
    std::string net;
    std::vector<Stroke> strokes;
};
std::vector<ZoneFill> fill_zones(const Pcb &, const SymbolStore &, const Netlist &sheet);

// Gerber files of copper, solder mask, silkscreen and edge, and Excellon files of the plated holes and of the holes
// for screws, as factories take them. Returns the names of the files written.
// Zones need the sheet, which tells the nets of the pads.
std::vector<std::string> write_fabrication(const Pcb &, const SymbolStore &, const std::filesystem::path &folder,
                                           const std::string &name, const Netlist *sheet = nullptr);

} // namespace theseus
