// SPDX-License-Identifier: AGPL-3.0-or-later
#include "circuit.h"

#include "platform.h"

#include <algorithm>
#include <cmath>

#include <fstream>
#include <functional>
#include <list>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

#include "analog_parts.h"
#include "supplies.h"

namespace theseus {

using json = theseus::Json;
namespace fs = std::filesystem;

namespace {

[[noreturn]] void fail(const std::string &what) { throw std::runtime_error(what); }

std::string scalar(const json &j) { return j.is_string() ? j.get<std::string>() : j.dump(); }

ModuleInfo parse_module(const json &j, const fs::path &file, const fs::path &root) {
    try {
        if (j.at("api").get<int>() != kApiVersion)
            fail("unsupported module API version");
        ModuleInfo m;
        m.name = j.at("name");
        m.title = j.value("title", m.name);
        m.drawer = j.value("drawer", "Other");
        m.prefix = j.value("prefix", "U");
        m.dir = file.parent_path();
        m.symbol = m.dir / "symbol.kicad_sym";
        if (j.contains("symbol") && j.at("symbol").is_object()) { // a primitive, given the pins of this module
            const std::string s = j.at("symbol").at("use");
            if (s.empty() || s.find_first_of("/\\") != std::string::npos || s.starts_with("."))
                fail("\"use\" names a file in the folder symbols/primitives, without a folder");
            m.symbol = root / "symbols" / "primitives" / (s + ".kicad_sym");
            const std::string power = j.at("symbol").value("power_use", "power"); // the drawing of the supply unit
            if (power.empty() || power.find_first_of("/\\") != std::string::npos || power.starts_with("."))
                fail("\"power_use\" names a file in the folder symbols/primitives, without a folder");
            m.power_symbol = root / "symbols" / "primitives" / (power + ".kicad_sym");
            m.symbol_names = j.at("symbol").value("names", false);
        } else if (j.contains("symbol")) { // shared with other modules
            const std::string s = j.at("symbol");
            if (s.empty() || s.find_first_of("/\\") != std::string::npos || s.starts_with("."))
                fail("\"symbol\" names a file in the folder symbols, without a folder");
            m.symbol = root / "symbols" / (s + ".kicad_sym");
        }
        m.behavior = j.at("behavior");
        for (const json &p : j.at("pins")) {
            auto names = expand_range(p.at("name"));
            // Without a number, each pin is numbered by its name, as the pins of a connector are.
            json num = p.value("number", json());
            if (num.is_null()) {
                num = json::array();
                for (const std::string &n : names)
                    num.push_back(n);
                if (names.size() == 1)
                    num = names[0];
            }
            if (num.is_array() ? num.size() != names.size() : names.size() != 1)
                fail("pin '" + p.at("name").get<std::string>() + "' needs one number per pin");
            if (names.size() > 1 && p.at("type") != "sense") // instruments must not decide how nets are stored
                m.buses.push_back({static_cast<int>(m.pins.size()), static_cast<int>(names.size())});
            for (std::size_t i = 0; i < names.size(); i++)
                m.pins.push_back({names[i], scalar(num.is_array() ? num[i] : num), p.at("type")});
            PinInfo &last = m.pins.back();
            if (p.contains("volts")) {
                last.min_volts = p["volts"].at(0);
                last.max_volts = p["volts"].at(1);
            }
            for (std::size_t i = 0; i < names.size(); i++)
            {
                PinInfo &pin = m.pins[m.pins.size() - 1 - i];
                pin.isolated = p.value("isolated", false);
                pin.logic = p.value("logic", json());
                pin.stands = p.value("stands", 0.0);
                pin.rests = p.value("rests", "");
                pin.analog = p.value("analog", false);
                pin.amperes = p.value("amperes", pin.amperes);
            }
        }
        std::set<std::string> seen;
        for (const PinInfo &p : m.pins)
            if (!seen.insert(p.name).second)
                fail("duplicate pin '" + p.name + "'");
        const json params = j.value("params", json::object());
        for (const auto &[k, v] : params.items()) {
            ParamInfo &p = m.params.emplace_back();
            p.name = k;
            p.value = scalar(v.at("default"));
            p.help = v.value("help", "");
            p.unit = v.value("unit", "");
            p.series = v.value("series", "");
            p.file = v.value("file", false);
            p.menu = v.value("menu", false);
            p.labels = v.value("labels", std::vector<std::string>());
            p.looks = v.value("looks", false);
            p.min = v.contains("min") ? scalar(v["min"]) : "";
            p.max = v.contains("max") ? scalar(v["max"]) : "";
            for (const json &c : v.value("values", json::array()))
                p.choices.push_back(scalar(c));
        }
        // A memory whose contents can be a part of a larger image, such as one of two EPROMs for one program.
        for (const auto &[k, v] : params.items())
            if (v.value("pieces", false)) {
                ParamInfo &o = m.params.emplace_back();
                o.name = "offset";
                o.help = "Address in the file of the first byte of this chip, such as 0x4000; empty: the file is for this chip "
                         "alone";
                ParamInfo &l = m.params.emplace_back();
                l.name = "lanes";
                l.value = "all";
                l.choices = {"all", "even", "odd"};
                l.help = "On a bus of 16 bits one chip takes the bytes at even addresses, and the other those at odd ones";
                break;
            }
        m.writes_back = j.value("writes_back", "");
        m.logic = j.value("logic", m.logic);
        for (const std::string name : m.behavior.value("internal", json::array())) {
            if (!seen.insert(name).second)
                fail("duplicate pin '" + name + "'");
            m.internal.push_back(name);
        }
        if (j.contains("symbol") && j.at("symbol").is_object()) {
            const json &s = j.at("symbol");
            auto number = [&](std::string name) {
                if (name.starts_with("!"))
                    name.erase(0, 1);
                const int i = m.find_pin(name);
                if (i < 0)
                    fail("the symbol names a pin " + name + " that the module does not have");
                return m.pins[static_cast<std::size_t>(i)].number;
            };
            if (s.contains("units")) {
                for (const json &u : s.at("units")) {
                    m.symbol_units.emplace_back();
                    for (const json &p : u)
                        m.symbol_units.back().push_back(number(p.get<std::string>()));
                }
            } else if (m.behavior.contains("gates")) { // one unit for each gate: its inputs, then its output
                for (const json &g : m.behavior.at("gates")) {
                    m.symbol_units.emplace_back();
                    for (const json &p : g.at("in"))
                        m.symbol_units.back().push_back(number(p.get<std::string>()));
                    m.symbol_units.back().push_back(number(g.at("out").get<std::string>()));
                }
            } else {
                fail("the symbol needs \"units\": the pins of each unit by role");
            }
            if (s.contains("power")) {
                for (const json &p : s.at("power"))
                    m.symbol_power.push_back(number(p.get<std::string>()));
            } else { // the first supply pin, then the first ground pin
                for (const char *type : {"power", "ground"})
                    for (const PinInfo &p : m.pins)
                        if (p.type == type) {
                            m.symbol_power.push_back(p.number);
                            break;
                        }
            }
        }
        if (j.value("kicad", json::object()).contains("packages"))
            fail("\"packages\" belongs at the top of module.json, not inside \"kicad\"");
        if (m.footprint.empty()) // the first package; "packages" adds others
            m.footprint = j.value("kicad", json::object()).value("footprint", "");
        if (!m.footprint.empty())
            m.footprints.push_back({m.footprint, {}});
        for (const json &o : j.value("packages", json::array())) {
            FootprintOption &f = m.footprints.emplace_back();
            f.footprint = o.at("footprint");
            const json numbers = o.value("numbers", json::object());
            for (const auto &[name, pad] : numbers.items()) {
                if (m.find_pin(name) < 0)
                    fail("package " + f.footprint + " numbers a pin " + name + " that the module does not have");
                f.numbers[name] = pad.is_null() ? "" : pad.is_number() ? std::to_string(pad.get<int>()) : pad.get<std::string>();
            }
        }
        if (!m.footprints.empty())
            m.footprint = m.footprints.front().footprint;
        // A part that goes on a board can stay out of the simulation, when the simulation does not need it.
        if (m.drawer != "Instruments" && !is_supply_symbol(m.name) && !m.find_param("simulate")) {
            ParamInfo &s = m.params.emplace_back();
            s.name = "simulate";
            s.value = "true";
            s.help = "Off: the part is on the boards, but the simulation leaves it out, so it costs no time";
            ParamInfo &o = m.params.emplace_back();
            o.name = "joins";
            o.help = "When the simulation leaves the part out: pairs of its pins that are then one net, such as "
                     "VCCI-VCCO, CE-CEO, for a part that something passes through";
        }
        // And a part that only the simulation needs, such as a drive on a cable, can stay off the boards.
        if (!is_supply_symbol(m.name) && !m.find_param("board")) {
            ParamInfo &b = m.params.emplace_back();
            b.name = "board";
            b.value = "true";
            b.help = "Off: the part is only in the simulation, and protoboards and printed circuit boards leave it out";
        }
        return m;
    } catch (const std::exception &e) {
        fail(file.string() + ": " + e.what());
    }
}

// "1x02..1x20" gives 1x02, 1x03 ... 1x20: sizes of rows x columns.
std::vector<std::string> expand_sizes(const json &list) {
    std::vector<std::string> out;
    for (const std::string s : list) {
        const auto dots = s.find("..");
        if (dots == std::string::npos) {
            out.push_back(s);
            continue;
        }
        const std::string a = s.substr(0, dots), b = s.substr(dots + 2);
        const auto x = a.find('x');
        if (x == std::string::npos || b.substr(0, x + 1) != a.substr(0, x + 1))
            fail("sizes: '" + s + "' should be like 1x02..1x20");
        const int from = std::stoi(a.substr(x + 1)), to = std::stoi(b.substr(x + 1));
        for (int i = from; i <= to; i++)
            out.push_back(a.substr(0, x + 1) + (i < 10 ? "0" : "") + std::to_string(i));
    }
    return out;
}

// One module for each of its sizes, when module.json lists "sizes": a connector of 1x02 to 1x20 pins, say. In the
// file, {size}, {rows}, {columns} and {pins} stand for the size, its two numbers and their product.
std::vector<ModuleInfo> parse_modules(const fs::path &file, const fs::path &root) {
    json j = read_json(file);
    if (!j.contains("sizes"))
        return {parse_module(j, file, root)};
    std::vector<std::string> sizes;
    try {
        sizes = expand_sizes(j.at("sizes"));
    } catch (const std::exception &e) {
        fail(file.string() + ": " + e.what());
    }
    const std::string family = j.at("name"), first = j.value("default_size", sizes.front());
    if (std::find(sizes.begin(), sizes.end(), first) == sizes.end())
        fail(file.string() + ": default_size " + first + " is not one of the sizes");
    j.erase("sizes");
    j.erase("default_size");
    const std::string text = j.dump();
    std::vector<ModuleInfo> out;
    for (const std::string &size : sizes) {
        const auto x = size.find('x');
        if (x == std::string::npos)
            fail(file.string() + ": size " + size + " should be like 1x02");
        const int rows = std::stoi(size.substr(0, x)), columns = std::stoi(size.substr(x + 1));
        std::string t = text;
        for (const auto &[key, value] : std::initializer_list<std::pair<std::string, std::string>>{
                 {"{size}", size}, {"{rows}", std::to_string(rows)}, {"{columns}", std::to_string(columns)},
                 {"{pins}", std::to_string(rows * columns)}})
            for (auto at = t.find(key); at != std::string::npos; at = t.find(key, at + value.size()))
                t.replace(at, key.size(), value);
        json one = json::parse(t);
        one["name"] = family + "-" + size;
        ModuleInfo m = parse_module(one, file, root);
        m.family = family;
        m.size = size;
        m.sizes = sizes;
        m.default_size = first;
        out.push_back(std::move(m));
    }
    return out;
}

// What "unbuffered" inverters are made of, as entries for "analog".
json inverter_devices(const json &u, const std::set<std::size_t> &which) {
    json list = json::array();
    for (const std::size_t k : which) {
        const json &v = u["inverters"][k];
        json fet{{"vto", u["vto"]}, {"lambda", u["lambda"]}, {"cgs", u["cgs"]}, {"cgd", u["cgd"]}, {"is", 0}};
        fet.update({{"type", "nmos"}, {"pins", {v["out"], v["in"], v["minus"]}}, {"kp", u["kp_n"]}});
        list.push_back(fet);
        fet.update({{"type", "pmos"}, {"pins", {v["out"], v["in"], v["plus"]}}, {"kp", u["kp_p"]}});
        list.push_back(fet);
        list.push_back({{"type", "capacitor"}, {"pins", {v["out"], v["minus"]}}, {"farads", u["load"]}});
        list.push_back({{"type", "clamps"}, {"pins", {v["in"], v["minus"], v["plus"]}}});
    }
    return list;
}

} // namespace

json read_json(const fs::path &p) {
    std::ifstream f(p);
    if (!f)
        fail("cannot open '" + p.string() + "'");
    try {
        return json::parse(f, true); // comments allowed
    } catch (const json::exception &e) {
        fail(p.string() + ": " + e.what());
    }
}

std::vector<std::string> expand_range(const std::string &s) {
    auto open = s.find('['), dots = s.find("..");
    if (open == std::string::npos || dots == std::string::npos || dots < open || s.back() != ']')
        return {s};
    auto digits = [](const std::string &n) { // anything else is simply a name
        return !n.empty() && n.size() < 4 && n.find_first_not_of("0123456789") == std::string::npos;
    };
    const std::string first = s.substr(open + 1, dots - open - 1), last = s.substr(dots + 2, s.size() - dots - 3);
    if (!digits(first) || !digits(last))
        return {s};
    const int a = std::stoi(first), b = std::stoi(last);
    std::vector<std::string> out;
    for (int i = a;; i += a < b ? 1 : -1) {
        out.push_back(s.substr(0, open) + std::to_string(i));
        if (i == b)
            return out;
    }
}

std::vector<std::pair<int, int>> jumper_pairs(const ModuleInfo &m, const std::string &shunts) {
    std::vector<std::pair<int, int>> out;
    std::stringstream list(shunts);
    for (std::string pair; std::getline(list, pair, ',');) {
        pair.erase(0, pair.find_first_not_of(' '));
        pair.erase(pair.find_last_not_of(' ') + 1);
        if (pair.empty())
            continue;
        const auto dash = pair.find('-');
        const int a = dash == std::string::npos ? -1 : m.find_pin(pair.substr(0, dash)),
                  b = dash == std::string::npos ? -1 : m.find_pin(pair.substr(dash + 1));
        if (a < 0 || b < 0 || a == b)
            fail("shunt '" + pair + "': it joins two pins of the jumper, such as 1-2");
        out.push_back({a, b});
    }
    return out;
}

std::string next_shunts(const ModuleInfo &m, const std::string &shunts, int pin) {
    const int n = static_cast<int>(m.pins.size());
    auto pair = [&](int a, int b) { return m.pins[static_cast<std::size_t>(a)].number + "-" + m.pins[static_cast<std::size_t>(b)].number; };
    std::vector<std::pair<int, int>> now;
    try {
        now = jumper_pairs(m, shunts);
    } catch (const std::exception &) {
    }
    if (m.size.starts_with("2x")) { // pins 1 and 2 are a pair, then 3 and 4...
        const int a = pin < 0 ? 0 : pin / 2 * 2;
        const auto it = std::find_if(now.begin(), now.end(), [&](const auto &p) { return std::min(p.first, p.second) == a; });
        if (it != now.end())
            now.erase(it);
        else if (a + 1 < n)
            now.push_back({a, a + 1});
        std::sort(now.begin(), now.end());
        std::string out;
        for (const auto &[x, y] : now)
            out += (out.empty() ? "" : ",") + pair(x, y);
        return out;
    }
    const int at = now.empty() ? -1 : std::min(now[0].first, now[0].second); // the first pin of the shunt
    if (pin <= 0 || pin >= n - 1) { // an end, or anywhere: on or off the pair there
        const int a = pin >= n - 1 ? n - 2 : 0;
        return at == a ? "" : pair(a, a + 1);
    }
    if (at == pin - 1)
        return pair(pin, pin + 1);
    if (at == pin)
        return "";
    return pair(pin - 1, pin);
}

int ModuleInfo::find_pin(const std::string &key) const {
    for (std::size_t i = 0; i < pins.size(); i++)
        if (pins[i].name == key)
            return static_cast<int>(i);
    return find_pin_number(key);
}

int ModuleInfo::find_pin_number(const std::string &number) const {
    for (std::size_t i = 0; i < pins.size(); i++)
        if (pins[i].number == number)
            return static_cast<int>(i);
    return -1;
}

const FootprintOption *ModuleInfo::footprint_option(const std::string &name) const {
    for (const FootprintOption &f : footprints)
        if (f.footprint == name)
            return &f;
    return footprints.empty() ? nullptr : &footprints.front();
}

std::string ModuleInfo::pad_of(const FootprintOption *f, int pin) const {
    const PinInfo &p = pins.at(static_cast<std::size_t>(pin));
    if (f)
        if (const auto it = f->numbers.find(p.name); it != f->numbers.end())
            return it->second;
    return p.number;
}

int ModuleInfo::pin_at_pad(const FootprintOption *f, const std::string &pad) const {
    if (!f || f->numbers.empty())
        return find_pin_number(pad);
    // Pins that share a pad are tied there; a supply among them gives the pad its net.
    int first = -1;
    for (std::size_t i = 0; i < pins.size(); i++)
        if (pad_of(f, static_cast<int>(i)) == pad) {
            if (pins[i].type == "power" || pins[i].type == "ground")
                return static_cast<int>(i);
            if (first < 0)
                first = static_cast<int>(i);
        }
    return first;
}

const ParamInfo *ModuleInfo::find_param(const std::string &key) const {
    for (const ParamInfo &p : params)
        if (p.name == key)
            return &p;
    return nullptr;
}

// ---------------------------------------------------------------- library

void Library::add(ModuleInfo m) {
    auto [it, fresh] = modules_.try_emplace(m.name, m);
    if (!fresh)
        fail("module '" + m.name + "' exists in both '" + it->second.dir.string() + "' and '" + m.dir.string() + "'");
}

void Library::scan(const fs::path &root) {
    if (!fs::is_directory(root))
        fail("module folder '" + root.string() + "' does not exist");
    for (const auto &e : fs::recursive_directory_iterator(root))
        if (e.path().filename() == "module.json")
            for (ModuleInfo &m : parse_modules(e.path(), root))
                add(std::move(m));
    if (fs::exists(root / "logic_families.json"))
        families_ = read_json(root / "logic_families.json");
}

const ModuleInfo &Library::info(const std::string &name) const {
    auto it = modules_.find(name);
    if (it == modules_.end())
        fail("unknown module '" + name + "'");
    return it->second;
}

std::unique_ptr<Module> Library::create(const ModuleInfo &m, const Params &params) const {
    if (m.behavior.contains("gates"))
        return make_gates(m);
    if (m.behavior.contains("primitive"))
        return make_primitive(m.behavior["primitive"], params);
    if (!m.behavior.contains("native"))
        fail("module '" + m.name + "' has no known behavior");

    const fs::path lib = fs::absolute(m.dir / m.behavior["native"].get<std::string>());
    std::string error;
    void *entry = load_symbol(lib, "theseus_module", error); // the library stays loaded until exit
    if (!entry)
        fail("module '" + m.name + "': " + error);
    const ModuleDescriptor *d = reinterpret_cast<const ModuleDescriptor *(*)()>(entry)();
    if (d->api_version != kApiVersion)
        fail("module '" + m.name + "' was built for another API version");
    const int pins = static_cast<int>(m.pins.size());
    bool same = d->pin_count == pins + static_cast<int>(m.internal.size());
    for (int i = 0; same && i < d->pin_count; i++)
        same = (i < pins ? m.pins[i].name : m.internal[i - pins]) == d->pins[i];
    if (!same)
        fail("module '" + m.name + "': pins in module.json do not match the native code");
    return std::unique_ptr<Module>(d->create(params));
}

// ---------------------------------------------------------------- circuit

// The default tells what kind of value it is.
std::string value_problem(const ParamInfo &p, const std::string &value) {
    double number = 0, v = 0, low = -INFINITY, high = INFINITY;
    if (value == p.value)
        return {};
    const bool has_limits = !p.min.empty() || !p.max.empty();
    if (!has_limits && !parse_number(p.value, number)) {
        const bool flag = p.value == "true" || p.value == "false";
        if (flag ? value != "true" && value != "false" && value != "1" && value != "0"
                 : !p.choices.empty() && std::find(p.choices.begin(), p.choices.end(), value) == p.choices.end())
            return "'" + value + "' is not one of the possible values";
        return {};
    }
    if (!parse_number(value, v))
        return "'" + value + "' is not a number. Examples: 100, 4k7, 2.2u";
    std::string smallest = p.min, largest = p.max;
    if (!has_limits)
        for (const std::string &c : p.choices) // nothing beyond the ends of the list
            if (double x; parse_number(c, x)) {
                if (smallest.empty() || x < low)
                    smallest = c, low = x;
                if (largest.empty() || x > high)
                    largest = c, high = x;
            }
    parse_number(smallest, low);
    parse_number(largest, high);
    if (v < low * (low > 0 ? 1 - 1e-9 : 1 + 1e-9) || v > high * (1 + 1e-9))
        return "'" + value + "' is out of range: " + smallest + " to " + largest +
               (p.unit.empty() ? "" : " " + p.unit) + " is possible";
    return {};
}

std::vector<Warning> load_circuit(const fs::path &file, const Library &lib, const Overrides &overrides,
                                  Simulator &sim) {
    const json j = read_json(file);
    try {
        return load_circuit(j, file.parent_path(), lib, overrides, sim);
    } catch (const std::exception &e) {
        fail(file.string() + ": " + e.what());
    }
}

namespace {

struct Part {
    const ModuleInfo *info;
    Params params;
    std::vector<int> nets; // by pin, -1 when open
    int id = -1;
    bool analog = false; // made of analog devices, entirely or beside its native code
    bool digital() const { return !analog || info->behavior.contains("native"); }
};

// A crystal in an oscillator, as a source of levels for the input of the inverter.
struct CrystalDrive {
    int net = -1;
    const Part *chip = nullptr;
    bool biased = false;
    std::set<std::string> around; // load capacitors and bias resistors
};

// Looks for an inverter from one side of the crystal to the other, or for two in a row, with nothing at
// its nets but resistors, capacitors to a supply, and logic. Such an oscillator does what its crystal says.
// An exclusive OR with one input high, or an exclusive NOR with one input low, is an inverter too: high()
// tells whether a rail is high, and is empty for nets that are no rail.
std::optional<CrystalDrive> find_oscillator(const std::map<std::string, Part> &parts, const Part &crystal,
                                            const std::function<bool(int)> &is_rail,
                                            const std::function<std::optional<bool>(int)> &high) {
    struct Inverter {
        const Part *chip;
        int in, out;
        bool biased; // has its resistor inside
    };
    std::vector<Inverter> inverters;
    std::map<int, std::set<int>> joined; // by resistors
    for (const auto &[ref, p] : parts) {
        auto net = [&p = p](const json &pin) { return p.nets.at(p.info->find_pin(pin)); };
        const json &b = p.info->behavior, &l = p.info->logic;
        if (p.info->name == "resistor" && p.nets[0] >= 0 && p.nets[1] >= 0 && !is_rail(p.nets[0]) && !is_rail(p.nets[1])) {
            joined[p.nets[0]].insert(p.nets[1]);
            joined[p.nets[1]].insert(p.nets[0]);
        }
        for (const json &g : b.value("oscillators", json::array()))
            inverters.push_back({&p, net(g["in"]), net(g["out"]), g.value("biased", false)});
        if (l.is_object() && (l.contains("hysteresis") || l.contains("hysteresis_of_supply")))
            continue; // a Schmitt trigger is no amplifier
        for (const json &g : b.value("gates", json::array())) {
            const std::string op = g["op"];
            if (g.value("open_collector", false))
                continue;
            if ((op == "xor" || op == "xnor") && g["in"].size() == 2) {
                for (int k = 0; k < 2; k++) {
                    const std::string in = g["in"][k], other = g["in"][1 - k];
                    if (!in.starts_with('!') && !other.starts_with('!') && high(net(other)) == std::optional<bool>(op == "xor"))
                        inverters.push_back({&p, net(g["in"][k]), net(g["out"]), false});
                }
                continue;
            }
            if (op != "not" && op != "nand" && op != "nor")
                continue;
            for (const std::string in : g["in"])
                if (!in.starts_with('!'))
                    inverters.push_back({&p, net(in), net(g["out"]), false});
        }
        if (b.contains("native") && b.contains("unbuffered"))
            for (const json &g : b["unbuffered"]["inverters"])
                inverters.push_back({&p, net(g["in"]), net(g["out"]), false});
    }
    std::erase_if(inverters, [&](const Inverter &i) { return i.in < 0 || i.out < 0 || i.in == i.out || is_rail(i.in) || is_rail(i.out); });
    // Whether anything besides the oscillator hangs on these nets. Collects its resistors and capacitors.
    auto clean = [&](const std::set<int> &nets, int input, CrystalDrive &d) {
        for (const auto &[ref, p] : parts) {
            if (&p == &crystal)
                continue;
            int touching = 0;
            bool rail = false;
            for (std::size_t i = 0; i < p.nets.size(); i++) {
                rail |= is_rail(p.nets[i]);
                if (!nets.contains(p.nets[i]))
                    continue;
                touching++;
                const std::string &type = p.info->pins[i].type;
                if (&p != d.chip && type != "in" && type != "out" && type != "sense" && p.info->name != "resistor" &&
                    (!p.info->behavior.contains("analog") || p.info->behavior["analog"][0]["type"] != "capacitor"))
                    return false;
            }
            if (!touching)
                continue;
            const bool passive = p.nets.size() == 2 && p.info->pins[0].type == "passive";
            if (passive && p.info->name != "resistor" && !rail)
                return false;
            if (p.info->name == "resistor" && touching < 2)
                return false;
            // The resistor in front of the crystal passes a level on; all others do nothing for logic.
            if (passive && (p.info->name != "resistor" || p.nets[0] == input || p.nets[1] == input))
                d.around.insert(ref);
        }
        return true;
    };
    for (const int side : {0, 1}) {
        const int in = crystal.nets[side], far = crystal.nets[1 - side];
        auto reaches = [&](int out) { return out == far || (joined.contains(out) && joined[out].contains(far)); };
        for (const Inverter &first : inverters) {
            if (first.in != in)
                continue;
            CrystalDrive d{in, first.chip, first.biased, {}};
            if (reaches(first.out)) {
                d.biased |= joined.contains(in) && (joined[in].contains(first.out) || joined[in].contains(far));
                if (clean({in, far, first.out}, in, d))
                    return d;
            }
            for (const Inverter &second : inverters) // of TTL, each with a resistor of its own
                if (second.in == first.out && second.out != in && reaches(second.out)) {
                    d.biased = joined.contains(in) && joined[in].contains(first.out);
                    d.around.clear();
                    if (!clean({in, far, first.out, second.out}, in, d))
                        continue;
                    for (const auto &[ref, p] : parts)
                        if (p.info->name == "resistor" && ((p.nets[0] == second.in && p.nets[1] == second.out) ||
                                                           (p.nets[1] == second.in && p.nets[0] == second.out)))
                            d.around.insert(ref);
                    return d;
                }
        }
    }
    return {};
}

} // namespace

std::vector<Warning> load_circuit(const json &j, const fs::path &folder, const Library &lib,
                                  const Overrides &overrides, Simulator &sim) {
    auto set = [](const std::string &ref, Part &p, const std::string &k, const std::string &v) {
        if (!p.info->find_param(k))
            fail(ref + ": module '" + p.info->name + "' has no parameter '" + k + "'");
        if (const std::string why = value_problem(*p.info->find_param(k), v); !why.empty())
            fail(ref + ", " + k + ": " + why);
        p.params.values[k] = v;
    };
    std::map<std::string, Part> parts;
    struct LeftOut {
        const ModuleInfo *info;
        std::vector<std::pair<int, int>> joins; // pins
    };
    std::map<std::string, LeftOut> left_out; // parts that are only on the boards
    for (const auto &[ref, c] : j.at("components").items()) {
        Part p{&lib.info(c.at("module")), {}, {}, -1};
        for (const ParamInfo &d : p.info->params)
            p.params.values[d.name] = d.value;
        const json params = c.value("params", json::object());
        for (const auto &[k, v] : params.items())
            set(ref, p, k, scalar(v));
        for (const ParamInfo &d : p.info->params)
            if (std::string f = p.params.str(d.name); d.file && !f.empty())
                p.params.values[d.name] = (folder / f).string();
        p.nets.assign(p.info->pins.size(), -1);
        parts.emplace(ref, std::move(p));
    }
    for (const auto &[ref, values] : overrides) {
        auto it = parts.find(ref);
        if (it == parts.end())
            fail("no component '" + ref + "' to override");
        for (const auto &[k, v] : values)
            set(ref, it->second, k, v);
    }
    for (auto it = parts.begin(); it != parts.end();) {
        const std::string on = it->second.info->find_param("simulate") ? it->second.params.str("simulate", "true") : "true";
        if (on == "true" || on == "1") {
            ++it;
            continue;
        }
        LeftOut &l = left_out[it->first];
        l.info = it->second.info;
        const auto pin = [&](std::string name) {
            name.erase(0, name.find_first_not_of(' '));
            name.erase(name.find_last_not_of(' ') + 1);
            int i = l.info->find_pin(name);
            for (std::size_t k = 0; i < 0 && k < l.info->pins.size(); k++)
                if (l.info->pins[k].number == name)
                    i = static_cast<int>(k);
            if (i < 0)
                fail(it->first + ", joins: there is no pin '" + name + "'");
            return i;
        };
        std::string all = it->second.params.str("joins", "");
        for (std::size_t at = 0; at < all.size();) {
            const std::size_t end = std::min(all.find(',', at), all.size());
            const std::string pair = all.substr(at, end - at);
            const auto dash = pair.find('-');
            if (pair.find_first_not_of(' ') != std::string::npos) {
                if (dash == std::string::npos)
                    fail(it->first + ", joins: '" + pair + "' is not two pins, such as 1-8");
                l.joins.push_back({pin(pair.substr(0, dash)), pin(pair.substr(dash + 1))});
            }
            at = end + 1;
        }
        it = parts.erase(it);
    }

    // Parts that a parameter gives another behaviour, such as a regulator that is taken as a source.
    std::list<ModuleInfo> others;
    for (auto &[ref, p] : parts) {
        if (!p.info->behavior.contains("instead"))
            continue;
        const json &instead = p.info->behavior["instead"];
        const std::string param = instead.at("param");
        if (const std::string value = p.params.str(param.c_str(), ""); instead.at("behavior").contains(value)) {
            const json behavior = instead["behavior"][value];
            p.info = &others.emplace_back(*p.info);
            others.back().behavior = behavior;
        }
    }

    // The shunts of jumpers make one net of two.
    std::map<std::string, std::string> joined; // net -> the net it is part of
    std::function<std::string(const std::string &)> root = [&](const std::string &n) {
        const auto it = joined.find(n);
        return it == joined.end() || it->second == n ? n : root(it->second);
    };
    {
        std::map<std::pair<std::string, int>, std::string> net_of; // (part, pin) -> net
        std::set<std::string> rails; // a supply keeps the name of its net, which others refer to
        for (const auto &[range, members] : j.at("nets").items()) {
            const auto names = expand_range(range);
            for (const json &member : members) {
                const std::string s = member;
                const auto dot = s.find('.');
                if (const auto l = dot == std::string::npos ? left_out.end() : left_out.find(s.substr(0, dot));
                    l != left_out.end()) {
                    const auto pins = expand_range(s.substr(dot + 1));
                    for (std::size_t i = 0; i < pins.size() && i < names.size(); i++)
                        net_of[{l->first, l->second.info->find_pin(pins[i])}] = names[i];
                    continue;
                }
                const auto it = dot == std::string::npos ? parts.end() : parts.find(s.substr(0, dot));
                if (it == parts.end())
                    continue;
                if (is_supply_symbol(it->second.info->name))
                    rails.insert(names.begin(), names.end());
                const auto pins = expand_range(s.substr(dot + 1));
                for (std::size_t i = 0; i < pins.size() && i < names.size(); i++)
                    net_of[{it->first, it->second.info->find_pin(pins[i])}] = names[i];
            }
        }
        const auto join = [&](const std::string &ref, const std::vector<std::pair<int, int>> &pairs) {
            for (const auto &[a, b] : pairs) {
                const auto x = net_of.find({ref, a}), y = net_of.find({ref, b});
                if (x == net_of.end() || y == net_of.end())
                    continue; // a pin that meets nothing
                std::string u = root(x->second), v = root(y->second);
                if (u == v)
                    continue;
                if (rails.contains(v) || (!rails.contains(u) && v < u))
                    std::swap(u, v);
                joined[v] = u;
            }
        };
        for (const auto &[ref, p] : parts) {
            if (!is_jumper(*p.info))
                continue;
            try {
                join(ref, jumper_pairs(*p.info, p.params.str("shunts")));
            } catch (const std::exception &e) {
                fail(ref + ": " + e.what());
            }
        }
        for (const auto &[ref, l] : left_out)
            join(ref, l.joins);
    }

    std::map<std::string, int> nets;
    std::set<std::string> beside_left_out; // nets that parts left out of the simulation also meet
    for (const auto &[range, members] : j.at("nets").items()) {
        auto names = expand_range(range);
        for (const json &member : members) {
            std::string s = member;
            auto dot = s.find('.');
            if (dot != std::string::npos && left_out.contains(s.substr(0, dot))) {
                for (const std::string &n : names)
                    beside_left_out.insert(root(n));
                continue;
            }
            auto it = parts.find(s.substr(0, dot));
            if (dot == std::string::npos || it == parts.end())
                fail("net '" + range + "': unknown component in '" + s + "'");
            auto pins = expand_range(s.substr(dot + 1));
            if (pins.size() != names.size())
                fail("net '" + range + "': '" + s + "' has a different width");
            for (std::size_t i = 0; i < pins.size(); i++) {
                int pin = it->second.info->find_pin(pins[i]);
                if (pin < 0)
                    fail("net '" + range + "': " + it->first + " has no pin '" + pins[i] + "'");
                const std::string name = root(names[i]);
                auto [n, fresh] = nets.try_emplace(name, 0);
                if (fresh)
                    n->second = sim.add_net(name);
                int &slot = it->second.nets[pin];
                if (slot >= 0)
                    fail(it->first + "." + pins[i] + " is on both '" + sim.net_name(slot) + "' and '" + names[i] +
                         "'");
                slot = n->second;
            }
        }
    }

    std::vector<Warning> problems;
    auto text = [](double v) {
        std::ostringstream s;
        s << v << " V";
        return s.str();
    };
    auto problem = [&](const std::string &where, const char *code, const std::string &what) {
        problems.push_back({where, code, what, 0, 0, 0, 1});
    };

    // Voltage sources, and the nets they supply.
    auto network = std::make_unique<SupplyNetwork>(sim);
    SupplyNetwork &supply = *network;
    std::vector<int> grounds;
    for (const auto &[ref, p] : parts)
        if (p.info->name == "gnd") {
            if (p.nets[0] < 0)
                fail(ref + " is not connected");
            grounds.push_back(p.nets[0]);
            supply.set_ground(supply.rail(p.nets[0]));
        }
    auto add_source = [&](const std::string &ref, int plus, int minus, double volts, bool on) {
        if (plus == minus)
            fail(ref + ": the supply is shorted, both ends are on net '" + sim.net_name(plus) + "'");
        if (std::abs(volts) > SupplyNetwork::kMostVolts)
            fail(ref + ": " + text(volts) + " is too much for this simulator");
        supply.sources.push_back({supply.rail(plus), supply.rail(minus), volts, on});
    };
    for (const auto &[ref, p] : parts) {
        if (p.info->name != "vcc")
            continue;
        if (p.nets[0] < 0)
            fail(ref + " is not connected");
        double volts = volts_of_name(p.params.str("net", "VCC"));
        if (const std::string v = p.params.str("volts", "auto"); v != "auto" && !parse_number(v, volts))
            fail(ref + ": '" + v + "' is not a voltage");
        const std::string name = p.params.str("ground", "GND");
        int minus = -1;
        if (const auto n = nets.find(name); n != nets.end())
            minus = n->second;
        else if (name != "GND")
            fail(ref + ": there is no ground named '" + name + "'");
        else
            minus = grounds.size() == 1 ? grounds[0] : sim.add_net("GND");
        nets.try_emplace(name, minus);
        add_source(ref, p.nets[0], minus, volts, true);
    }

    std::map<std::string, std::vector<SourceBlock::Knob>> knobs_of;
    struct Limit { // an output with a current limit, see SourceBlock
        int output, inner, out, minus;
        double volts, amperes;
        std::string parameter;
        bool on;
    };
    std::map<std::string, std::vector<Limit>> limits_of;
    for (const auto &[ref, p] : parts) {
        if (!p.info->behavior.contains("sources"))
            continue;
        std::vector<SourceBlock::Knob> &knobs = knobs_of[ref];
        int output = -1;
        for (const json &d : p.info->behavior["sources"]) {
            output++;
            int plus = p.nets.at(p.info->find_pin(d.at("plus")));
            const int minus = p.nets.at(p.info->find_pin(d.at("minus")));
            if (plus < 0 || minus < 0)
                continue; // nothing flows
            const int id = static_cast<int>(supply.sources.size());
            double amperes = 0;
            const bool limited = d.contains("limit") && parse_number(p.params.str(d["limit"].get<std::string>().c_str(), "0"), amperes) &&
                                 amperes > 0;
            double volts = 0;
            bool on = true;
            if (d.at("volts").is_string()) {
                const std::string key = d["volts"];
                volts = p.params.num(key.c_str(), 0);
                const ParamInfo &info = *p.info->find_param(key);
                SourceBlock::Knob knob{key, id, false};
                parse_number(info.min, knob.min);
                parse_number(info.max, knob.max);
                if (limited)
                    knob.output = output;
                knobs.push_back(knob);
            } else {
                volts = d["volts"];
            }
            if (d.contains("on")) {
                const std::string key = d["on"];
                on = p.params.flag(key.c_str(), true);
                knobs.push_back({key, id, true, -SupplyNetwork::kMostVolts, SupplyNetwork::kMostVolts, limited ? output : -1});
            }
            if (limited) { // the source feeds the regulator inside, which feeds the output
                const int inner = sim.add_net(ref + "~" + d.at("plus").get<std::string>());
                limits_of[ref].push_back({output, inner, plus, minus, volts, amperes, d["limit"], on});
                plus = inner;
                volts += SourceBlock::kHeadroom;
            }
            add_source(ref, plus, minus, volts, on);
        }
    }

    // Which nets are analog: those of analog parts, and all that resistors, diodes, buttons and the like
    // join to them. Parts of the latter kind also have a digital form, for which levels are enough; it
    // serves pull-ups, buttons to ground and the like, so that digital boards stay fast.
    std::set<int> analog, fed; // and nets that feed chips without being a supply, such as the output of a regulator
    auto is_rail = [&](int net) { return supply.find_rail(net) >= 0; };
    auto is_supply = [&](int net) { return is_rail(net) || (fed.contains(net) && analog.contains(net)); };
    for (const auto &[ref, limits] : limits_of)
        for (const Limit &l : limits)
            analog.insert(l.out), fed.insert(l.out);
    auto has_devices = [](const Part &p) { return p.info->behavior.contains("analog"); };
    auto is_button = [](const Part &p) { return p.info->behavior.value("primitive", "") == std::string("button"); };
    auto is_capacitor = [](const Part &p) {
        return p.info->behavior.contains("analog") && p.info->behavior["analog"][0].at("type") == "capacitor";
    };
    auto is_crystal = [](const Part &p) {
        return p.info->behavior.value("primitive", "") == std::string("crystal");
    };
    const std::map<const Part *, CrystalDrive> crystals = [&] {
        std::map<const Part *, CrystalDrive> found;
        std::set<std::string> inside; // what is part of an oscillator needs no calculation
        std::vector<SupplyNetwork::Potential> rails; // the voltages of the supplies, once asked for
        for (auto &[ref, p] : parts) {
            if (!is_crystal(p))
                continue;
            if (p.nets[0] < 0 || p.nets[1] < 0)
                fail(ref + " has an unconnected pin");
            if (p.params.str("model") != "fast")
                continue;
            const auto drive = find_oscillator(parts, p, is_rail, [&](int net) -> std::optional<bool> {
                const int rail = supply.find_rail(net);
                if (rail < 0)
                    return {};
                if (rails.empty())
                    rails = supply.solve(true);
                return rails[rail].volts > 1.5;
            });
            if (!drive) {
                problem(ref, "no-oscillator", "is in no oscillator that Theseus knows. It is solved as a resonant circuit, "
                                              "which is slow");
                continue;
            }
            if (!drive->biased)
                problem(ref, "no-bias", "has an oscillator without a resistor from the output of the inverter to its "
                                        "input. A real one may not start");
            const double half = 0.5e9 / p.params.num("frequency", 4e6);
            if (const json d = drive->chip->info->behavior.value("tplh", json()); d.is_array() && d[1].get<double>() >= half)
                problem(ref, "too-fast", "is faster than the inverter that should drive it");
            found[&p] = *drive;
            inside.insert(drive->around.begin(), drive->around.end());
        }
        for (const std::string &ref : inside)
            parts.erase(ref);
        return found;
    }();
    auto has_two_forms = [](const Part &p) { return p.info->behavior.value("either", false); };
    // A resistor or button with a pin that meets nothing does nothing, as a pull-up on a board whose other end
    // goes to a pin that the package has no pad for: it is left out.
    for (auto it = parts.begin(); it != parts.end();) {
        const Part &p = it->second;
        if ((p.info->name == "resistor" || is_button(p)) && (p.nets[0] < 0 || p.nets[1] < 0)) {
            problem(it->first, "open", "has an unconnected pin, so it does nothing");
            it = parts.erase(it);
        } else {
            ++it;
        }
    }
    std::map<int, int> sources; // net -> pins able to drive it
    for (auto &[ref, p] : parts) {
        const std::string &name = p.info->name;
        if (is_supply_symbol(name))
            continue;
        if (const auto c = crystals.find(&p); c != crystals.end())
            sources[c->second.net]++;
        for (std::size_t i = 0; i < p.nets.size(); i++) {
            const std::string &type = p.info->pins[i].type;
            if (p.nets[i] < 0)
                continue;
            if (type == "power" && !is_rail(p.nets[i]))
                fed.insert(p.nets[i]);
            if (type == "out" || type == "tristate" || type == "bidir" || type == "open_collector")
                sources[p.nets[i]]++;
        }
        if (!has_devices(p) || (has_two_forms(p) && (!is_crystal(p) || crystals.contains(&p))))
            continue;
        if (is_capacitor(p)) {
            if (p.nets[0] < 0 || p.nets[1] < 0) {
                problem(ref, "open", "has an unconnected pin");
                continue;
            }
            if (is_rail(p.nets[0]) && is_rail(p.nets[1])) { // it keeps a supply steady that is ideal already
                const auto volts = supply.solve(true);
                const auto &plus = volts[supply.find_rail(p.nets[0])], &minus = volts[supply.find_rail(p.nets[1])];
                const double v = plus.island == minus.island ? plus.volts - minus.volts : 0, most = p.params.num("volts", 50);
                if (v < -0.5 && p.info->behavior["analog"][0].value("polar", false))
                    problem(ref, "polarity", "an electrolytic capacitor is connected the wrong way round");
                else if (std::abs(v) > most)
                    problem(ref, "overvoltage", "the capacitor gets more than the " + text(most) + " it stands");
                continue;
            }
        }
        p.analog = true;
        for (std::size_t i = 0; i < p.nets.size(); i++)
            if (const std::string &type = p.info->pins[i].type;
                p.nets[i] >= 0 && !is_rail(p.nets[i]) &&
                (p.info->pins[i].analog || (type != "in" && type != "out" && type != "nc" && type != "bidir" &&
                                            type != "tristate" && type != "open_collector")))
                analog.insert(p.nets[i]);
    }
    // Inverters without buffers are amplifiers: where their input is analog, they are made of transistors.
    std::map<const Part *, std::set<std::size_t>> amplifiers; // inverters by position in "unbuffered"
    auto inverters = [](const Part &p) -> const json & {
        static const json none = json::array();
        const auto u = p.info->behavior.find("unbuffered");
        return u == p.info->behavior.end() ? none : u->at("inverters");
    };
    auto net_of = [](const Part &p, const json &pin) { return p.nets.at(p.info->find_pin(pin)); };
    struct Between { // a resistor or button in its digital form
        std::string ref;
        Part *part;
        int from; // the side that gives the level; 2 when each side gives it to the other
    };
    std::vector<Between> between;
    std::map<int, int> pulls; // net -> resistors that give it a level
    for (bool again = true; again;) {
        again = false;
        auto make_analog = [&](Part &p) {
            p.analog = again = true;
            for (int n : p.nets)
                if (n >= 0 && !is_rail(n))
                    analog.insert(n);
        };
        for (auto &[ref, p] : parts) {
            if (p.analog || !has_devices(p) || !has_two_forms(p) || is_crystal(p))
                continue;
            bool touches = false, only_supplies = true, feeds = false;
            std::set<int> rails;
            for (int n : p.nets) {
                if (n < 0)
                    continue;
                touches |= analog.contains(n) && !is_supply(n);
                only_supplies &= is_supply(n);
                feeds |= fed.contains(n);
                if (is_rail(n))
                    rails.insert(n);
            }
            // Beside a chip's supply that is analog, or is nothing without this part.
            // From one supply to another, the current is all that matters: it may be a short circuit.
            if (touches || (feeds && only_supplies) || (only_supplies && rails.size() > 1) ||
                (feeds && std::any_of(p.nets.begin(), p.nets.end(), [&](int n) { return is_rail(n); })))
                make_analog(p);
        }
        for (auto &[ref, p] : parts) {
            const json &list = inverters(p);
            for (std::size_t k = 0; k < list.size(); k++) {
                const int in = net_of(p, list[k]["in"]), out = net_of(p, list[k]["out"]);
                const int plus = net_of(p, list[k]["plus"]), minus = net_of(p, list[k]["minus"]);
                if (in < 0 || out < 0 || plus < 0 || minus < 0 || is_rail(out) || amplifiers[&p].contains(k))
                    continue;
                const bool feedback = std::any_of(parts.begin(), parts.end(), [&](const auto &r) {
                    const std::vector<int> &n = r.second.nets;
                    return r.second.info->name == "resistor" &&
                           ((n[0] == in && n[1] == out) || (n[0] == out && n[1] == in));
                });
                if ((!analog.contains(in) || is_supply(in)) && !feedback)
                    continue;
                amplifiers[&p].insert(k);
                again = true;
                for (int n : {in, out, plus, minus})
                    if (!is_rail(n))
                        analog.insert(n);
            }
        }
        if (again)
            continue;
        between.clear();
        pulls.clear();
        std::vector<Between> series;
        std::map<int, std::set<double>> levels; // voltages that a net is pulled to
        std::map<int, std::set<double>> contacts; // and those that buttons connect it to
        const auto volts = supply.solve(true);
        for (auto &[ref, p] : parts) {
            const std::string &name = p.info->name;
            if (p.analog || (name != "resistor" && !is_button(p)))
                continue;
            const int side = is_supply(p.nets[0]) ? 0 : 1, other = p.nets[1 - side];
            if (!is_supply(p.nets[side])) {
                series.push_back({ref, &p, -1});
                continue;
            }
            pulls[other]++;
            between.push_back({ref, &p, side});
            if (const int rail = supply.find_rail(p.nets[side]); rail >= 0 && name == "resistor" && !is_supply(other))
                levels[other].insert(volts[rail].volts);
            else if (rail >= 0 && is_button(p) && !is_supply(other))
                contacts[other].insert(volts[rail].volts);
        }
        for (Between &b : series) {
            const int x = b.part->nets[0], y = b.part->nets[1];
            if (b.part->info->name == "resistor") {
                if (sources.contains(x) != sources.contains(y))
                    b.from = sources.contains(x) ? 0 : 1;
                else if (!sources.contains(x) && pulls.contains(x) != pulls.contains(y))
                    b.from = pulls.contains(x) ? 0 : 1;
                else if (sources.contains(x) && x != y)
                    b.from = 2; // it keeps two buses apart, so that chips on one may override the other
            } else if (x != y) {
                b.from = 2; // a key between two lines of a matrix
            }
            if (b.from < 0) {
                make_analog(*b.part);
                continue;
            }
            if (b.from == 2)
                pulls[x]++, pulls[y]++;
            else
                pulls[b.part->nets[1 - b.from]]++;
            between.push_back(b);
        }
        // A voltage divider.
        for (auto &[ref, p] : parts)
            if (!p.analog && p.info->name == "resistor")
                for (int n : p.nets)
                    if (levels.contains(n) && levels[n].size() > 1 && !p.analog)
                        make_analog(p);
        // Two buttons that short the supply when both are pressed.
        for (auto &[ref, p] : parts)
            if (!p.analog && is_button(p))
                for (int n : p.nets)
                    if (contacts.contains(n) && contacts[n].size() > 1 && !p.analog)
                        make_analog(p);
    }

    auto engine_owner = std::make_unique<AnalogEngine>(sim, supply);
    AnalogEngine &engine = *engine_owner;
    supply.on_update = [&engine] { engine.supplies_changed(); };
    for (int n : analog)
        engine.add_net(n);

    // Electrical data of digital pins.
    static const double kFive = 5;
    struct Electric {
        int low = -1, high = -1; // nets of its ground and supply
        AnalogEngine::PinSupply terminals{{}, {-1, &kFive}};
    };
    auto electric = [&](const Part &p) {
        Electric e;
        for (std::size_t i = 0; i < p.nets.size(); i++) {
            const std::string &type = p.info->pins[i].type;
            const int net = p.nets[i];
            if (net < 0 || (!is_rail(net) && !engine.has(net)))
                continue;
            if (type == "ground" && e.low < 0) {
                e.low = net;
                e.terminals.low = engine.terminal(net);
            }
            if (type == "power" && e.high < 0) {
                e.high = net;
                e.terminals.high = engine.terminal(net);
            }
        }
        return e;
    };

    for (auto &[ref, p] : parts) {
        if (is_supply_symbol(p.info->name) || (!p.analog && (p.info->name == "resistor" || is_button(p) ||
                                                             is_capacitor(p))))
            continue;
        if (is_connector(*p.info) && !p.info->behavior.contains("analog"))
            continue; // a connector, which only joins its nets
        std::vector<int> all = p.nets; // with the internal ones
        for (const std::string &name : p.info->internal)
            all.push_back(sim.add_net(ref + "~" + name));
        std::unique_ptr<Module> m;
        AnalogPart *part = nullptr;
        if (const auto c = crystals.find(&p); c != crystals.end()) {
            p.id = sim.add_module(ref, lib.create(*p.info, p.params), 2);
            sim.connect(p.id, 0, c->second.net);
            const Electric e = electric(*c->second.chip);
            engine.describe(c->second.net, logic_family(lib.families(), c->second.chip->info->logic), e.low, e.high);
            continue;
        }
        const bool block = p.info->behavior.contains("sources");
        std::set<int> not_code; // pins that belong to transistors
        std::optional<ModuleInfo> changed;
        if (const auto a = amplifiers.find(&p); a != amplifiers.end() && !a->second.empty()) {
            changed = *p.info;
            json gates = p.info->behavior.value("gates", json()); // native code has none
            for (std::size_t k : a->second) {
                const json &inverter = inverters(p)[k];
                not_code.insert(p.info->find_pin(inverter["out"]));
                if (gates.is_array()) {
                    not_code.insert(p.info->find_pin(inverter["in"]));
                    json rest = json::array();
                    for (const json &g : gates)
                        if (g["out"] != inverter["out"])
                            rest.push_back(g);
                    gates = std::move(rest);
                }
            }
            if (gates.is_array())
                changed->behavior["gates"] = std::move(gates);
            changed->behavior["analog"] = inverter_devices(p.info->behavior["unbuffered"], a->second);
        }
        SourceBlock *source_block = nullptr;
        if (block) {
            auto owned = std::make_unique<SourceBlock>(supply, std::move(knobs_of[ref]));
            source_block = owned.get();
            m = std::move(owned);
        } else if (p.analog && (has_two_forms(p) || !p.info->behavior.contains("native"))) {
            auto owned = std::make_unique<AnalogPart>(engine);
            part = owned.get();
            m = std::move(owned);
        } else {
            if (changed)
                m = lib.create(*changed, p.params);
            else
                m = lib.create(*p.info, p.params);
        }
        p.id = sim.add_module(ref, std::move(m), static_cast<int>(all.size()), p.info->buses);
        auto numbered = [&](const std::string &letter) {
            std::vector<int> pins;
            for (int k; (k = p.info->find_pin(letter + std::to_string(pins.size()))) >= 0;)
                pins.push_back(k);
            return pins;
        };
        if (std::vector<int> a = numbered("A"), d = numbered("D"); a.size() > 4 && d.size() == 8)
            sim.set_memory(p.id, std::move(a), std::move(d));
        if (const auto l = limits_of.find(ref); source_block && l != limits_of.end()) {
            std::vector<SourceBlock::Limited> outputs;
            for (const Limit &x : l->second) {
                analog::Regulator::Model r;
                r.volts = x.volts, r.max_amperes = x.amperes, r.dropout = 0.3, r.ohms = 0.02;
                r.common_amperes = 0, r.inner_amperes = 1e-6, r.max_input = 2 * SupplyNetwork::kMostVolts, r.limits = true;
                auto &g = engine.add(p.id, std::make_unique<analog::Regulator>(engine.terminal(x.inner), engine.terminal(x.out),
                                                                                engine.terminal(x.minus), r));
                // Bench supplies have a capacitor at their output, which also keeps the regulator calm.
                engine.add(p.id, std::make_unique<analog::Capacitor>(engine.terminal(x.out), engine.terminal(x.minus), 10e-6, false));
                auto &off = engine.add(p.id, std::make_unique<analog::Switch>(engine.terminal(x.out), engine.terminal(x.minus), 100));
                off.closed = !x.on;
                outputs.push_back({x.output, x.parameter, &g, &off});
            }
            source_block->limit(engine, p.id, std::move(outputs));
        }
        if (p.analog) {
            if (part)
                part->index = p.id;
            add_devices(engine, p.id, *p.info, p.params, all, part, std::hash<std::string>{}(ref));
        }
        if (part)
            continue;
        if (changed)
            add_devices(engine, p.id, *changed, p.params, all, nullptr, std::hash<std::string>{}(ref));
        const Electric e = electric(p);
        for (std::size_t i = 0; i < all.size(); i++) {
            if (all[i] < 0 || not_code.contains(static_cast<int>(i)))
                continue;
            if (i >= p.nets.size()) {
                sim.connect(p.id, static_cast<int>(i), all[i]);
                continue;
            }
            const PinInfo &pin = p.info->pins[i];
            const std::string &type = pin.type;
            const bool drives = type == "out" || type == "tristate" || type == "bidir" || type == "open_collector";
            const bool listens = block || type == "in" || type == "power" || type == "ground" || type == "sense";
            if (p.analog && type != "in" && !drives) { // its devices are there, not its code
                if (type == "power" || type == "ground")
                    sim.connect(p.id, static_cast<int>(i), all[i], true);
                else if (type == "sense") // the code only wants its voltage
                    sim.connect(p.id, static_cast<int>(i), all[i], false);
                continue;
            }
            int net = all[i];
            if (drives || type == "in") {
                json entry = p.info->logic;
                if (entry.is_object() && entry.contains("by")) // depends on a parameter
                    entry = json(entry.at(p.params.str(entry["by"]))); // copied first: it is a part of entry
                if (pin.logic.is_object()) {
                    entry = entry.is_object() ? entry : json{{"family", entry}};
                    entry.update(pin.logic);
                }
                LogicFamily family = logic_family(lib.families(), entry);
                if (pin.stands > 0)
                    family.stands = pin.stands;
                if (!engine.has(net)) {
                    if (drives)
                        engine.describe(net, family, e.low, type == "open_collector" ? -1 : e.high);
                } else {
                    if (drives)
                        engine.add_output(p.id, static_cast<int>(i), net, family, e.terminals, type);
                    if (type == "in" || type == "bidir") {
                        net = engine.add_input(p.id, net, family, e.terminals);
                        engine.add(p.id, std::make_unique<analog::InputLoad>(engine.terminal(all[i]), e.terminals.low,
                                                                             family.input_volts, family.input_ohms));
                        if (!pin.rests.empty())
                            engine.add(p.id, std::make_unique<analog::Resistor>(
                                                 engine.terminal(all[i]), pin.rests == "low" ? e.terminals.low : e.terminals.high,
                                                 50e3));
                        if (family.clamps && e.low >= 0 && e.high >= 0 && type == "in")
                            engine.add(p.id, std::make_unique<analog::Clamps>(engine.terminal(all[i]), e.terminals.low,
                                                                              e.terminals.high));
                    }
                }
            }
            sim.connect(p.id, static_cast<int>(i), net, listens);
        }
        if (e.high >= 0 && engine.has(e.high))
            for (std::size_t i = 0; i < p.nets.size(); i++)
                if (const PinInfo &pin = p.info->pins[i]; p.nets[i] == e.high && pin.type == "power") {
                    engine.add_chip(p.id, e.terminals, pin.min_volts, pin.max_volts, pin.amperes);
                    break;
                }
    }
    for (int net : supply.nets())
        sources[net]++;
    for (const auto &[ref, limits] : limits_of)
        for (const Limit &l : limits)
            sources[l.out]++;

    // Resistors and buttons pass the level of one side on to the other.
    for (const Between &b : between) {
        Part &p = *b.part;
        if (b.from == 2) {
            Params both = p.params;
            both.values["both ways"] = "1";
            p.id = sim.add_module(b.ref, lib.create(*p.info, both), 2);
            sim.connect(p.id, 0, p.nets[0]);
            sim.connect(p.id, 1, p.nets[1]);
            continue;
        }
        const int in = p.nets[b.from], out = p.nets[1 - b.from];
        p.id = sim.add_module(b.ref, lib.create(*p.info, p.params), 2);
        sim.connect(p.id, 0, out);
        engine.describe_pull(out, in);
        if (in != out)
            sim.connect(p.id, 1, in, true);
    }

    // Chips, their supplies and what they may be connected to.
    struct Owner {
        std::string ref;
        int power = -1, ground = -1; // rails
        int chip = -1;
    };
    std::map<const Part *, Owner> owners;
    for (auto &[ref, p] : parts) {
        Owner o{ref};
        SupplyNetwork::Chip chip{p.id, -1, {}};
        for (std::size_t i = 0; i < p.nets.size(); i++) {
            const PinInfo &pin = p.info->pins[i];
            const int rail = supply.find_rail(p.nets[i]);
            if (pin.type == "ground" && chip.ground < 0)
                chip.ground = rail;
            if (pin.type == "power") {
                chip.feeds.push_back({rail, pin.min_volts, pin.max_volts});
                if (o.power < 0) // the logic runs from the first supply pin, as in electric()
                    o.power = rail;
            }
        }
        if (chip.feeds.empty())
            continue;
        if (const Electric e = electric(p); (e.high >= 0 && engine.has(e.high)) || (e.low >= 0 && engine.has(e.low))) {
            if (!p.digital())
                continue;
            // The analog engine switches it on.
            if (p.info->behavior.contains("native"))
                sim.set_remake(p.id, [&lib, info = p.info, params = p.params] { return lib.create(*info, params); });
            if (e.high >= 0 && engine.has(e.high))
                sim.set_power(p.id, false);
            continue;
        }
        o.ground = chip.ground;
        o.chip = static_cast<int>(supply.chips.size());
        supply.chips.push_back(std::move(chip));
        const ModuleInfo *info = p.info;
        if (p.digital() && info->behavior.contains("native"))
            sim.set_remake(p.id, [&lib, info, params = p.params] { return lib.create(*info, params); });
        owners.emplace(&p, std::move(o));
    }
    for (const SupplyNetwork::Finding &f : supply.settle()) {
        std::string where = "Supplies";
        for (const auto &[p, o] : owners)
            if (o.chip == f.chip)
                where = o.ref;
        problem(where, f.code, f.message);
    }
    for (const SupplyNetwork::Chip &c : supply.chips)
        sim.set_power(c.module, c.on);

    // Signals must not join circuits with different grounds, nor exceed a chip's supply.
    const auto volts = supply.solve(true);
    struct Member {
        const Owner *owner;
        std::string pin;
        bool drives;
        double stands; // volts of an open collector, 0 when it is like any pin
    };
    std::map<int, std::vector<Member>> members;
    for (const auto &[ref, p] : parts) {
        const auto o = owners.find(&p);
        if (o == owners.end() || o->second.ground < 0 || o->second.power < 0 ||
            volts[o->second.ground].island != volts[o->second.power].island)
            continue;
        for (std::size_t i = 0; i < p.nets.size(); i++) {
            const PinInfo &pin = p.info->pins[i];
            if (p.nets[i] < 0 || pin.isolated || pin.type == "power" || pin.type == "ground" || pin.type == "nc" ||
                pin.type == "passive")
                continue;
            members[p.nets[i]].push_back({&o->second, pin.name, pin.type == "out" || pin.type == "tristate" ||
                                                                    pin.type == "bidir",
                                         pin.stands});
        }
    }
    for (const auto &[net, list] : members) {
        const int rail = supply.find_rail(net);
        for (const Member &m : list) {
            const auto &ground = volts[m.owner->ground], &power = volts[m.owner->power];
            const std::string pin = "pin " + m.pin + " ";
            if (rail >= 0) {
                if (volts[rail].island != ground.island)
                    problem(m.owner->ref, "isolation", pin + "is on '" + sim.net_name(net) +
                                                           "', which is isolated from the chip's ground");
                else if (volts[rail].volts > std::max(power.volts, ground.volts + m.stands) + 0.5 || volts[rail].volts < ground.volts - 0.5)
                    problem(m.owner->ref, "input-voltage", pin + "gets " + text(volts[rail].volts - ground.volts) +
                                                               " but the chip runs at " +
                                                               text(power.volts - ground.volts));
                continue;
            }
            if (const Member &first = list.front();
                volts[first.owner->ground].island != ground.island ||
                std::abs(volts[first.owner->ground].volts - ground.volts) > 0.5) {
                problem("Net " + sim.net_name(net), "isolation",
                        "joins " + first.owner->ref + " and " + m.owner->ref +
                            ", which have different grounds. Use an optocoupler, or connect the grounds");
                break;
            }
            const auto strong = std::find_if(list.begin(), list.end(), [&](const Member &d) {
                return d.drives && d.owner != m.owner &&
                       volts[d.owner->power].volts > std::max(power.volts, ground.volts + m.stands) + 0.5;
            });
            if (strong != list.end())
                problem(m.owner->ref, "input-voltage", pin + "can get " +
                                                           text(volts[strong->owner->power].volts - ground.volts) +
                                                           " from " + strong->owner->ref + " but the chip runs at " +
                                                           text(power.volts - ground.volts));
        }
    }
    for (const Between &b : between) { // pull-ups to another supply
        const int side = b.from;
        if (side == 2)
            continue;
        const int rail = supply.find_rail(b.part->nets[side]);
        const auto list = members.find(b.part->nets[1 - side]);
        if (rail < 0 || list == members.end())
            continue;
        for (const Member &m : list->second) {
            const auto &ground = volts[m.owner->ground], &power = volts[m.owner->power];
            if (volts[rail].island != ground.island)
                problem(b.ref, "isolation", "connects " + m.owner->ref + " to a supply that is isolated from it");
            else if (m.stands && volts[rail].volts > ground.volts + m.stands + 0.5)
                problem(b.ref, "overvoltage", "pulls pin " + m.pin + " of " + m.owner->ref + " to " +
                                                  text(volts[rail].volts - ground.volts) + " but it stands only " +
                                                  text(m.stands));
            else if (!m.stands && volts[rail].volts > power.volts + 0.5)
                problem(b.ref, "input-voltage", "pulls pin " + m.pin + " of " + m.owner->ref + " to " +
                                                    text(volts[rail].volts - ground.volts) + " but the chip runs at " +
                                                    text(power.volts - ground.volts));
        }
    }

    const std::vector<int> rails = supply.nets();
    { // also without any supply, because the analog engine refers to it
        const int id = sim.add_module("Supplies", std::move(network), static_cast<int>(rails.size()));
        for (std::size_t i = 0; i < rails.size(); i++)
            sim.connect(id, static_cast<int>(i), rails[i]);
    }
    // Instruments read levels on analog nets that nobody else reads.
    for (int n : analog)
        engine.add_input(-1, n, logic_family(lib.families(), "cmos"), {{}, {-1, &kFive}}, false);
    {
        const int pins = engine.finish(), id = sim.add_module("Analog", std::move(engine_owner), pins);
        for (int i = 0; i < pins; i++)
            sim.connect(id, i, engine.pins()[i]);
        sim.set_solver(id);
    }
    // An input that only a part left out of the simulation drives is as the designer meant it.
    std::set<int> quiet;
    for (const std::string &n : beside_left_out)
        if (const auto it = nets.find(n); it != nets.end())
            quiet.insert(it->second);
    for (const auto &[ref, p] : parts)
        for (std::size_t i = 0; i < p.nets.size(); i++)
            if (p.info->pins[i].type == "in" && p.info->pins[i].rests.empty() && !engine.has(p.nets[i]) &&
                !quiet.contains(p.nets[i]) &&
                (p.nets[i] < 0 || (!sources.contains(p.nets[i]) && !pulls.contains(p.nets[i]))))
                problem(ref, "floating-input", "input " + p.info->pins[i].name + " is not driven by anything");
    return problems;
}

} // namespace theseus
