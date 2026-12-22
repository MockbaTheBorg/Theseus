// Solderless breadboards with parts and wires plugged in. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <optional>
#include <set>

#include "netlist.h"

namespace theseus {

// Holes are 2.54 mm apart, which is two steps of the sheet's grid. Positions of boards and of everything
// on them are multiples of this; only instruments beside the boards use the finer grid.
constexpr int kPitch = 2 * kGrid;

// A terminal strip of twice five holes per column, with a supply rail at one or both long sides, or one
// rail alone. All together are a board of 830 points, or of 400 with 30 columns.
// The little ones of 170 points have 17 columns and no rails.
//
// Columns and rows count as on a lying board with both rails; a board that stands is that one turned
// clockwise, so that column 1 is at the top and the first rail at the right.
struct Board {
    Point at; // the corner at the top left
    bool split = false, split_second = false; // the rails are interrupted in the middle
    int columns = kColumns;
    bool first = true, strips = true, second = true; // what there is: rail, terminal strip, rail
    bool vertical = false;
    int group = 0; // boards with the same one are snapped together; 0: alone

    static constexpr int kColumns = 63, kShort = 30, kMini = 17, kWidth = 64, kHeight = 21;
    static constexpr int kTop = 5, kBottom = 12; // first rows of the halves: j and e
    static constexpr int kRail = 3, kStrip = 15; // how wide the pieces are, in pitches

    int length() const { return columns + 1; } // in pitches
    int height() const { return kRail * first + kStrip * strips + kRail * second; }
    Box area() const {
        return {at.x, at.y, at.x + (vertical ? height() : length()) * kPitch, at.y + (vertical ? length() : height()) * kPitch};
    }
    Point hole(int column, int row) const;
    Point local(Point) const; // column and row times kPitch; also between holes
    bool has_hole(Point) const;
    // The same point for all holes that are connected inside the board: the first of them.
    Point strip(Point hole) const;
    std::vector<Point> holes() const;
    std::string name(Point hole) const; // "a12", "top + rail"
    // 0 for the first rail, 1 for the second, or nothing. Also between its holes.
    std::optional<int> rail_at(Point) const;

    struct Line { // a row of a rail, or half of it
        bool plus;
        bool turned; // the half behind the interruption
        std::vector<Point> holes;
    };
    std::vector<Line> lines() const;
};

// The body of a part and where its leads are. Rows of the leads are in pitches, pin 1 at the origin.
struct Package {
    enum Kind {
        Beside, // too big, or no part of the board: drawn as its symbol, wires go to its pins
        Dip,
        Leads, // two leads that can be bent to any distance
        Inline, // transistors and the like
        Trimmer,
        Tact, // a push button with four legs
        Header, // a small board on a row of pins, such as an LCD module: "protoboard" in module.json
        Pins,   // a connector: pins in a strip of plastic, in one or two rows
    };
    struct Lead {
        std::string number;
        Point at;
    };
    Kind kind = Beside;
    std::vector<Lead> leads;
    int span = 0;   // of two leads, when nothing else was chosen
    Box body;       // around the leads, in units
    Box covers;     // holes in here cannot be used while the part is plugged in
    std::string name; // TO-92...
    // A module on a header can have boards of several sizes, chosen by a parameter; `body` is that of its default.
    std::string param;
    std::map<std::string, Box> bodies, windows; // by value of the parameter
    Box window;                                 // of a display, in units around pin 1 like the body
};
const Package &package_of(const ModuleInfo &);

// `place.at` is the hole of pin 1. Parts beside the boards are placed as on a sheet.
struct BoardPart : Part {
    Point second; // the hole of the other lead, for packages with two leads
};

struct BoardWire {
    std::vector<Point> points; // the ends, and the corners between them if it is a flat one
    bool flat = false;         // cut to length and lying on the board; otherwise a flexible jumper
    std::string colour = "green";
};

struct Protoboard {
    std::vector<Board> boards;
    std::vector<BoardPart> parts;
    std::vector<BoardWire> wires;
    std::vector<Note> notes;

