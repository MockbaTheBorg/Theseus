// Project files and the design check. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>

#include "board.h"
#include "build.h"
#include "pcb.h"
#include "schematic.h"
#include "subcircuit.h"

namespace theseus {

enum class View { Sheet, Board, Pcb };

// An element of the control panel: a switch, a display or the like, by its full reference.
struct PanelItem {
    std::string ref, name; // empty name: the reference
    std::string look, colour; // such as "slide" and "red"; empty: the usual
    Point at;              // in pixels, if it was placed by hand
    double scale = 1;      // of a display
    bool placed = false, hidden = false;
};

struct Project {
    std::filesystem::path file; // empty until saved
    std::string name;
    bool has_sheet = true, has_board = false; // which views it is designed in
    bool has_pcb = false;                       // made from the sheet
    Schematic schematic;
    Protoboard board;
    Pcb pcb;
    Insides insides; // of the subcircuits
    std::string corner = "typ";
    bool strict = false;
    double speed = 1; // limit, times real time. 0: none
    std::vector<PanelItem> panel; // what differs from the usual
    std::vector<Build> builds; // programs for its chips, made before each run

    std::filesystem::path folder() const { return file.parent_path(); }
    void load(const std::filesystem::path &);
    void save() const; // without the insides that nothing uses. Replaces the file only when everything has been written
    Netlist drawn(View, const SymbolStore &) const;   // subcircuits are single parts in it
    Netlist netlist(View, const SymbolStore &) const; // with their contents, for the simulator
    // All parts of this view with the contents of subcircuits, and their full references.
    std::vector<Instance> everything(View) const;
};

// Everything worth knowing before building the circuit. Only runs when asked for.
std::vector<Problem> check_design(const Project &, View, const SymbolStore &);

} // namespace theseus
