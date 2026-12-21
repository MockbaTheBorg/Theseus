// Circuits drawn inside of a part. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "schematic.h"

namespace theseus {

// What a part contains. Parts whose module is "sub:" and the key of one of these in Project::insides are
// made of it, so copies of a part share the contents. Nothing but its pins connects it with the outside,
// except that symbols of supplies it has no pins for mean the same supply everywhere.
//
// On the inner sheet, every pin of the chip is a unit of one part of the module "pins:" and the same key.
// There, VCC and GND are the supply pins of the chip if it has any.
struct Inside {
    std::string base;      // module that gives the pins, such as "epm7128s", or nothing
    std::string title;
    std::string footprint; // as in module.json; empty: no package
    std::vector<PinInfo> pins;
    Schematic sheet;
};
using Insides = std::map<std::string, Inside>;

constexpr const char *kPinsRef = "#PINS"; // reference of the pins on every inner sheet
constexpr int kPinNameLimit = 16;         // longer names would not fit into the symbol

inline bool is_subcircuit(const std::string &module) { return module.starts_with("sub:"); }
inline bool is_pins(const std::string &module) { return module.starts_with("pins:"); }
inline std::string inside_key(const std::string &module) { return module.substr(module.find(':') + 1); }
// A part of the library that becomes a subcircuit when it is placed.
inline bool is_template(const ModuleInfo &m) { return m.behavior.value("subcircuit", false); }
inline bool is_supply_pin(const PinInfo &p) { return p.type == "power" || p.type == "ground"; }
// Subcircuits without a package that fits into a protoboard cannot be put on one.
bool fits_boards(const ModuleInfo &);

Inside new_inside(const ModuleInfo &library_part); // with its pins at the edges of an empty sheet
void place_pins(Inside &, const std::string &key); // puts the pins that are missing at the edges
std::string free_key(const Insides &, const std::string &wish);
// Why these pins cannot be, or nothing.
std::string pins_problem(const std::vector<PinInfo> &);

// The parts and symbols that stand for them. To be repeated when pins or keys change.
void define(SymbolStore &, const Insides &);

bool contains(const Insides &, const std::string &outer, const std::string &key); // also deeper, and itself
// Those that these parts need, directly or deeper.
Insides used_insides(const std::vector<Part> &, const Insides &);

// Puts the contents of all subcircuits into the circuit. Their parts are called "U5/U1", and their nets too.
void flatten(Netlist &, const Insides &, const SymbolStore &);

// Every part, also inside of others, with its full reference.
struct Instance {
    std::string ref;
    const Part *part;
};
std::vector<Instance> instances(const std::vector<const Part *> &, const Insides &);

// Lets wires and labels follow pins that have moved because the pins of a subcircuit were changed.
// `renumbered`: from old to new numbers; pins that are not in it are gone.
void reattach(Schematic &, const std::string &module, const Symbol &before, const Symbol &after,
              const std::map<std::string, std::string> &renumbered);
// Gives a subcircuit other pins, title and footprint. What was connected to a pin that stays, inside and
// outside, stays connected. Throws if these pins cannot be.
void change_pins(Schematic &main, Insides &, SymbolStore &, const std::string &key, const Inside &wanted);
// The same contents under another key.
Inside copied(const Inside &, const std::string &from, const std::string &to);

} // namespace theseus
