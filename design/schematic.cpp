// SPDX-License-Identifier: AGPL-3.0-or-later
#include "netlist.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace theseus {

bool unit_has(int unit_of_item, int unit) { return unit_of_item == 0 || unit_of_item == unit; }

bool on_wire(const Wire &w, Point p) {
    const Point d = w.b - w.a, e = p - w.a;
    return static_cast<long long>(d.x) * e.y == static_cast<long long>(d.y) * e.x &&
           p.x >= std::min(w.a.x, w.b.x) && p.x <= std::max(w.a.x, w.b.x) && p.y >= std::min(w.a.y, w.b.y) &&
           p.y <= std::max(w.a.y, w.b.y);
}

std::vector<PlacedPin> placed_pins(const Schematic &s, const SymbolStore &store) {
    std::vector<PlacedPin> out;
    for (std::size_t i = 0; i < s.parts.size(); i++)
        for (const SymbolPin &pin : store.symbol(s.parts[i].module).pins)
            if (unit_has(pin.unit, s.parts[i].unit))
                out.push_back({static_cast<int>(i), &pin, s.parts[i].place.apply(pin.at)});
    return out;
}

std::string Schematic::free_reference(const std::string &prefix) const {
    for (int n = 1;; n++) {
        std::string ref = prefix + std::to_string(n);
        if (std::none_of(parts.begin(), parts.end(), [&](const Part &p) { return p.ref == ref; }))
            return ref;
    }
}

int Schematic::free_unit(const std::string &ref, const SymbolStore &store) const {
    std::set<int> used;
    std::string module;
    for (const Part &p : parts)
        if (p.ref == ref) {
            used.insert(p.unit);
            module = p.module;
        }
    if (module.empty())
        return 0;
    for (int u = 1; u <= store.symbol(module).units; u++)
        if (!used.contains(u))
            return u;
    return 0;
}

Box Schematic::bounds(const SymbolStore &store) const {
    bool first = true;
    Box b;
    auto add = [&](Point p) {
        if (first)
            b = Box::around(p);
        first = false;
        b.include(p);
    };
    for (const Part &p : parts) {
        Box s = store.symbol(p.module).bounds(p.unit);
        add(p.place.apply({s.left, s.top}));
        add(p.place.apply({s.right, s.bottom}));
    }
    for (const Wire &w : wires) {
        add(w.a);
        add(w.b);
    }
    for (const Label &l : labels)
        add(l.at);
    for (const Note &n : notes)
        add(n.at);
    for (const Plot &p : plots) {
        add(p.at);
        add({p.at.x + p.width, p.at.y + p.height});
    }
    return b;
}

void Schematic::tidy(const SymbolStore &store) {
    std::erase_if(wires, [](const Wire &w) { return w.a == w.b; });
    std::set<Point> keep; // places where a wire may not be joined
    for (const PlacedPin &p : placed_pins(*this, store))
        keep.insert(p.at);
    for (const Label &l : labels)
        keep.insert(l.at);
    auto contains = [](const Wire &w, const Wire &o) { return on_wire(w, o.a) && on_wire(w, o.b); };
    for (bool again = true; again;) {
        again = false;
        for (std::size_t i = 0; i < wires.size() && !again; i++)
            for (std::size_t j = 0; j < wires.size() && !again; j++) {
                if (i == j)
                    continue;
                Wire &w = wires[i], o = wires[j];
                if (contains(w, o)) {
                    wires.erase(wires.begin() + static_cast<std::ptrdiff_t>(j));
                    again = true;
                    break;
                }
                for (int turn = 0; turn < 4 && !again; turn++) { // try all ways of meeting end to end
                    const Point joint = turn & 1 ? w.a : w.b, far = turn & 1 ? w.b : w.a;
                    const Point joint2 = turn & 2 ? o.a : o.b, far2 = turn & 2 ? o.b : o.a;
                    if (joint != joint2 || keep.contains(joint) || !on_wire({far, far2}, joint))
                        continue;
                    const auto others = std::count_if(wires.begin(), wires.end(),
                                                      [&](const Wire &x) { return on_wire(x, joint); });
                    if (others != 2)
                        continue;
                    w = {far, far2};
                    wires.erase(wires.begin() + static_cast<std::ptrdiff_t>(j));
                    again = true;
                }
            }
    }
}

std::vector<Point> Schematic::junctions(const SymbolStore &store) const {
    std::map<Point, int> ends;
    for (const Wire &w : wires) {
        ends[w.a]++;
        ends[w.b]++;
    }
    for (const PlacedPin &p : placed_pins(*this, store))
        if (!p.pin->hidden)
            ends[p.at]++;
    std::vector<Point> out;
    for (const auto &[p, n] : ends) {
        int meet = n;
        for (const Wire &w : wires)
            if (p != w.a && p != w.b && on_wire(w, p))
                meet += 2;
        if (meet > 2)
            out.push_back(p);
    }
    return out;
}

