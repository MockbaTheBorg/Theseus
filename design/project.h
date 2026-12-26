// Project files and the design check. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>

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
    std::string key;          // of the computer's keyboard, that works a push button: such as "A", "Return" or "Shift"
    Point at;              // in pixels, if it was placed by hand
    double scale = 1;      // of a display
    bool placed = false, hidden = false;
};

// A snapshot of what is operated on the control panel, by full reference: "true" or "false" for a switch, the
// position of a potentiometer or a rotary switch, and for an encoder its clicks since the circuit started.
struct Preset {
    std::string name;
    std::map<std::string, std::string> positions;
    bool operator==(const Preset &) const = default;
};

// What the debugger of one chip keeps with the project.
struct Watch {
    std::string space; // one of the address spaces the chip names, such as "memory" or "I/O"
    std::uint64_t first = 0, last = 0;
    bool read = false, write = true;
    bool operator==(const Watch &) const = default;
};
struct Watched { // bytes of a memory shown each time the chip stops
    std::string memory; // as the debugger lists it: "U3: RAM"
    std::uint64_t address = 0;
    int count = 1;
    bool operator==(const Watched &) const = default;
};
struct Debugging {
    std::vector<std::uint64_t> breakpoints;
    std::vector<Watch> watches;
    std::vector<Watched> watched{};
    bool operator==(const Debugging &) const = default;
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
    std::vector<Preset> presets;  // of the control panel
    std::vector<Build> builds; // programs for its chips, made before each run
    std::map<std::string, Debugging> debugging; // by the full reference of the chip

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
