// Graphs on the sheet, computed from the models when asked. SPDX-License-Identifier: AGPL-3.0-or-later
//
// A plot belongs to a sheet like a note: it is no part and has no place on boards. It analyses the circuit of
// its own sheet, with the contents of the subcircuits on it, at rest and without running it:
//
// - ac: gain and phase from a source to some nets, against frequency, for small signals;
// - dc: voltages of some nets while a source is swept;
// - point: voltages of nets and the current and power of parts, at rest;
// - curves: the characteristic curves of a diode or a transistor of the sheet, taken out of the circuit.
//
// Its last result is saved with it, so that a printed sheet shows it without computing.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "symbol.h"

namespace theseus {

class Library;
class Json;
struct Netlist;
struct Schematic;
struct Inside;

// A line of a graph.
struct Trace {
    std::string name;
    std::vector<double> x, y; // y NaN: no value there
    bool right = false;       // on the axis at the right, such as the phase
};

struct PlotResult {
    std::string x_unit, y_unit, right_unit; // such as "Hz", "dB" and "°"
    bool log_x = false;
    std::vector<Trace> traces;
    std::vector<std::pair<std::string, std::string>> rows; // a table instead of a graph: name and value
    std::vector<std::string> marks;                       // measured on the curves
    std::string error;                                    // why there is nothing else
    std::string made_from;                                // circuit_key() of the circuit it was computed for
};

struct Plot {
    std::string kind = "ac"; // see plot_kinds()
    Point at;                // top left corner
    int width = 5080, height = 3302;
    std::map<std::string, std::string> settings; // only those that differ from the defaults
    PlotResult result;

    std::string setting(const std::string &name) const; // or its default
    Box area() const { return {at.x, at.y, at.x + width, at.y + height}; }
};

const std::vector<std::string> &plot_kinds();
struct PlotSetting {
    std::string name, value, help; // the value is the default
};
// The settings of a kind, in the order to show them.
const std::vector<PlotSetting> &plot_settings(const std::string &kind);

// What a plot result depends on: changes when the circuit does, but not when parts are only moved.
std::string circuit_key(const Netlist &);
// The circuit that the plots of a sheet analyse: its netlist with the contents of its subcircuits.
Netlist plot_netlist(const Schematic &, const std::map<std::string, Inside> &insides, const SymbolStore &);
// Never throws: problems end up in the error of the result.
PlotResult compute_plot(const Plot &, const Netlist &, const std::filesystem::path &folder, const Library &);

// In project files.
Json plot_json(const Plot &);
Plot plot_from_json(const Json &); // throws if it is broken

// "1.59 kHz", with three digits.
std::string si_text(double value, const std::string &unit);

} // namespace theseus
