// SPDX-License-Identifier: AGPL-3.0-or-later
#include "symbol.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <iterator>
#include <stdexcept>

namespace theseus {

void Box::include(Point p) {
    left = std::min(left, p.x);
    right = std::max(right, p.x);
    top = std::min(top, p.y);
    bottom = std::max(bottom, p.y);
}

Point Placement::apply(Point p) const {
    if (mirror)
        p.x = -p.x;
    for (int i = 0; i < (rotation & 3); i++)
        p = {p.y, -p.x};
    return at + p;
}

int Placement::apply_angle(int degrees) const {
    if (mirror)
        degrees = 180 - degrees;
    return ((degrees + 90 * rotation) % 360 + 360) % 360;
}

namespace {

// ---------------------------------------------------------------- s-expressions

struct Node {
    std::string text; // of an atom, or the first word of a list
    std::vector<Node> items;
    const Node *find(std::string_view name) const {
        for (const Node &n : items)
            if (n.text == name && !n.items.empty())
                return &n;
        return nullptr;
    }
    const std::string &word(std::size_t i) const {
        if (i >= items.size())
            throw std::runtime_error("symbol: '" + text + "' is incomplete");
        return items[i].text;
    }
    int length(std::size_t i) const { return static_cast<int>(std::lround(std::stod(word(i)) * 100)); }
    Point point(std::size_t i = 1) const { return {length(i), -length(i + 1)}; } // KiCad's y goes up here
};

// items[0] repeats the first word, so that items[1] is the first argument as in KiCad's documents.
Node parse(const std::string &s, std::size_t &i, int depth = 0) {
    if (depth > 50)
        throw std::runtime_error("symbol: nested too deeply");
    auto skip = [&] {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
            i++;
        if (i >= s.size())
            throw std::runtime_error("symbol: unexpected end of file");
    };
    skip();
    Node n;
    if (s[i] == '(') {
        i++;
        for (skip(); s[i] != ')'; skip())
            n.items.push_back(parse(s, i, depth + 1));
        i++;
        if (!n.items.empty())
            n.text = n.items[0].text;
        return n;
    }
    if (s[i] == '"') {
        for (i++; i < s.size() && s[i] != '"'; i++) {
            if (s[i] == '\\' && i + 1 < s.size())
                i++;
            n.text += s[i];
        }
        i++;
        return n;
    }
    while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])) && s[i] != '(' && s[i] != ')')
        n.text += s[i++];
    if (n.text.empty())
        throw std::runtime_error("symbol: unexpected ')'");
    return n;
}

// The height of a text from its (effects (font (size h w))), or the usual one.
int text_size(const Node &n) {
    const Node *e = n.find("effects"), *f = e ? e->find("font") : nullptr, *s = f ? f->find("size") : nullptr;
    return s && s->items.size() > 1 ? s->length(1) : 127;
}

bool yes(const Node &parent, std::string_view name) { // (hide yes), or the bare word of older files
    if (const Node *n = parent.find(name))
        return n->items.size() < 2 || n->word(1) == "yes";
    return std::any_of(parent.items.begin(), parent.items.end(),
                       [&](const Node &n) { return n.items.empty() && n.text == name; });
}

} // namespace

