// Turns parts and connections into a circuit. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <functional>
#include <set>

#include "schematic.h"

namespace theseus {

// Sheets and protoboards tell it what touches what. Nodes are numbers that stay valid when joined.
class NetBuilder {
  public:
    explicit NetBuilder(const SymbolStore &store) : store_(store) {}

    int at(Point);
    int named(const std::string &net); // of labels and supplies
    int find(int node);                // the same number for all nodes of a net
    int node() { return fresh(); }     // one that belongs to no point
    void join(int a, int b) { parent_[find(a)] = find(b); }
    void wire(int a, int b); // the same, and the net exists even with a single pin

    // Adds a component, or another unit of it, or a supply. Throws if it contradicts what is there.
    const ModuleInfo &add(const Part &);
    void pin(const std::string &ref, const PinInfo &, int node);
    const std::map<Point, int> &points() const { return points_; }

    // Names and lists the nets. `wishes` has names for nets by pin.
    Netlist finish(const std::map<std::pair<std::string, std::string>, std::string> &wishes = {});
    std::string net_of(int node); // after finish(); empty if it is no net

  private:
    struct Pin {
        std::string ref;
        const PinInfo *info;
        int node;
    };
    int fresh();
    const SymbolStore &store_;
    std::vector<int> parent_;
    std::map<Point, int> points_;
    std::map<std::string, int> names_;
    std::vector<int> wired_;
    std::vector<Pin> pins_;
    std::map<std::string, Part> first_; // of each component
    std::map<std::string, Part> rails_; // supply symbols by name
    theseus::Json components_ = theseus::Json::object();
    std::map<int, std::string> used_;
};

struct Problem {
    std::string where, text;
};

// How a board differs from the sheet.
struct Missing { // a connection of the sheet
    Point a, b;
    std::string net;
};
struct Comparison {
    std::vector<Problem> problems;
    std::vector<Missing> missing;
    std::vector<std::string> parts; // of the sheet that are not on the board
};

// Where a pin of a part on a board touches the node of a builder.
struct Contact {
    std::string pin; // "U1.A0", as in a circuit; "#VCC.1" for a supply
    Point at;
    int node;
};
// What the sheet wants of the contacts of a board.
struct Wiring {
    std::map<std::string, std::string> wanted; // net of the sheet by pin
    std::vector<Contact> contacts;
    std::set<std::string> board_refs, sheet_refs;
    std::set<std::string> simulation_only; // parts of the sheet that the boards leave out
};
// A resistor the other way round is the same circuit: such parts follow what the rest of their nets says.
Wiring wiring(const Schematic &, const std::vector<Contact> &, const std::vector<const Part *> &parts, NetBuilder &,
              const SymbolStore &);
// Compares what a builder was told about a board with the sheet. `parts` are those on the board, `extra` more
// points of its nets that may end a missing connection, such as the ends of wires. `why_missing` says why a part of
// the sheet with this module is not on the board.
Comparison compare_contacts(const Schematic &, NetBuilder &, const std::vector<Contact> &,
                            const std::vector<const Part *> &parts, const std::vector<std::pair<int, Point>> &extra,
                            const SymbolStore &, const std::function<std::string(const ModuleInfo *)> &why_missing);

} // namespace theseus
