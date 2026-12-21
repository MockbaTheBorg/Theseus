// SPDX-License-Identifier: AGPL-3.0-or-later
#include "subcircuit.h"

#include <algorithm>
#include <functional>
#include <set>
#include <stdexcept>

#include "board.h"

namespace theseus {

using json = theseus::Json;

bool fits_boards(const ModuleInfo &m) {
    return !(is_subcircuit(m.name) || is_template(m)) || package_of(m).kind != Package::Beside;
}

std::string free_key(const Insides &all, const std::string &wish) {
    for (int n = 1;; n++)
        if (std::string key = wish + "-" + std::to_string(n); !all.contains(key))
            return key;
}

std::string pins_problem(const std::vector<PinInfo> &pins) {
    if (pins.empty())
        return "a subcircuit needs at least one pin";
    std::set<std::string> names, numbers;
    for (const PinInfo &p : pins) {
        for (const auto &[text, what] : {std::pair(p.name, "name"), std::pair(p.number, "number")}) {
            if (text.empty())
                return "a pin has no " + std::string(what);
            if (static_cast<int>(text.size()) > kPinNameLimit)
                return "'" + text + "' is longer than " + std::to_string(kPinNameLimit) + " letters";
            if (!std::all_of(text.begin(), text.end(), [](unsigned char c) {
                    return std::isalnum(c) || std::string_view("_-+/~#*").find(static_cast<char>(c)) != std::string_view::npos;
                }))
                return "'" + text + "' may contain only letters, digits and _ - + / ~ # *";
        }
        if (!names.insert(p.name).second)
            return "two pins are called " + p.name;
        if (!numbers.insert(p.number).second)
            return "two pins have the number " + p.number;
    }
    return {};
}

// ---------------------------------------------------------------- modules and symbols

namespace {

ModuleInfo outer_module(const std::string &key, const Inside &x) {
    ModuleInfo m;
    m.name = "sub:" + key;
    m.title = x.title;
    m.prefix = "U";
    m.footprint = x.footprint;
    if (!x.footprint.empty())
        m.footprints.push_back({x.footprint, {}});
    m.pins = x.pins;
    m.behavior = {{"subcircuit", true}};
    return m;
}

ModuleInfo pins_module(const std::string &key, const Inside &x) {
    ModuleInfo m;
    m.name = "pins:" + key;
    m.title = "Pin of " + x.title;
    m.prefix = "#";
    m.behavior = json::object();
    for (const PinInfo &p : x.pins)
        if (!is_supply_pin(p)) {
            m.pins.push_back({p.name, p.number, "passive"});
        }
    return m;
}

// One flag for each pin, pointing at the place where the wire begins.
Symbol pins_symbol(const ModuleInfo &m) {
    Symbol s;
    s.units = std::max(1, static_cast<int>(m.pins.size()));
    for (int i = 0; i < static_cast<int>(m.pins.size()); i++) {
        const int width = 100 * kPinNameLimit + 4 * kGrid, tip = kGrid;
        s.graphics.push_back({Graphic::Line, i + 1,
                              {{2 * kGrid, 0}, {2 * kGrid + tip, -90}, {2 * kGrid + width, -90}, {2 * kGrid + width, 90},
                               {2 * kGrid + tip, 90}, {2 * kGrid, 0}},
                              0, 15, Graphic::Background, {}, 0});
        s.pins.push_back({i + 1, {0, 0}, 0, 2 * kGrid, m.pins[i].name, m.pins[i].number, "line", false});
    }
    s.name_offset = 160;
    return s;
}

} // namespace

void define(SymbolStore &store, const Insides &all) {
    std::map<std::string, ModuleInfo> modules;
    std::map<std::string, Symbol> symbols;
    for (const auto &[key, x] : all) {
        ModuleInfo outer = outer_module(key, x), pins = pins_module(key, x);
        symbols[outer.name] = generate_symbol(outer);
        symbols[pins.name] = pins_symbol(pins);
        modules[outer.name] = std::move(outer);
        modules[pins.name] = std::move(pins);
    }
    store.define(std::move(modules), std::move(symbols));
}

// ---------------------------------------------------------------- making one

Inside new_inside(const ModuleInfo &m) { return {m.name, m.title, m.footprint, m.pins, {}}; }

void place_pins(Inside &x, const std::string &key) {
    const ModuleInfo outer = outer_module(key, x), pins = pins_module(key, x);
    const Symbol around = generate_symbol(outer);
    std::set<int> placed;
    int bottom = 0;
    bool any = false;
    for (const Part &p : x.sheet.parts)
        if (is_pins(p.module)) {
            placed.insert(p.unit);
            bottom = any ? std::max(bottom, p.place.at.y) : p.place.at.y;
            any = true;
        }
    // In the order of the symbol: left pins at the left, right ones at the right.
    std::map<int, int> next; // side to the next row
    const int first_row = any ? bottom + 4 * kGrid : 0;
    for (const SymbolPin &pin : around.pins) {
        const int i = pins.find_pin_number(pin.number);
        if (i < 0 || placed.contains(i + 1) || (pin.angle != 0 && pin.angle != 180))
            continue;
        const bool right = pin.angle == 180;
        int &row = next.try_emplace(right, first_row).first->second;
        // The flags point inwards. On the left side they are mirrored.
        x.sheet.parts.push_back({kPinsRef, pins.name, i + 1, {{right ? 160 * kGrid : 0, row}, 0, !right}, {}});
        row += 2 * kGrid;
    }
}

bool contains(const Insides &all, const std::string &outer, const std::string &key) {
    std::set<std::string> seen;
    std::function<bool(const std::string &)> look = [&](const std::string &k) {
        if (k == key)
            return true;
        const auto it = all.find(k);
        if (it == all.end() || !seen.insert(k).second)
            return false;
        return std::any_of(it->second.sheet.parts.begin(), it->second.sheet.parts.end(),
                           [&](const Part &p) { return is_subcircuit(p.module) && look(inside_key(p.module)); });
    };
    return look(outer);
}

Insides used_insides(const std::vector<Part> &parts, const Insides &all) {
    Insides out;
    std::function<void(const std::vector<Part> &)> take = [&](const std::vector<Part> &list) {
        for (const Part &p : list)
            if (is_subcircuit(p.module))
                if (const auto it = all.find(inside_key(p.module)); it != all.end() && out.insert(*it).second)
                    take(it->second.sheet.parts);
    };
    take(parts);
    return out;
}

std::vector<Instance> instances(const std::vector<const Part *> &parts, const Insides &all) {
    std::vector<Instance> out;
    std::vector<std::string> open; // subcircuits around; none can be in itself
    std::function<void(const std::string &, const Part &)> add = [&](const std::string &path, const Part &p) {
        out.push_back({path + p.ref, &p});
        if (!is_subcircuit(p.module))
            return;
        const std::string key = inside_key(p.module);
        const auto it = all.find(key);
        if (it == all.end() || std::find(open.begin(), open.end(), key) != open.end())
            return;
        open.push_back(key);
        for (const Part &q : it->second.sheet.parts)
            if (!is_pins(q.module))
                add(path + p.ref + "/", q);
        open.pop_back();
    };
    for (const Part *p : parts)
        add("", *p);
    return out;
}

void reattach(Schematic &s, const std::string &module, const Symbol &before, const Symbol &after,
              const std::map<std::string, std::string> &renumbered) {
    std::map<Point, Point> moves;
    for (const Part &p : s.parts) {
        if (p.module != module)
            continue;
        for (const SymbolPin &a : before.pins)
            if (const auto to = renumbered.find(a.number); to != renumbered.end() && unit_has(a.unit, p.unit))
                for (const SymbolPin &b : after.pins)
                    if (b.number == to->second && unit_has(b.unit, p.unit))
                        moves[p.place.apply(a.at)] = p.place.apply(b.at);
    }
    auto follow = [&](Point &p) {
        if (const auto it = moves.find(p); it != moves.end())
            p = it->second;
    };
    std::vector<Wire> more;
    for (Wire &w : s.wires) {
        const bool straight = w.a.x == w.b.x || w.a.y == w.b.y, level = w.a.y == w.b.y;
        follow(w.a);
        follow(w.b);
        if (straight && w.a.x != w.b.x && w.a.y != w.b.y) {
            const Point corner = level ? Point{w.b.x, w.a.y} : Point{w.a.x, w.b.y}, end = w.b;
            w.b = corner;
            more.push_back({corner, end});
        }
    }
    s.wires.insert(s.wires.end(), more.begin(), more.end());
    for (Label &l : s.labels)
        follow(l.at);
    for (Point &p : s.no_connects)
        follow(p);
}

void change_pins(Schematic &main, Insides &all, SymbolStore &store, const std::string &key, const Inside &wanted) {
    if (const std::string why = pins_problem(wanted.pins); !why.empty())
        throw std::runtime_error(why);
    Inside &x = all.at(key);
    std::map<std::string, std::string> stays, taken; // old to new number and back
    auto same = [&](auto member) {
        for (const PinInfo &a : x.pins)
            for (const PinInfo &b : wanted.pins)
                if (a.*member == b.*member && !stays.contains(a.number) && !taken.contains(b.number)) {
                    stays[a.number] = b.number;
                    taken[b.number] = a.number;
                }
    };
    if (x.base.empty())
        same(&PinInfo::name);
    same(&PinInfo::number); // of a real chip, only the names can change

    const std::string outer = "sub:" + key, inner = "pins:" + key;
    const ModuleInfo pins_before = *store.module(inner);
    const Symbol before = store.symbol(outer);
    x.pins = wanted.pins;
    x.title = wanted.title;
    x.footprint = wanted.footprint;
    define(store, all);
    const Symbol after = store.symbol(outer);
    reattach(main, outer, before, after, stays);
    for (auto &[k, other] : all)
        reattach(other.sheet, outer, before, after, stays);

    // On the inner sheet pins are units of one part, in the order of the list.
    const ModuleInfo &pins = *store.module(inner);
    std::erase_if(x.sheet.parts, [&](Part &p) {
        if (p.module != inner)
            return false;
        const auto to = p.unit < 1 || p.unit > static_cast<int>(pins_before.pins.size())
                            ? stays.end()
                            : stays.find(pins_before.pins[static_cast<std::size_t>(p.unit - 1)].number);
        const int i = to == stays.end() ? -1 : pins.find_pin_number(to->second);
        p.unit = i + 1;
        return i < 0;
    });
    place_pins(x, key);
}

Inside copied(const Inside &from, const std::string &old_key, const std::string &key) {
    Inside x = from;
    for (Part &p : x.sheet.parts)
        if (p.module == "pins:" + old_key)
            p.module = "pins:" + key;
    return x;
}

// ---------------------------------------------------------------- flattening

namespace {

std::string without_digits(std::string s) {
    while (!s.empty() && std::isdigit(static_cast<unsigned char>(s.back())))
        s.pop_back();
    return s;
}

class Flattener {
  public:
    Flattener(Netlist &net, const Insides &all, const SymbolStore &store) : top_(net), all_(all), store_(store) {}