Symbol parse_symbol(const std::string &text) {
    std::size_t pos = 0;
    const Node file = parse(text, pos);
    const Node *root = file.find("symbol");
    if (!root)
        throw std::runtime_error("the file contains no symbol");

    Symbol s;
    if (const Node *n = root->find("pin_names")) {
        s.show_names = !yes(*n, "hide");
        if (const Node *o = n->find("offset"))
            s.name_offset = o->length(1);
    }
    if (const Node *n = root->find("pin_numbers"))
        s.show_numbers = !yes(*n, "hide");

    for (const Node &n : root->items) {
        if (n.text == "property" && n.items.size() > 2) {
            const Node *at = n.find("at");
            if (at && (n.word(1) == "Reference" || n.word(1) == "Value")) {
                Symbol::Field &f = n.word(1) == "Reference" ? s.reference : s.value;
                f.given = true;
                f.at = at->point();
                f.angle = at->items.size() > 3 ? std::stoi(at->word(3)) % 180 : 0;
                f.size = text_size(n);
                f.hidden = yes(n, "hide");
                if (const Node *e = n.find("effects")) {
                    f.hidden |= yes(*e, "hide");
                    if (const Node *j = e->find("justify"))
                        for (std::size_t i = 1; i < j->items.size(); ++i)
                            f.justify = j->word(i) == "left" ? -1 : j->word(i) == "right" ? 1 : f.justify;
                }
            }
        }
        if (n.text != "symbol" || n.items.empty())
            continue;
        const std::string &name = n.word(1); // NAME_unit_style
        const auto style = name.rfind('_');
        const auto unit_at = style == std::string::npos ? style : name.rfind('_', style - 1);
        if (unit_at == std::string::npos)
            throw std::runtime_error("symbol: bad unit name '" + name + "'");
        const int unit = std::stoi(name.substr(unit_at + 1));
        s.units = std::max(s.units, unit);

        for (const Node &g : n.items) {
            if (g.text == "pin" && g.items.size() > 3) {
                const Node *at = g.find("at"), *length = g.find("length"), *nm = g.find("name"), *no = g.find("number");
                if (!at || !length || !nm || !no)
                    throw std::runtime_error("symbol: incomplete pin");
                SymbolPin p{unit, at->point(), at->items.size() > 3 ? std::stoi(at->word(3)) : 0, length->length(1),
                            nm->word(1), no->word(1), g.word(2), yes(g, "hide")};
                p.name_size = text_size(*nm);
                if (p.name == "~")
                    p.name.clear();
                if (g.word(1) != "no_connect")
                    s.pins.push_back(std::move(p));
                continue;
            }
            Graphic o{Graphic::Line, unit, {}, 0, 0, Graphic::None, {}, 0};
            if (const Node *stroke = g.find("stroke"))
                if (const Node *w = stroke->find("width"))
                    o.width = std::max(-1, w->length(1));
            if (const Node *fill = g.find("fill"))
                if (const Node *t = fill->find("type"))
                    o.fill = t->word(1) == "outline"      ? Graphic::Outline
                             : t->word(1) == "background" ? Graphic::Background
                                                          : Graphic::None;
            if (g.text == "polyline" || g.text == "bezier") {
                const Node *pts = g.find("pts");
                for (std::size_t i = 1; pts && i < pts->items.size(); i++)
                    o.points.push_back(pts->items[i].point());
            } else if (g.text == "rectangle") {
                o.kind = Graphic::Rectangle;
                o.points = {g.find("start")->point(), g.find("end")->point()};
            } else if (g.text == "circle") {
                o.kind = Graphic::Circle;
                o.points = {g.find("center")->point()};
                o.radius = g.find("radius")->length(1);
            } else if (g.text == "arc") {
                o.kind = Graphic::Arc;
                o.points = {g.find("start")->point(), g.find("mid")->point(), g.find("end")->point()};
            } else if (g.text == "text") {
                o.kind = Graphic::Text;
                o.text = g.word(1);
                o.points = {g.find("at")->point()};
                o.size = text_size(g);
            } else {
                continue;
            }
            if (!o.points.empty())
                s.graphics.push_back(std::move(o));
        }
    }
    return s;
}