    bool empty() const { return boards.empty() && parts.empty() && wires.empty() && notes.empty(); }
    const Board *board_at(Point hole) const; // null if there is no hole
    std::string hole_name(Point) const;      // with the number of the board if there are several
    Box bounds(const SymbolStore &) const;
};

struct PlugPoint { // where a part meets the board
    int pin; // index into ModuleInfo::pins, or -1 for a lead that the chip does not use
    Point at;
};
std::vector<PlugPoint> plug_points(const BoardPart &, const SymbolStore &);
// The area of a part's body on the board.
Box body_of(const BoardPart &, const SymbolStore &);
// Body and display window of a module on a header, for the size that its parameter chose; not turned.
std::pair<Box, Box> header_board(const Package &, const BoardPart &);

// Boards as they are sold: "830", "400", "170", "strip", "short strip", "rail", "short rail", and "bb-105", a plate
// with four strips, seven rails and binding posts.
Protoboard board_preset(const std::string &name, bool vertical);
extern const std::vector<std::pair<std::string, std::string>> kBoardPresets; // name and text
// Hardware such as binding posts is only a place to connect wires, and no part of the circuit.
bool is_hardware(const ModuleInfo &);

std::set<int> snapped_together(const Protoboard &, const std::set<int> &boards); // with these
// Posts are fixed to a plate: to the one of the board that is nearest.
std::set<int> hardware_of(const Protoboard &, const std::set<int> &boards, const SymbolStore &);
void snap_together(Protoboard &, const std::set<int> &boards); // and the boards that they touch
// How far to move boards further so that they lie edge to edge with others that are close.
Point towards_neighbours(const Protoboard &, const std::set<int> &moving);
Protoboard taken_apart(const Protoboard &, int board); // into strip and rails

// Corners follow when an end has moved.
void straighten(BoardWire &);
// With one of its segments pushed to the side.
BoardWire bent(const BoardWire &, std::size_t segment, Point by);
// How bends are made, and how much of the ends is bare, in millimetres.
constexpr double kBend = 2.0, kBareEnd = 7.0;
double length_mm(const BoardWire &); // what is seen of it, without the bare ends
int jumper_mm(const BoardWire &);    // the shortest common size that reaches
struct CutLine {
    std::string colour;
    int visible, cut; // millimetres
    std::vector<std::string> places; // "a12 - b30"
};
std::vector<CutLine> cut_list(const Protoboard &, double bare_end = kBareEnd);

// Items with everything that is plugged into moved boards taken along.
struct Items {
    std::set<int> boards, parts, wires, notes;
};
Protoboard moved(const Protoboard &, const Items &, Point by, const SymbolStore &);
// Chips can only stand across the middle of a board, so they are turned by half; others by a quarter.
void turn(BoardPart &, const SymbolStore &);
// Turns a part that is in place. Wires to an instrument stay at their connectors.
Protoboard turned(const Protoboard &, int part, const SymbolStore &);

// What is plugged in where, and which holes lie under a chip.
struct Holes {
    std::map<Point, int> used;
    std::set<Point> covered;
    Holes(const Protoboard &, const SymbolStore &);
    bool free(Point p) const { return !used.contains(p) && !covered.contains(p); }
};

// Why these parts and wires cannot be where they are, or nothing. Everything else must be in order already.
std::string cannot_place(const Protoboard &, const std::set<int> &boards, const std::set<int> &parts,
                         const std::set<int> &wires, const SymbolStore &);

// Wishes give nets the names of the sheet, if there is one.
Netlist extract_netlist(const Protoboard &, const SymbolStore &, const Netlist *sheet = nullptr);
// For showing what is connected: the holes of every net, by name. Strips that are empty are left out.
std::map<Point, std::string> strip_nets(const Protoboard &, const SymbolStore &, const Netlist *sheet = nullptr);

Comparison compare(const Schematic &, const Protoboard &, const SymbolStore &);

// The part of the sheet with this reference, as it would be put on a board; supplies as "#VCC".
std::optional<BoardPart> part_from_sheet(const Schematic &, const std::string &ref, const SymbolStore &);
// Finds a place for every part of the sheet that is missing, and adds boards if there is no room.
Protoboard with_missing_parts(const Schematic &, Protoboard, const SymbolStore &);
// Adds jumpers for all connections that are missing, as far as there are free holes.
Protoboard with_missing_wires(const Schematic &, Protoboard, const SymbolStore &);

// Parts of the board take over values and compatible types from the parts of the sheet with their reference.
void follow_sheet(const Schematic &, Protoboard &, const SymbolStore &);

extern const std::vector<std::string> kWireColours;

} // namespace theseus