    void run() {
        Netlist &net = top_;
        expand(net, "", nullptr, {});
        // Nets that became one get the name that is the outermost; supplies come first.
        std::map<std::string, std::string> best;
        auto rank = [&](const std::string &n) {
            return std::tuple(!rails_.contains(n), std::count(n.begin(), n.end(), '/'), n);
        };
        for (const auto &[n, parent] : parent_) {
            auto [it, fresh] = best.try_emplace(find(n), n);
            if (!fresh && rank(n) < rank(it->second))
                it->second = n;
        }
        auto name = [&](const std::string &n) { return parent_.contains(n) ? best.at(find(n)) : n; };

        json nets = json::object();
        for (const auto &[n, list] : members_)
            for (const std::string &m : list)
                nets[name(n)].push_back(m);
        for (auto &[ref, c] : components_.items())
            if (ref.starts_with("#") && c.at("module") == "vcc" && c.contains("params") && c["params"].contains("ground"))
                c["params"]["ground"] = name(c["params"]["ground"]);
        net.circuit = {{"components", std::move(components_)}, {"nets", std::move(nets)}};
        for (auto *list : {&net.wire_nets, &net.label_nets})
            for (std::string &n : *list)
                n = name(n);
        net.pin_nets.clear();
        for (const auto &[pin, n] : pins_)
            net.pin_nets[pin] = name(n);
        for (const auto &[path, local] : local_)
            for (const auto &[inner, n] : local)
                net.inner[path][inner] = name(n);
    }