Symbol generate_symbol(const ModuleInfo &m) {
    constexpr int kPitch = 2 * kGrid, kLead = 2 * kGrid;
    std::vector<const PinInfo *> left, right, top, bottom;
    const bool chip = m.behavior.is_object() && m.behavior.value("subcircuit", false);
    const auto both = std::count_if(m.pins.begin(), m.pins.end(), [](const PinInfo &p) { return p.type == "bidir"; });
    const auto inputs = std::count_if(m.pins.begin(), m.pins.end(), [](const PinInfo &p) { return p.type == "in"; });
    const auto outputs = std::count_if(m.pins.begin(), m.pins.end(), [](const PinInfo &p) { return p.type == "out"; });
    // Subcircuits share pins of both directions between the sides.
    const auto half = (inputs + both + outputs + 1) / 2;
    const bool two_rows = m.size.starts_with("2x"); // a connector: odd pins on the left, even ones on the right
    for (const PinInfo &p : m.pins)
        (two_rows ? ((&p - m.pins.data()) % 2 == 0 ? left : right)
         : p.type == "in" || p.type == "sense" || (chip && p.type == "bidir" && static_cast<long>(left.size()) < half) ? left
         : p.type == "power"                          ? top
         : p.type == "ground"                         ? bottom
                                                      : right)
            .push_back(&p);
    std::size_t longest = 0;
    for (const PinInfo &p : m.pins)
        longest = std::max(longest, p.name.size());
    const int rows = static_cast<int>(std::max({left.size(), right.size(), std::size_t(1)}));
    // Half sizes, in steps of the pitch so that every pin is on the grid.
    // Of a fixed size for subcircuits, so that wires stay connected when a pin gets another name.
    const int half_width = kPitch * (chip ? 7 : is_connector(m) ? 1 : std::max<int>(2, static_cast<int>(longest * 100 / kPitch) + 1));
    const int height = kPitch * (rows + 1), above = height / 2 / kPitch * kPitch;

    Symbol s;
    s.show_names = !is_connector(m); // the names of its pins are their numbers
    s.graphics.push_back({Graphic::Rectangle, 0, {{-half_width, -above}, {half_width, height - above}}, 0, 25,
                          Graphic::Background, {}, 0});
    auto add = [&](const PinInfo &p, Point at, int angle) {
        s.pins.push_back({0, at, angle, kLead, p.name, p.number, "line", false});
    };
    for (std::size_t i = 0; i < left.size(); i++)
        add(*left[i], {-half_width - kLead, kPitch * (static_cast<int>(i) + 1) - above}, 0);
    for (std::size_t i = 0; i < right.size(); i++)
        add(*right[i], {half_width + kLead, kPitch * (static_cast<int>(i) + 1) - above}, 180);
    for (std::size_t i = 0; i < top.size(); i++)
        add(*top[i], {kPitch * (static_cast<int>(i) - (chip ? static_cast<int>(top.size() / 2) : 0)), -above - kLead}, 270);
    for (std::size_t i = 0; i < bottom.size(); i++)
        add(*bottom[i], {kPitch * (static_cast<int>(i) - (chip ? static_cast<int>(bottom.size() / 2) : 0)), height - above + kLead}, 90);
    return s;
}

Box Symbol::bounds(int unit) const {
    bool first = true;
    Box b;
    auto add = [&](Point p) {
        if (first)
            b = Box::around(p);
        first = false;
        b.include(p);
    };
    for (const Graphic &g : graphics)
        if (!g.unit || g.unit == unit)
            for (Point p : g.points) {
                add({p.x - g.radius, p.y - g.radius});
                add({p.x + g.radius, p.y + g.radius});
            }
    for (const SymbolPin &p : pins)
        if ((!p.unit || p.unit == unit) && !p.hidden)
            add(p.at);
    return b;
}

bool Symbol::is_power_unit(int unit, const ModuleInfo &m) const {
    bool any = false;
    for (const SymbolPin &p : pins) {
        if (p.unit != unit)
            continue;
        const int i = m.find_pin_number(p.number);
        if (i < 0 || (m.pins[i].type != "power" && m.pins[i].type != "ground"))
            return false;
        any = true;
    }
    return any && units > 1;
}

// ---------------------------------------------------------------- store

