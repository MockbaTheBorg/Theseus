// The drawing, and the circuit it stands for. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "plot.h"
#include "symbol.h"

namespace theseus {

// One unit of a component: a whole chip, or one gate of it. Parts with the same reference are
// the same component and keep the same module and parameters.
struct Part {
    std::string ref, module;
    int unit = 1;
    Placement place;
    std::map<std::string, std::string> params; // only those that differ from the default
    std::string footprint{}; // on a board: the package, one of the module's; empty: the first
    bool locked = false;   // on a board: arranging the parts leaves it where it is
};

struct Wire {
    Point a, b;
};

// Every label with the same text is the same net, wherever it is on the sheet.
struct Label {
    std::string text;
    Point at;
    int rotation = 0; // quarter turns; 0 reads to the right of the point, 2 to the left
};

struct Note {
    std::string text;
    Point at;
    int size = 127;
};

struct Schematic {
    std::vector<Part> parts;
    std::vector<Wire> wires;
    std::vector<Label> labels;
    std::vector<Note> notes;
    std::vector<Point> no_connects; // pins left open on purpose
    std::vector<Plot> plots;

    bool empty() const { return parts.empty() && wires.empty() && labels.empty() && notes.empty() && plots.empty(); }
    std::string free_reference(const std::string &prefix) const; // U1, U2...
    // Lowest unit of `ref` that is not on the sheet, or 0.
    int free_unit(const std::string &ref, const SymbolStore &) const;
    Box bounds(const SymbolStore &) const;

    // Joins wires that continue each other, and drops those without length.
    void tidy(const SymbolStore &);

    // Points where more than two things meet, which get a dot.
    std::vector<Point> junctions(const SymbolStore &) const;
    // Pins that no wire, label or other pin touches.
    std::vector<Point> open_pins(const SymbolStore &) const;
};

struct PlacedPin {
    int part;             // index into Schematic::parts
    const SymbolPin *pin;
    Point at;
};
std::vector<PlacedPin> placed_pins(const Schematic &, const SymbolStore &);
bool on_wire(const Wire &, Point);
bool unit_has(int unit_of_item, int unit); // item belongs to this unit, or to all

// The net that a supply symbol names.
std::string supply_net(const Part &, const SymbolStore &);
// A parameter of a part, or else its default; empty if the module has no such parameter.
std::string param_of(const Part &, const SymbolStore &, const std::string &name);
// Whether protoboards and printed circuit boards have the part: not when its parameter "board" is off.
bool on_boards(const Part &, const SymbolStore &);

// A switch that connects one of several contacts, by the "selector" of its module.json. Positions count from 1.
struct Selector {
    std::string param;
    std::vector<std::string> contacts; // names of pins, as far as its stop lets it turn
    int position = 1;
};
std::optional<Selector> selector_of(const Part &, const SymbolStore &);
// The pins that the shunts of a jumper join, as indexes; none for other parts, or for shunts that make no sense.
std::vector<std::pair<int, int>> shunts_of(const Part &, const SymbolStore &);

struct Netlist {
    theseus::Json circuit; // what load_circuit() reads
    std::vector<std::string> wire_nets, label_nets;        // by index, empty if connected to no pin
    std::map<std::pair<std::string, std::string>, std::string> pin_nets; // (reference, pin name)
    std::vector<std::string> without_supply; // chips whose supply unit is not on the sheet
    std::vector<Warning> warnings;           // about subcircuits
    // For each subcircuit, by full reference: the nets of its sheet and what they are called in `circuit`.
    std::map<std::string, std::map<std::string, std::string>> inner;
};
// Only what is drawn is connected. A circuit with entries in `without_supply` must not run.
inline constexpr const char *kNoSupply = "its supply pins are not on the sheet. Right click the chip to place them.";
Netlist extract_netlist(const Schematic &, const SymbolStore &);

} // namespace theseus