  private:
    std::string find(std::string n) {
        while (true) {
            const std::string &p = parent_.try_emplace(n, n).first->second;
            if (p == n)
                return n;
            n = p;
        }
    }
    void join(const std::string &a, const std::string &b) {
        const std::string x = find(a), y = find(b);
        if (x != y)
            parent_[x] = y;
    }

    // The pin of the chip that a supply symbol inside of it means.
    static std::vector<const PinInfo *> pins_for(const Inside &chip, const std::string &module, const std::string &rail) {
        std::vector<const PinInfo *> named, any;
        for (const PinInfo &p : chip.pins) {
            if (p.type != (module == "gnd" ? "ground" : "power"))
                continue;
            if (p.name == rail || without_digits(p.name) == rail)
                named.push_back(&p);
            if (without_digits(p.name) != "VCCIO") // the core of the chip has its own pins
                any.push_back(&p);
        }
        if (!named.empty())
            return named;
        return rail == (module == "gnd" ? "GND" : "VCC") ? any : named;
    }

    void expand(Netlist &net, const std::string &path, const Inside *chip, const std::map<std::string, std::string> &outside) {
        std::map<std::string, std::string> kinds; // reference to module
        std::map<std::string, std::string> meant; // supply symbol to the net outside, or nothing if that pin is open
        auto &local = local_[path.substr(0, path.empty() ? 0 : path.size() - 1)];
        for (auto &[ref, c] : net.circuit.at("components").items()) {
            const std::string module = c.at("module");
            kinds[ref] = module;
            if (is_pins(module) || is_subcircuit(module))
                continue;
            if (!is_supply_symbol(module)) {
                components_[path + ref] = c;
                continue;
            }
            const std::string rail = ref.substr(1);
            if (chip) {
                if (const auto pins = pins_for(*chip, module, rail); !pins.empty()) {
                    std::string &n = meant[ref];
                    for (const PinInfo *p : pins)
                        if (const auto it = outside.find(p->name); n.empty() && it != outside.end())
                            n = it->second;
                    continue;
                }
                if (c.contains("params") && c["params"].contains("ground")) {
                    const std::string ground = c["params"]["ground"];
                    if (net.circuit.at("nets").contains(ground))
                        c["params"]["ground"] = path + ground;
                }
            }
            if (const auto it = components_.find(ref); it == components_.end()) {
                components_[ref] = c;
            } else {
                auto volts = [](const json &x) { return x.value("params", json::object()).value("volts", std::string("auto")); };
                if (it->at("module") != module || volts(*it) != volts(c))
                    throw std::runtime_error("the symbols of supply '" + rail + "' do not agree: " + path + " has another one");
            }
        }
        std::map<std::string, std::map<std::string, std::string>> deeper; // pins of the subcircuits in here
        for (const auto &[n, list] : net.circuit.at("nets").items()) {
            const std::string flat = path + n;
            local[n] = flat;
            find(flat);
            for (const std::string m : list) {
                const auto dot = m.find('.');
                const std::string ref = m.substr(0, dot), pin = m.substr(dot + 1), &module = kinds.at(ref);
                if (is_pins(module)) {
                    if (const auto it = outside.find(pin); it != outside.end())
                        join(flat, it->second);
                } else if (is_subcircuit(module)) {
                    deeper[ref][pin] = flat;
                    pins_[{path + ref, pin}] = flat;
                } else if (const auto it = meant.find(ref); it != meant.end()) {
                    if (!it->second.empty())
                        join(flat, it->second);
                } else if (is_supply_symbol(module)) {
                    const auto [first, fresh] = supply_nets_.try_emplace(ref, flat);
                    if (fresh)
                        members_[flat].push_back(m);
                    else
                        join(flat, first->second);
                    rails_.insert(flat);
                } else {
                    members_[flat].push_back(path + m);
                    pins_[{path + ref, pin}] = flat;
                }
            }
        }
        for (const auto &[ref, module] : kinds) {
            if (!is_subcircuit(module))
                continue;
            const std::string key = inside_key(module), full = path + ref;
            const auto it = all_.find(key);
            if (it == all_.end())
                throw std::runtime_error(full + ": its contents are missing");
            if (std::find(open_.begin(), open_.end(), key) != open_.end())
                throw std::runtime_error(full + ": a subcircuit cannot contain itself");
            const std::map<std::string, std::string> &connected = deeper[ref];
            Netlist inner;
            try {
                inner = extract_netlist(it->second.sheet, store_);
            } catch (const std::exception &e) {
                throw std::runtime_error("in " + full + ": " + e.what());
            }
            bool parts = false;
            for (const auto &[r, c] : inner.circuit.at("components").items())
                parts |= !is_supply_symbol(c.at("module")) && !is_pins(c.at("module"));
            if (!parts)
                top_.warnings.push_back({full, "empty", "there is nothing inside of this subcircuit yet", 0, 0, 0, 1});
            std::string open;
            for (const PinInfo &p : it->second.pins)
                if (is_supply_pin(p) && !connected.contains(p.name))
                    open += (open.empty() ? "" : ", ") + p.name;
            if (!open.empty())
                top_.warnings.push_back({full, "open-supply", "supply pins are not connected: " + open, 0, 0, 0, 1});
            for (const std::string &r : inner.without_supply)
                top_.without_supply.push_back(full + "/" + r);
            open_.push_back(key);
            expand(inner, full + "/", &it->second, connected);
            open_.pop_back();
        }
    }

    Netlist &top_;
    const Insides &all_;
    const SymbolStore &store_;
    json components_ = json::object();
    std::map<std::string, std::vector<std::string>> members_;
    std::map<std::string, std::string> parent_;
    std::set<std::string> rails_;
    std::map<std::string, std::string> supply_nets_; // supply symbol to its first net
    std::map<std::pair<std::string, std::string>, std::string> pins_;
    std::map<std::string, std::map<std::string, std::string>> local_;
    std::vector<std::string> open_;
};

} // namespace

void flatten(Netlist &net, const Insides &all, const SymbolStore &store) {
    const json &parts = net.circuit.at("components");
    if (std::none_of(parts.begin(), parts.end(), [](const json &c) { return is_subcircuit(c.at("module")); }))
        return;
    Flattener(net, all, store).run();
}

} // namespace theseus