void SymbolStore::define(std::map<std::string, ModuleInfo> modules, std::map<std::string, Symbol> symbols) {
    own_ = std::move(modules);
    own_symbols_ = std::move(symbols);
}

const ModuleInfo *SymbolStore::module(const std::string &name) const {
    if (const auto own = own_.find(name); own != own_.end())
        return &own->second;
    auto it = lib_.modules().find(name);
    return it == lib_.modules().end() ? nullptr : &it->second;
}

Symbol compose_symbol(const Symbol &primitive, const Symbol *power, const ModuleInfo &m) {
    Symbol s = primitive;
    s.graphics.clear();
    s.pins.clear();
    s.units = 0;
    auto add = [&](const Symbol &from, const std::vector<std::string> &numbers, bool names) {
        const int unit = ++s.units;
        for (Graphic g : from.graphics) {
            g.unit = unit;
            s.graphics.push_back(std::move(g));
        }
        for (SymbolPin p : from.pins) {
            const int role = std::atoi(p.number.c_str());
            if (role < 1 || role > static_cast<int>(numbers.size()))
                throw std::runtime_error("unit " + std::to_string(unit) + " gives " + std::to_string(numbers.size()) +
                                         " pins, but the symbol has a pin for role " + p.number);
            p.unit = unit;
            p.number = numbers[static_cast<std::size_t>(role - 1)];
            if (names)
                if (const int i = m.find_pin_number(p.number); i >= 0)
                    p.name = m.pins[static_cast<std::size_t>(i)].name;
            s.pins.push_back(std::move(p));
        }
    };
    for (const std::vector<std::string> &u : m.symbol_units) {
        if (static_cast<int>(u.size()) != static_cast<int>(primitive.pins.size()))
            throw std::runtime_error("a unit gives " + std::to_string(u.size()) + " pins for a symbol with " +
                                     std::to_string(primitive.pins.size()));
        add(primitive, u, m.symbol_names);
    }
    if (power && !m.symbol_power.empty())
        add(*power, m.symbol_power, true);
    // Pins that connect to nothing and have no role are there but hidden, each at its own place in unit 1.
    int spare = 0;
    for (const PinInfo &p : m.pins)
        if (p.type == "nc" && std::none_of(s.pins.begin(), s.pins.end(),
                                           [&](const SymbolPin &q) { return q.number == p.number; }))
            s.pins.push_back({1, {0, 127 * spare++}, 0, 0, p.name, p.number, "line", true});
    return s;
}

const Symbol &SymbolStore::symbol(const std::string &name) const {
    if (const auto own = own_symbols_.find(name); own != own_symbols_.end())
        return own->second;
    const std::lock_guard hold(lock_);
    auto &slot = symbols_[name];
    if (slot)
        return *slot;
    const ModuleInfo *m = module(name);
    if (!m) {
        ModuleInfo unknown;
        slot = std::make_unique<Symbol>(generate_symbol(unknown));
        slot->graphics.push_back({Graphic::Text, 0, {{0, 0}}, 0, 0, Graphic::None, "?", 254});
        return *slot;
    }
    const auto file = m->symbol;
    if (std::ifstream f(file); f) {
        try {
            Symbol s = parse_symbol({std::istreambuf_iterator<char>(f), {}});
            if (!m->symbol_units.empty()) {
                std::optional<Symbol> power;
                if (std::ifstream g(m->power_symbol); g && !m->symbol_power.empty())
                    power = parse_symbol({std::istreambuf_iterator<char>(g), {}});
                s = compose_symbol(s, power ? &*power : nullptr, *m);
            }
            slot = std::make_unique<Symbol>(std::move(s));
            return *slot;
        } catch (const std::exception &e) {
            symbols_.erase(name);
            throw std::runtime_error(file.string() + ": " + e.what());
        }
    }
    slot = std::make_unique<Symbol>(generate_symbol(*m));
    return *slot;
}

} // namespace theseus