std::vector<Point> Schematic::open_pins(const SymbolStore &store) const {
    const std::vector<PlacedPin> pins = placed_pins(*this, store);
    std::map<Point, int> count;
    for (const PlacedPin &p : pins)
        count[p.at]++;
    std::vector<Point> out;
    for (const PlacedPin &p : pins) {
        const bool used =
            p.pin->hidden || count[p.at] > 1 ||
            std::any_of(wires.begin(), wires.end(), [&](const Wire &w) { return on_wire(w, p.at); }) ||
            std::any_of(labels.begin(), labels.end(), [&](const Label &l) { return l.at == p.at; }) ||
            std::find(no_connects.begin(), no_connects.end(), p.at) != no_connects.end();
        if (!used)
            out.push_back(p.at);
    }
    return out;
}

// ---------------------------------------------------------------- netlist

std::string param_of(const Part &x, const SymbolStore &store, const std::string &name) {
    if (const auto it = x.params.find(name); it != x.params.end())
        return it->second;
    const ModuleInfo *m = store.module(x.module);
    const ParamInfo *i = m ? m->find_param(name) : nullptr;
    return i ? i->value : std::string();
}

bool on_boards(const Part &x, const SymbolStore &store) {
    const std::string on = param_of(x, store, "board");
    return on != "false" && on != "0";
}

std::optional<Selector> selector_of(const Part &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    if (!m || !m->behavior.contains("selector"))
        return {};
    const auto &j = m->behavior.at("selector");
    Selector s;
    s.param = j.at("param");
    for (const auto &pin : j.at("contacts"))
        s.contacts.push_back(pin);
    const auto number = [&](const std::string &name, int otherwise) {
        double v = 0;
        return parse_number(param_of(x, store, name), v) ? static_cast<int>(std::lround(v)) : otherwise;
    };
    if (j.contains("stop"))
        s.contacts.resize(static_cast<std::size_t>(std::clamp(number(j.at("stop"), 0), 2, static_cast<int>(s.contacts.size()))));
    s.position = std::clamp(number(s.param, 1), 1, static_cast<int>(s.contacts.size()));
    return s;
}

std::vector<std::pair<int, int>> shunts_of(const Part &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    if (!m || !is_jumper(*m))
        return {};
    try {
        return jumper_pairs(*m, param_of(x, store, "shunts"));
    } catch (const std::exception &) {
        return {};
    }
}

std::string supply_net(const Part &p, const SymbolStore &store) {
    if (const auto it = p.params.find("net"); it != p.params.end())
        return it->second;
    return store.module(p.module)->find_param("net")->value;
}

Netlist extract_netlist(const Schematic &s, const SymbolStore &store) {
    NetBuilder b(store);
    for (const Wire &w : s.wires)
        b.wire(b.at(w.a), b.at(w.b));
    for (const Label &l : s.labels)
        b.join(b.at(l.at), b.named(l.text));
    std::set<std::pair<std::string, std::string>> seen;
    for (const Part &p : s.parts) {
        const ModuleInfo &m = b.add(p);
        const bool supply = is_supply_symbol(p.module);
        for (const SymbolPin &pin : store.symbol(p.module).pins) {
            if (!unit_has(pin.unit, p.unit))
                continue;
            const int node = b.at(p.place.apply(pin.at));
            if (supply) {
                b.join(node, b.named(supply_net(p, store)));
                continue;
            }
            const int i = m.find_pin_number(pin.number);
            if (i < 0)
                throw std::runtime_error(p.ref + ": the symbol has a pin " + pin.number + " that the module lacks");
            if (!seen.insert({p.ref, m.pins[i].name}).second && pin.unit != 0)
                throw std::runtime_error(p.ref + ": unit " + std::to_string(p.unit) + " is on the sheet twice");
            b.pin(p.ref, m.pins[i], node);
        }
    }
    // Whatever lies on a wire is connected to it.
    for (const auto &[p, node] : b.points())
        for (const Wire &w : s.wires)
            if (on_wire(w, p))
                b.join(node, b.at(w.a));

    Netlist out = b.finish();
    for (const Wire &w : s.wires)
        out.wire_nets.push_back(b.net_of(b.at(w.a)));
    for (const Label &l : s.labels)
        out.label_nets.push_back(b.net_of(b.at(l.at)));
    return out;
}

} // namespace theseus
