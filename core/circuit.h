// Module library and circuit files. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "json.h"
#include "simulator.h"

namespace theseus {

struct PinInfo {
    std::string name;
    std::string number; // on the physical package
    std::string type;   // in, out, tristate, bidir, open_collector, passive, power, ground, nc...
    double min_volts = 4.5, max_volts = 5.5; // of a power pin
    bool isolated = false;                   // has nothing to do with the chip's own ground
    theseus::Json logic = {};               // electrical differences from the rest of the module
    std::string rests = {};                    // "high" or "low": the chip itself pulls an open input there
    bool analog = false;                     // a digital pin that the chip's analog devices also drive
    double stands = 0;                       // volts that an open collector survives, if more than the supply
    double amperes = 0.005;                  // that a power pin draws, for supplies that are not ideal
};

struct ParamInfo {
    std::string name, value, help, unit;
    std::vector<std::string> choices; // empty: any value
    std::string series;               // preferred values to offer, such as E24
    bool file = false;                // names a file, relative to the circuit
    std::string min, max;             // smallest and largest number; empty: no limit
    std::vector<std::string> labels;  // texts for the choices in menus, if they need more words
    bool menu = false;                // offered in the right-click menu of the part
    bool looks = false;               // only changes how the part looks, so it can change while the circuit runs
};
// Why a parameter cannot have this value, or nothing.
std::string value_problem(const ParamInfo &, const std::string &value);

// One package that a module comes in: its footprint in KiCad's libraries, and the pads of the pins whose numbers
// differ from those of module.json. An empty number: the pin has no pad in this package.
struct FootprintOption {
    std::string footprint;
    std::map<std::string, std::string> numbers; // pin name -> pad number
};

struct ModuleInfo {
    std::string name, title;
    std::string drawer; // where the parts cabinet keeps it
    std::string prefix; // of reference designators
    std::string footprint; // in KiCad's libraries, which tells the package: the first of `footprints`
    std::vector<FootprintOption> footprints; // the packages it comes in; the first is the usual one
    std::filesystem::path dir;
    // Its drawing: symbol.kicad_sym in `dir`, or one in the folder "symbols" of the module tree that several
    // modules share, named by "symbol" in module.json.
    std::filesystem::path symbol;
    // When `symbol` is a primitive, such as one NAND gate: the pins of each unit by role (inputs from top to
    // bottom, then outputs), and the supply pins for a unit made from `power_symbol`.
    std::vector<std::vector<std::string>> symbol_units;
    std::vector<std::string> symbol_power;
    std::filesystem::path power_symbol;
    bool symbol_names = false; // the units show the names of module.json, not those of the primitive
    std::vector<PinInfo> pins;
    std::vector<std::string> internal; // digital nets between native code and analog devices of the module
    std::vector<Simulator::PinRange> buses;
    std::vector<ParamInfo> params;
    std::string writes_back; // parameter naming the file that receives the memory after a run
    theseus::Json behavior;
    theseus::Json logic = "cmos"; // family, see logic_families.json
    // One size of a part that comes in several, such as a pin header: the name of them all, this size, all the
    // sizes, and the one the parts drawers show. Empty for other parts.
    std::string family, size, default_size;
    std::vector<std::string> sizes;
    std::string sized(const std::string &other) const { return family + "-" + other; } // the module of another size

    int find_pin(const std::string &name_or_number) const;
    int find_pin_number(const std::string &number) const;
    // The package with this footprint, or the first one. Null when the module names no footprint.
    const FootprintOption *footprint_option(const std::string &footprint) const;
    std::string pad_of(const FootprintOption *, int pin) const; // empty: the pin has no pad
    int pin_at_pad(const FootprintOption *, const std::string &pad) const; // a supply pin there, else the first, or -1
    const ParamInfo *find_param(const std::string &name) const;
};

// Finds module.json files under the given folders. Native code is loaded on first use.
class Library {
  public:
    void scan(const std::filesystem::path &root);
    const ModuleInfo &info(const std::string &name) const;
    std::unique_ptr<Module> create(const ModuleInfo &, const Params &) const;
    const std::map<std::string, ModuleInfo> &modules() const { return modules_; }
    const theseus::Json &families() const { return families_; }

  private:
    void add(ModuleInfo);
    std::map<std::string, ModuleInfo> modules_;
    theseus::Json families_ = theseus::Json::object();
};

// Per-component parameter overrides, e.g. {"U6", {{"image", "rom.hex"}}}.
using Overrides = std::map<std::string, std::map<std::string, std::string>>;

// Adds the circuit to an empty simulator. Returns wiring problems found before power-up.
std::vector<Warning> load_circuit(const std::filesystem::path &file, const Library &, const Overrides &,
                                  Simulator &);
// The same for a circuit that is already in memory. Files it names are relative to `folder`.
std::vector<Warning> load_circuit(const theseus::Json &circuit, const std::filesystem::path &folder, const Library &,
                                  const Overrides &, Simulator &);
theseus::Json read_json(const std::filesystem::path &); // comments allowed

// "A[0..2]" becomes A0, A1, A2. Anything else is returned unchanged.
std::vector<std::string> expand_range(const std::string &);

// Whether a module is a symbol for a supply net rather than a part.
inline bool is_supply_symbol(const std::string &module) { return module == "vcc" || module == "gnd"; }
// Whether a module is a connector: pins or a pad for wires, or a jumper.
inline bool is_connector(const ModuleInfo &m) { return m.behavior.is_object() && m.behavior.value("connector", false); }
// A jumper: a connector whose shunts join pairs of its pins, written as "1-2,5-6" in its parameter "shunts".
inline bool is_jumper(const ModuleInfo &m) { return is_connector(m) && m.find_param("shunts"); }
// The pins, as indexes into ModuleInfo::pins, that the shunts join. Throws for pins the jumper does not have.
std::vector<std::pair<int, int>> jumper_pairs(const ModuleInfo &, const std::string &shunts);
// Where a click near a pin (an index, or -1) moves the shunts. In two rows the shunt of that pair comes or goes.
// In one row there is one shunt: the end pins put it on or off their pair, and the others move it along.
std::string next_shunts(const ModuleInfo &, const std::string &shunts, int pin);

std::unique_ptr<Module> make_gates(const ModuleInfo &);
std::unique_ptr<Module> make_primitive(const std::string &name, const Params &);

} // namespace theseus
