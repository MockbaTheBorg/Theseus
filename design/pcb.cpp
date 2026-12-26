// SPDX-License-Identifier: AGPL-3.0-or-later
#include "pcb.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <fstream>
#include <numeric>
#include <stdexcept>

#include "copper.h"
#include "font.h"
#include "place.h"
#include "netlist.h"
#include "smooth.h"
#include "subcircuit.h"

namespace theseus {

using namespace copper;

namespace fs = std::filesystem;

// ---------------------------------------------------------------- parts

namespace {

Box turned(const Placement &p, const Box &b) {
    Box out = Box::around(p.apply({b.left, b.top}));
    out.include(p.apply({b.right, b.bottom}));
    return out;
}

std::string mm_text(int units) {
    char s[32];
    std::snprintf(s, sizeof s, "%.2f mm", units / 100.0);
    return s;
}

std::string where(Point p) {
    char s[64];
    std::snprintf(s, sizeof s, " at %.2f, %.2f mm", p.x / 100.0, p.y / 100.0);
    return s;
}

} // namespace

std::vector<PlacedPad> placed_pads(const Pcb &b, const SymbolStore &store) {
    std::vector<PlacedPad> out;
    for (int i = 0; i < static_cast<int>(b.parts.size()); i++) {
        const PcbPart &x = b.parts[static_cast<std::size_t>(i)];
        const ModuleInfo *m = store.module(x.module);
        if (!m)
            continue;
        const FootprintOption *option = m->footprint_option(x.footprint);
        for (const Pad &pad : footprint_of(*m, x.footprint).pads) {
            const bool across = x.place.rotation & 1;
            const bool front = pad.drill ? !b.single() : !x.place.mirror, back = pad.drill || x.place.mirror;
            out.push_back({i, &pad, x.place.apply(pad.at), across ? pad.height : pad.width,
                           across ? pad.width : pad.height, front, back, m->pin_at_pad(option, pad.number)});
        }
    }
    return out;
}

Box body_of(const PcbPart &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    return m ? turned(x.place, footprint_of(*m, x.footprint).body) : Box::around(x.place.at);
}

const Footprint &footprint_of(const PcbPart &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    if (!m)
        throw std::runtime_error("there is no module " + x.module);
    return footprint_of(*m, x.footprint);
}

void set_footprint(PcbPart &x, const SymbolStore &store, const std::string &footprint) {
    const Box was = body_of(x, store);
    x.footprint = footprint;
    const Box is = body_of(x, store);
    auto snap = [](int v) { return static_cast<int>(std::lround(v / 127.0)) * 127; };
    x.place.at.x += snap((was.left + was.right - is.left - is.right) / 2);
    x.place.at.y += snap((was.top + was.bottom - is.top - is.bottom) / 2);
}

// With one layer, surface mount parts sit on the back, where the copper is.
void suit_side(const Pcb &b, PcbPart &x, const SymbolStore &store) {
    if (const ModuleInfo *m = store.module(x.module); m && b.single() && is_smd(footprint_of(*m, x.footprint)) != x.place.mirror) {
        const Box was = body_of(x, store);
        x.place.mirror = !x.place.mirror;
        const Box is = body_of(x, store);
        x.place.at.x += (was.left + was.right - is.left - is.right) / 2 / 127 * 127;
    }
}

void set_layers(Pcb &b, const SymbolStore &store, int layers, bool jumpers) {
    if (layers != b.layers) {
        b.tracks.clear();
        b.vias.clear();
        b.zones.clear();
        const Rules usual;
        if (layers == 1 && b.rules.via_drill < 80)
            b.rules.via = 180, b.rules.via_drill = 80;
        else if (layers == 2 && b.rules.via == 180 && b.rules.via_drill == 80)
            b.rules.via = usual.via, b.rules.via_drill = usual.via_drill;
    }
    b.layers = layers;
    b.jumpers = jumpers;
    for (PcbPart &x : b.parts)
        suit_side(b, x, store);
}

void set_home_rules(Rules &r) {
    r.track = 50, r.clearance = 40, r.via = 180, r.via_drill = 80, r.edge = 100, r.ring = 40;
    for (NetClass &c : r.classes)
        c.track = std::max(c.track, r.track), c.clearance = std::max(c.clearance, r.clearance);
}

void set_factory_rules(Rules &r) {
    const std::vector<NetClass> classes = std::move(r.classes);
    r = {};
    r.classes = classes;
}

void prefer_packages(Pcb &b, const SymbolStore &store, bool smd) {
    b.smd = smd;
    for (PcbPart &x : b.parts)
        if (const ModuleInfo *m = store.module(x.module); m && m->footprints.size() > 1 && !is_bare(footprint_of(*m, x.footprint)))
            if (const std::string f = preferred_footprint(*m, smd); f != x.footprint)
                set_footprint(x, store, f), suit_side(b, x, store);
}

std::vector<std::pair<Point, Point>> silk_of(const PcbPart &x, const SymbolStore &store) {
    std::vector<std::pair<Point, Point>> out;
    if (const ModuleInfo *m = store.module(x.module))
        for (const auto &[a, b] : footprint_of(*m, x.footprint).silk)
            out.push_back({x.place.apply(a), x.place.apply(b)});
    return out;
}

std::vector<std::pair<Point, Point>> jumper_dashes(const Pcb &b, const Track &t) {
    constexpr double kDash = 60, kGap = 40;
    std::vector<std::pair<Point, Point>> out;
    const double dx = t.b.x - t.a.x, dy = t.b.y - t.a.y, length = std::hypot(dx, dy);
    const double end = b.rules.via / 2.0 + 30; // the ring, and a little more
    const double room = length - 2 * end;
    if (room < kDash)
        return out;
    const int n = int((room + kGap) / (kDash + kGap));
    const double first = end + (room - (n * kDash + (n - 1) * kGap)) / 2; // the same space left at both ends
    auto at = [&](double d) { return Point{int(std::lround(t.a.x + dx * d / length)), int(std::lround(t.a.y + dy * d / length))}; };
    for (int i = 0; i < n; i++) {
        const double d = first + i * (kDash + kGap);
        out.push_back({at(d), at(d + kDash)});
    }
    return out;
}

std::string value_of(const PcbPart &x) {
    for (const auto &[name, value] : x.params)
        if (!value.empty() && std::isdigit(static_cast<unsigned char>(value[0])))
            return value;
    return x.module;
}

std::string silk_name(const PcbPart &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    if (!m || x.ref.starts_with("#") || m->prefix == "SW" || m->name.starts_with("led") || is_connector(*m))
        return {};
    std::string out = is_subcircuit(x.module) ? m->title : m->name;
    for (const ParamInfo &p : m->params) // what tells it from others of its kind
        if (!p.series.empty() || p.unit == "Hz" || (m->pins.size() <= 3 && (p.unit == "F" || p.unit == "H" || p.unit == "\u03a9"))) {
            const auto it = x.params.find(p.name);
            out = it == x.params.end() ? p.value : it->second;
            if (double v = 0; parse_number(out, v) && v > 0) { // 4700 as 4.7K
                // No milli: the silkscreen has capitals only, and M is mega. 0.2 Hz stays 0.2.
                static const std::pair<double, const char *> kScales[] = {{1e9, "G"}, {1e6, "M"}, {1e3, "K"}, {1, ""},
                                                                          {1e-6, "U"}, {1e-9, "N"}, {1e-12, "P"}};
                const auto *scale = std::find_if(std::begin(kScales), std::end(kScales) - 1, [&](const auto &k) { return v >= k.first * 0.99999; });
                if (v >= 1e-3 && v < 1)
                    scale = &kScales[3];
                char s[32];
                std::snprintf(s, sizeof s, "%.5g%s", v / scale->first, scale->second);
                out = s;
            }
            break;
        }
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return std::toupper(c); });
    return out;
}

namespace {

// The name of a part inside its outline, clear of its pads and as big as fits; below the part where it does not fit.
PcbText name_text(const std::string &name, const Box &body, const std::vector<Box> &pads, Layer layer) {
    const int w = body.right - body.left, h = body.bottom - body.top;
    const Point middle{(body.left + body.right) / 2, (body.top + body.bottom) / 2};
    for (int size = 90; size >= 60; size -= 10)
        for (const int turn : {h > w ? 1 : 0, h > w ? 0 : 1}) {
            PcbText t{name, middle, size, turn, layer};
            const Box b = box_of(t);
            if (body.contains({b.left, b.top}) && body.contains({b.right, b.bottom}) &&
                std::none_of(pads.begin(), pads.end(), [&](const Box &p) {
                    return b.left < p.right && p.left < b.right && b.top < p.bottom && p.top < b.bottom;
                }))
                return t;
        }
    return {name, {middle.x, body.bottom + 60}, 70, 0, layer};
}

} // namespace

std::vector<SilkText> silk_texts(const Pcb &b, const SymbolStore &store) {
    std::vector<SilkText> out;
    std::vector<std::vector<Box>> pads(b.parts.size());
    if (b.names)
        for (const PlacedPad &p : placed_pads(b, store))
            pads[static_cast<std::size_t>(p.part)].push_back(pad_shape(p).area);
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        const PcbPart &x = b.parts[i];
        const Box body = body_of(x, store);
        const Layer layer = x.place.mirror ? Back : Front;
        const std::string ref = x.ref.starts_with("#") ? x.ref.substr(1) : x.ref;
        out.push_back({{ref, {(body.left + body.right) / 2, body.top - 90}, 100, 0, layer}, SilkText::Reference, i});
        if (const std::string name = b.names ? silk_name(x, store) : std::string(); !name.empty())
            out.push_back({name_text(name, body, pads[i], layer), SilkText::Name, i});
    }
    for (std::size_t i = 0; i < b.texts.size(); i++)
        out.push_back({b.texts[i], SilkText::Own, i});
    return out;
}

std::vector<std::pair<Point, Point>> strokes_of(const PcbText &t) {
    return text_strokes(t.text, {t.at, t.rotation, t.layer == Back}, t.size);
}

int pen_of(const PcbText &t) { return std::max(15, t.size / 8); }

Box box_of(const PcbText &t) {
    const int w = text_width(t.text, t.size) / 2 + pen_of(t), h = t.size / 2 + pen_of(t);
    return t.rotation & 1 ? Box{t.at.x - h, t.at.y - w, t.at.x + h, t.at.y + w} : Box{t.at.x - w, t.at.y - h, t.at.x + w, t.at.y + h};
}

Box Pcb::bounds(const SymbolStore &store) const {
    Box b = outline;
    for (const PcbPart &p : parts) {
        const Box x = body_of(p, store);
        b.include({x.left, x.top});
        b.include({x.right, x.bottom});
    }
    for (const Track &t : tracks) {
        b.include(t.a);
        b.include(t.b);
    }
    for (const Hole &h : holes) {
        const Box x = keepout_of(h);
        b.include({x.left, x.top});
        b.include({x.right, x.bottom});
    }
    return b;
}

// ---------------------------------------------------------------- from the sheet

namespace {

std::string name_of(const Part &p, const SymbolStore &store) {
    return is_supply_symbol(p.module) ? "#" + supply_net(p, store) : p.ref;
}

} // namespace

void follow_sheet(const Schematic &s, Pcb &b, const SymbolStore &store) {
    std::map<std::string, const Part *> sheet;
    for (const Part &p : s.parts)
        if (store.module(p.module))
            sheet.emplace(name_of(p, store), &p);
    for (PcbPart &q : b.parts) {
        const auto it = sheet.find(q.ref);
        const ModuleInfo *was = store.module(q.module);
        if (it == sheet.end() || !was)
            continue;
        const ModuleInfo &is = *store.module(it->second->module);
        if (q.module == it->second->module || footprint_of(*was, q.footprint).name == footprint_of(is, q.footprint).name) {
            q.module = it->second->module;
            q.params = it->second->params;
        }
    }
}

Pcb with_sheet(const Schematic &s, Pcb b, const SymbolStore &store) {
    follow_sheet(s, b, store);
    std::map<std::string, std::size_t> there;
    for (std::size_t i = 0; i < b.parts.size(); i++)
        there[b.parts[i].ref] = i;
    std::vector<PcbPart> fresh;
    std::set<std::string> seen;
    for (const Part &p : s.parts) {
        const ModuleInfo *m = store.module(p.module);
        const std::string name = name_of(p, store);
        if (!m || is_hardware(*m) || !on_boards(p, store) || !seen.insert(name).second)
            continue;
        if (there.contains(name))
            continue;
        PcbPart q = p;
        q.ref = name;
        q.unit = 1;
        q.place = {};
        q.footprint = b.smd ? preferred_footprint(*m, true) : std::string();
        suit_side(b, q, store);
        fresh.push_back(std::move(q));
    }
    if (fresh.empty())
        return b;
    // Shelves below the board, biggest parts first, on the grid of 1.27 mm.
    std::stable_sort(fresh.begin(), fresh.end(), [&](const PcbPart &x, const PcbPart &y) {
        const Box a = body_of(x, store), c = body_of(y, store);
        return (a.bottom - a.top) > (c.bottom - c.top);
    });
    int area = 0;
    for (const PcbPart &p : fresh) {
        const Box x = body_of(p, store);
        area += (x.right - x.left + 200) / 100 * ((x.bottom - x.top + 200) / 100);
    }
    const int width = std::max(b.outline.right - b.outline.left - 400,
                               static_cast<int>(std::sqrt(static_cast<double>(area)) * 140));
    const bool empty = b.parts.empty();
    const Box used = b.bounds(store);
    int x = b.outline.left + 300, y = (empty ? b.outline.top : used.bottom + 800) + 300, shelf = 0;
    auto snap = [](int v) { return (v + 126) / 127 * 127; };
    for (PcbPart &p : fresh) {
        p.place.at = {};
        const Box body = body_of(p, store);
        const int w = body.right - body.left, h = body.bottom - body.top;
        if (x + w > b.outline.left + 300 + width && x > b.outline.left + 300) {
            x = b.outline.left + 300;
            y += shelf + 200;
            shelf = 0;
        }
        p.place.at = {snap(x - body.left), snap(y - body.top)};
        x += w + 200;
        shelf = std::max(shelf, h);
        b.parts.push_back(std::move(p));
    }
    if (empty) {
        Box all = Box::around({b.outline.left, b.outline.top});
        for (const PcbPart &p : b.parts) {
            const Box q = body_of(p, store);
            all.include({q.right, q.bottom});
        }
        b.outline.right = snap(all.right + 300);
        b.outline.bottom = snap(all.bottom + 300);
    }
    return b;
}

Pcb pcb_from_sheet(const Schematic &s, const SymbolStore &store) {
    Pcb b;
    b.outline = {0, 0, 0, 0};
    b = with_sheet(s, b, store);
    // As big as arranging the parts needs.
    const Point room = room_for_parts(b, store);
    auto snap = [](int v) { return (v + 126) / 127 * 127; };
    b.outline.right = std::max(b.outline.right, b.outline.left + snap(room.x));
    b.outline.bottom = std::max(b.outline.bottom, b.outline.top + snap(room.y));
    return b;
}

// ---------------------------------------------------------------- copper

namespace {

struct Built {
    std::vector<PlacedPad> pads;
    std::vector<Copper> copper;
    std::vector<int> node; // of every piece of copper
    std::vector<Contact> contacts;
};

// Tells the builder about the parts and what their copper connects. Zones need the sheet.
Built build(NetBuilder &n, const Pcb &b, const SymbolStore &store, const Netlist *sheet = nullptr) {
    Built out;
    out.pads = placed_pads(b, store);
    out.copper = copper_of(b, out.pads);
    for (std::size_t i = 0; i < out.copper.size(); i++)
        out.node.push_back(n.node());
    near_pairs(out.copper, 0, [&](std::size_t i, std::size_t j, double g) {
        if (g <= 0)
            n.join(out.node[i], out.node[j]);
    });
    if (sheet && !b.zones.empty())
        for (const auto &group : zone_groups(b, out.pads, out.copper, intended_nets(b, store, *sheet)))
            for (std::size_t i : group)
                n.join(out.node[group.front()], out.node[i]);
    std::set<std::string> refs;
    std::map<std::pair<int, int>, int> legs; // several pads of one pin are joined inside the part
    for (std::size_t i = 0; i < out.pads.size(); i++) {
        const PlacedPad &p = out.pads[i];
        const PcbPart &x = b.parts[static_cast<std::size_t>(p.part)];
        if (p.pad == &footprint_of(*store.module(x.module), x.footprint).pads.front() && !refs.insert(x.ref).second)
            throw std::runtime_error(x.ref + " is used for two different parts");
        const ModuleInfo &m = n.add(x);
        const int node = out.node[i];
        if (is_supply_symbol(x.module)) {
            n.join(node, n.named(supply_net(x, store)));
            out.contacts.push_back({"#" + supply_net(x, store) + ".1", p.at, node});
            continue;
        }
        if (p.pin < 0)
            continue;
        // Every pin that the package bonds to this pad, as an adapter that ties several pins to one.
        const FootprintOption *option = m.footprint_option(x.footprint);
        std::vector<int> pins{p.pin};
        if (option && !option->numbers.empty())
            for (int k = 0; k < static_cast<int>(m.pins.size()); k++)
                if (k != p.pin && m.pad_of(option, k) == p.pad->number)
                    pins.push_back(k);
        // A supply pad holds the pins the package ties to it, such as an adapter that pulls an input high: they
        // take the supply, whatever the sheet joins them to, so the board need not connect them as the sheet does.
        auto supply = [&](int k) {
            const std::string &type = m.pins[static_cast<std::size_t>(k)].type;
            return type == "power" || type == "ground";
        };
        for (int k : pins) {
            if (const auto [it, is_new] = legs.try_emplace({p.part, k}, node); is_new)
                n.pin(x.ref, m.pins[static_cast<std::size_t>(k)], node);
            else
                n.wire(it->second, node);
            if (k == p.pin || !supply(p.pin) || supply(k))
                out.contacts.push_back({x.ref + "." + m.pins[static_cast<std::size_t>(k)].name, p.at, node});
        }
    }
    return out;
}

std::string describe(const Pcb &b, const Built &x, std::size_t i) {
    const Copper &c = x.copper[i];
    if (c.kind == 0) {
        const PlacedPad &p = x.pads[static_cast<std::size_t>(c.index)];
        return "pad " + b.parts[static_cast<std::size_t>(p.part)].ref + "." + p.pad->number;
    }
    return c.kind == 1 ? (b.single() && b.tracks[static_cast<std::size_t>(c.index)].layer == Front ? "a wire jumper"
                          : b.tracks[static_cast<std::size_t>(c.index)].layer == Front ? "a track on the front"
                                                                                       : "a track on the back")
                       : "a via";
}

} // namespace

Netlist extract_netlist(const Pcb &b, const SymbolStore &store, const Netlist *sheet) {
    NetBuilder n(store);
    build(n, b, store, sheet);
    return n.finish(sheet ? sheet->pin_nets : decltype(sheet->pin_nets){});
}

CopperNets copper_nets(const Pcb &b, const SymbolStore &store, const Netlist *sheet) {
    NetBuilder n(store);
    const Built x = build(n, b, store, sheet);
    n.finish(sheet ? sheet->pin_nets : decltype(sheet->pin_nets){});
    CopperNets out;
    out.pads.resize(x.pads.size());
    out.tracks.resize(b.tracks.size());
    out.vias.resize(b.vias.size());
    for (std::size_t i = 0; i < x.copper.size(); i++) {
        const Copper &c = x.copper[i];
        auto &list = c.kind == 0 ? out.pads : c.kind == 1 ? out.tracks : out.vias;
        list[static_cast<std::size_t>(c.index)] = n.net_of(x.node[i]);
    }
    return out;
}

Comparison compare(const Schematic &s, const Pcb &b, const SymbolStore &store) {
    NetBuilder n(store);
    const Netlist sheet = b.zones.empty() ? Netlist{} : extract_netlist(s, store);
    const Built x = build(n, b, store, b.zones.empty() ? nullptr : &sheet);
    std::vector<const Part *> parts;
    for (const PcbPart &p : b.parts)
        parts.push_back(&p);
    std::vector<std::pair<int, Point>> ends; // tracks and vias may end a missing connection
    for (std::size_t i = 0; i < x.copper.size(); i++) {
        const Copper &c = x.copper[i];
        if (c.kind == 1)
            for (Point p : {b.tracks[static_cast<std::size_t>(c.index)].a, b.tracks[static_cast<std::size_t>(c.index)].b})
                ends.push_back({x.node[i], p});
        if (c.kind == 2)
            ends.push_back({x.node[i], b.vias[static_cast<std::size_t>(c.index)].at});
    }
    Comparison out = compare_contacts(s, n, x.contacts, parts, ends, store,
                                      [](const ModuleInfo *) { return "is in the schematic but not on the board"; });
    // Pins that the chosen package leaves without a pad, while the sheet connects them.
    const Netlist wired = b.zones.empty() ? extract_netlist(s, store) : sheet;
    std::map<std::string, int> users;
    for (const auto &[pin, net] : wired.pin_nets)
        users[net]++;
    for (const PcbPart &q : b.parts) {
        const ModuleInfo *m = store.module(q.module);
        const FootprintOption *option = m ? m->footprint_option(q.footprint) : nullptr;
        if (!option || option->numbers.empty())
            continue;
        for (std::size_t i = 0; i < m->pins.size(); i++) {
            const auto net = wired.pin_nets.find({q.ref, m->pins[i].name});
            if (m->pad_of(option, static_cast<int>(i)).empty() && net != wired.pin_nets.end() && users[net->second] > 1)
                out.problems.push_back({q.ref, "pin " + m->pins[i].name + " is connected in the schematic, but has no pad in " +
                                                   footprint_of(*m, q.footprint).name});
        }
    }
    return out;
}

namespace {

// What stands in the way of a wire jumper: it goes straight between two holes, over the bare board.
void check_jumper(const Pcb &b, const SymbolStore &store, const Track &t, std::vector<Problem> &out) {
    if (!b.jumpers)
        out.push_back({"Jumper", "the board is to have no wire jumpers, but there is one" + where(t.a)});
    for (Point p : {t.a, t.b})
        if (std::none_of(b.vias.begin(), b.vias.end(), [&](const Via &v) { return v.at == p; }))
            out.push_back({"Jumper", "a wire jumper ends without a hole" + where(p)});
    const Shape wire = line_shape(t.a, t.b, t.width);
    for (const PcbPart &x : b.parts)
        if (!x.place.mirror && gap(wire, box_shape(body_of(x, store))) <= 0)
            out.push_back({"Jumper", "a wire jumper runs under " + (x.ref.starts_with("#") ? x.ref.substr(1) : x.ref) + where(t.a)});
}

} // namespace

std::vector<Problem> check_rules(const Pcb &b, const SymbolStore &store, const Netlist *sheet) {
    std::vector<Problem> out;
    const Rules &r = b.rules;
    NetBuilder n(store);
    Built x;
    CopperNets nets; // the nets of the sheet, for the net classes
    try {
        x = build(n, b, store);
        if (sheet && !r.classes.empty())
            nets = intended_nets(b, store, *sheet);
    } catch (const std::exception &e) {
        return {{"PCB", e.what()}};
    }
    auto net_of = [&](const Copper &c) {
        const auto &list = c.kind == 0 ? nets.pads : c.kind == 1 ? nets.tracks : nets.vias;
        return static_cast<std::size_t>(c.index) < list.size() ? list[static_cast<std::size_t>(c.index)] : std::string();
    };
    std::set<std::pair<int, int>> told; // one message for each two nodes
    near_pairs(x.copper, r.widest_clearance(), [&](std::size_t i, std::size_t j, double g) {
        const int a = n.find(x.node[i]), c = n.find(x.node[j]);
        const int want = r.clearance_between(net_of(x.copper[i]), net_of(x.copper[j]));
        if (a == c || g >= want || !told.insert({std::min(a, c), std::max(a, c)}).second)
            return;
        out.push_back({"Clearance", describe(b, x, i) + " and " + describe(b, x, j) + " are " +
                                        mm_text(static_cast<int>(std::max(0.0, g))) + " apart; the rules want " +
                                        mm_text(want) + where(x.copper[i].shape.a)});
    });
    for (std::size_t i = 0; i < b.tracks.size(); i++) {
        const Track &t = b.tracks[i];
        if (b.single() && t.layer == Front) {
            check_jumper(b, store, t, out);
            continue;
        }
        const std::string net = i < nets.tracks.size() ? nets.tracks[i] : std::string();
        if (t.width < r.track_of(net))
            out.push_back({"Track", "a track of " + mm_text(t.width) + " is narrower than " + mm_text(r.track_of(net)) +
                                        (r.class_of(net) ? " (" + r.class_of(net)->name + ", net " + net + ")" : "") + where(t.a)});
    }
    for (const Via &v : b.vias)
        if ((v.size - v.drill) / 2 < r.ring)
            out.push_back({"Via", "the ring of copper around the hole is too thin" + where(v.at)});
    // Holes for screws: their heads touch no copper and no part, and the holes stay on the board.
    const Box drilled{b.outline.left + r.edge, b.outline.top + r.edge, b.outline.right - r.edge, b.outline.bottom - r.edge};
    for (const Hole &h : b.holes) {
        const Shape head = hole_shape(h);
        const int d = (h.drill + 1) / 2;
        if (!drilled.contains({h.at.x - d, h.at.y - d}) || !drilled.contains({h.at.x + d, h.at.y + d}))
            out.push_back({"Hole", "a hole for a screw is not on the board, or closer than " + mm_text(r.edge) +
                                       " to its edge" + where(h.at)});
        for (std::size_t i = 0; i < x.copper.size(); i++)
            if (const int want = r.clearance_of(net_of(x.copper[i])); gap(head, x.copper[i].shape) < want)
                out.push_back({"Hole", describe(b, x, i) + " is closer than " + mm_text(want) + " to the head of the screw" +
                                           where(h.at)});
        for (const PcbPart &part : b.parts)
            if (gap(head, box_shape(body_of(part, store))) < 0)
                out.push_back({part.ref, "lies over a hole for a screw" + where(h.at)});
    }
    const Box inside{b.outline.left + r.edge, b.outline.top + r.edge, b.outline.right - r.edge, b.outline.bottom - r.edge};
    for (std::size_t i = 0; i < x.copper.size(); i++) {
        const Box &a = x.copper[i].shape.area;
        if (!inside.contains({a.left, a.top}) || !inside.contains({a.right, a.bottom}))
            out.push_back({"Edge", describe(b, x, i) + " is not on the board, or closer than " + mm_text(r.edge) +
                                       " to its edge" + where(x.copper[i].shape.a)});
    }
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        const ModuleInfo *m = store.module(b.parts[i].module);
        if (m && footprint_of(*m, b.parts[i].footprint).guessed)
            out.push_back({b.parts[i].ref, "Theseus does not know the footprint " + footprint_of(*m, b.parts[i].footprint).name +
                                               ": it is drawn as a row of pins, check it"});
        if (m && b.single() && !b.parts[i].place.mirror && is_smd(footprint_of(*m, b.parts[i].footprint)))
            out.push_back({b.parts[i].ref, "is a surface mount part on the front, where the board has no copper: mirror it"});
        const Box a = body_of(b.parts[i], store);
        for (std::size_t j = i + 1; j < b.parts.size(); j++) {
            const Box c = body_of(b.parts[j], store);
            if (b.parts[i].place.mirror == b.parts[j].place.mirror && a.left < c.right && c.left < a.right &&
                a.top < c.bottom && c.top < a.bottom)
                out.push_back({b.parts[i].ref, "lies over " + b.parts[j].ref});
        }
    }
    return out;
}

// ---------------------------------------------------------------- files for the factory

namespace {

// Gerber X2 in millimetres with six decimals, y upwards.
class Gerber {
  public:
    explicit Gerber(const std::string &function) {
        head_ = "G04 Made by Theseus*\n%TF.GenerationSoftware,Theseus,Theseus*%\n%TF.FileFunction," + function +
                "*%\n%FSLAX46Y46*%\n%MOMM*%\n%LPD*%\n";
    }
    void flash(Pad::Shape shape, int w, int h, Point at) {
        select(shape == Pad::Round && w != h ? Pad::Oval : shape, w, h);
        body_ += xy(at) + "D03*\n";
    }
    void line(Point a, Point b, int width) {
        select(Pad::Round, width, width);
        body_ += xy(a) + "D02*\n" + xy(b) + "D01*\n";
    }
    void arc(const Bend &x, int width) {
        select(Pad::Round, width, width);
        auto off = [](double v) { return std::to_string(std::llround(v * 10000)); };
        body_ += xy(x.from) + "D02*\nG75*\n" + (x.clockwise ? "G02*\n" : "G03*\n");
        const std::string end = xy(x.to);
        body_ += end + "I" + off(x.centre.first - x.from.x) + "J" + off(x.from.y - x.centre.second) + "D01*\nG01*\n";
    }
    void area(const std::vector<Point> &p) {
        body_ += "G36*\n" + xy(p.front()) + "D02*\n";
        for (std::size_t i = 1; i <= p.size(); i++)
            body_ += xy(p[i % p.size()]) + "D01*\n";
        body_ += "G37*\n";
    }
    // Strokes of a zone: dark ones add copper, clear ones take away what is drawn before them.
    void stroke(const Stroke &s) {
        if (s.dark != dark_)
            body_ += (dark_ = s.dark) ? "%LPD*%\n" : "%LPC*%\n";
        if (s.box) {
            const Box &x = s.area;
            body_ += "G36*\n" + xy({x.left, x.top}) + "D02*\n" + xy({x.right, x.top}) + "D01*\n" + xy({x.right, x.bottom}) +
                     "D01*\n" + xy({x.left, x.bottom}) + "D01*\n" + xy({x.left, x.top}) + "D01*\nG37*\n";
        } else if (s.a == s.b) {
            flash(Pad::Round, s.width, s.width, s.a);
        } else {
            line(s.a, s.b, s.width);
        }
    }
    void dark() {
        if (!dark_)
            body_ += "%LPD*%\n", dark_ = true;
    }
    void save(const fs::path &file) const {
        std::ofstream f(file, std::ios::binary);
        f << head_;
        for (const auto &[key, code] : codes_) {
            const auto &[shape, w, h] = key;
            char s[96];
            if (shape == Pad::Round)
                std::snprintf(s, sizeof s, "%%ADD%dC,%.3f*%%\n", code, w / 100.0);
            else
                std::snprintf(s, sizeof s, "%%ADD%d%c,%.3fX%.3f*%%\n", code, shape == Pad::Rect ? 'R' : 'O', w / 100.0, h / 100.0);
            f << s;
        }
        f << "G01*\n" << body_ << "M02*\n";
        if (!f)
            throw std::runtime_error("cannot write '" + file.string() + "'");
    }

  private:
    static std::string xy(Point p) {
        return "X" + std::to_string(static_cast<long long>(p.x) * 10000) + "Y" + std::to_string(-static_cast<long long>(p.y) * 10000);
    }
    void select(Pad::Shape shape, int w, int h) {
        const auto [it, is_new] = codes_.try_emplace({shape, w, h}, 10 + static_cast<int>(codes_.size()));
        if (it->second != current_)
            body_ += "D" + std::to_string(current_ = it->second) + "*\n";
    }
    std::string head_, body_;
    std::map<std::tuple<Pad::Shape, int, int>, int> codes_;
    int current_ = 0;
    bool dark_ = true;
};

} // namespace

std::vector<std::string> write_fabrication(const Pcb &b, const SymbolStore &store, const fs::path &folder,
                                           const std::string &name, const Netlist *sheet) {
    constexpr int kMask = 5, kSilk = 15, kEdge = 10; // the solder mask leaves 0.05 mm around pads
    fs::create_directories(folder);
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    const Smooth smooth = sheet ? smoothed(b, pads, intended_nets(b, store, *sheet)) : Smooth{b.tracks, {}, {}};
    const std::vector<ZoneFill> zones = sheet ? fill_zones(b, store, *sheet) : std::vector<ZoneFill>{};
    std::vector<std::string> files;
    auto save = [&](const Gerber &g, const std::string &suffix) {
        files.push_back(name + "-" + suffix);
        g.save(folder / files.back());
    };
    for (const Layer side : {Front, Back}) {
        const bool front = side == Front;
        Gerber cu(front ? "Copper,L1,Top" : b.single() ? "Copper,L1,Bot" : "Copper,L2,Bot"), mask(front ? "Soldermask,Top" : "Soldermask,Bot");
        Gerber silk(front ? "Legend,Top" : "Legend,Bot"), paste(front ? "Paste,Top" : "Paste,Bot");
        if (sheet)
            for (const ZoneFill &z : zones)
                if (z.layer == side)
                    for (const Stroke &s : z.strokes)
                        cu.stroke(s);
        cu.dark();
        for (const PlacedPad &p : pads)
            if (front ? p.front : p.back) {
                cu.flash(p.pad->shape, p.width, p.height, p.at);
                mask.flash(p.pad->shape, p.width + 2 * kMask, p.height + 2 * kMask, p.at);
                if (!p.pad->drill && !p.pad->bare) // solder paste for the pads of surface mount parts
                    paste.flash(p.pad->shape, p.width, p.height, p.at);
            }
        for (const Track &t : smooth.tracks)
            if (t.layer == side)
                cu.line(t.a, t.b, t.width);
        for (const Bend &x : smooth.bends)
            if (b.tracks[x.track].layer == side)
                cu.arc(x, b.tracks[x.track].width);
        for (const Drop &x : smooth.drops)
            if (x.layer == side)
                cu.area(x.outline);
        for (const Hole &h : b.holes) // no copper, and no mask in the hole
            mask.flash(Pad::Round, h.drill + 2 * kMask, h.drill + 2 * kMask, h.at);
        for (const Via &v : b.vias) // covered by the mask
            cu.flash(Pad::Round, v.size, v.size, v.at);
        if (b.single()) {
            for (const Via &v : b.vias) // the wires are soldered to them
                mask.flash(Pad::Round, v.size + 2 * kMask, v.size + 2 * kMask, v.at);
            for (const Track &t : b.tracks)
                if (front && t.layer == Front)
                    for (const auto &[a, c] : jumper_dashes(b, t))
                        silk.line(a, c, kSilk);
        }
        for (const PcbPart &p : b.parts)
            if (p.place.mirror != front)
                for (const auto &[a, c] : silk_of(p, store))
                    silk.line(a, c, kSilk);
        for (const SilkText &t : silk_texts(b, store))
            if (t.layer == side)
                for (const auto &[a, c] : strokes_of(t))
                    silk.line(a, c, pen_of(t));
        save(silk, front ? "F_Silkscreen.gbr" : "B_Silkscreen.gbr");
        if (front && b.single())
            continue;
        save(cu, front ? "F_Cu.gbr" : "B_Cu.gbr");
        save(mask, front ? "F_Mask.gbr" : "B_Mask.gbr");
        save(paste, front ? "F_Paste.gbr" : "B_Paste.gbr");
    }
    Gerber edge("Profile,NP");
    const Box &o = b.outline;
    const Point corner[4] = {{o.left, o.top}, {o.right, o.top}, {o.right, o.bottom}, {o.left, o.bottom}};
    for (int i = 0; i < 4; i++)
        edge.line(corner[i], corner[(i + 1) % 4], kEdge);
    save(edge, "Edge_Cuts.gbr");

    // Excellon, in millimetres: the plated holes, and those for screws in a file of their own.
    char s[96];
    auto drill_file = [&](const std::string &file, const std::map<int, std::vector<Point>> &holes) {
        files.push_back(file);
        std::ofstream f(folder / files.back(), std::ios::binary);
        f << "M48\n; Made by Theseus\nFMAT,2\nMETRIC\n";
        int tool = 1;
        for (const auto &[drill, list] : holes) {
            std::snprintf(s, sizeof s, "T%dC%.3f\n", tool++, drill / 100.0);
            f << s;
        }
        f << "%\nG90\nG05\n";
        tool = 1;
        for (const auto &[drill, list] : holes) {
            f << "T" << tool++ << "\n";
            for (Point p : list) {
                std::snprintf(s, sizeof s, "X%.3fY%.3f\n", p.x / 100.0, -p.y / 100.0);
                f << s;
            }
        }
        f << "M30\n";
        if (!f)
            throw std::runtime_error("cannot write '" + (folder / files.back()).string() + "'");
    };
    std::map<int, std::vector<Point>> plated, bare;
    for (const PlacedPad &p : pads)
        if (p.pad->drill)
            plated[p.pad->drill].push_back(p.at);
    for (const Via &v : b.vias)
        plated[v.drill].push_back(v.at);
    drill_file(name + ".drl", plated);
    for (const Hole &h : b.holes)
        bare[h.drill].push_back(h.at);
    if (!bare.empty())
        drill_file(name + "-NPTH.drl", bare);

    // Where the machine puts each part: the middle of its pads, its turn counterclockwise and its side, as KiCad
    // writes them, with y upwards.
    files.push_back(name + "-positions.csv");
    std::ofstream pos(folder / files.back(), std::ios::binary);
    pos << "Ref,Val,Package,PosX,PosY,Rot,Side\n";
    auto quoted = [](std::string v) {
        for (std::size_t i = 0; (i = v.find('"', i)) != std::string::npos; i += 2)
            v.insert(i, 1, '"');
        return '"' + v + '"';
    };
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        const PcbPart &x = b.parts[i];
        const ModuleInfo *m = store.module(x.module);
        if (!m || x.ref.starts_with("#") || is_bare(footprint_of(*m, x.footprint)))
            continue;
        Box around{INT_MAX, INT_MAX, INT_MIN, INT_MIN};
        for (const PlacedPad &p : pads)
            if (p.part == static_cast<int>(i))
                around = {std::min(around.left, p.at.x), std::min(around.top, p.at.y), std::max(around.right, p.at.x),
                          std::max(around.bottom, p.at.y)};
        if (around.left > around.right)
            continue;
        std::snprintf(s, sizeof s, ",%.4f,%.4f,%d,%s\n", (around.left + around.right) / 200.0,
                      -(around.top + around.bottom) / 200.0, 90 * (x.place.rotation & 3), x.place.mirror ? "bottom" : "top");
        pos << quoted(x.ref) << ',' << quoted(value_of(x)) << ',' << quoted(footprint_of(*m, x.footprint).name) << s;
    }
    if (!pos)
        throw std::runtime_error("cannot write '" + (folder / files.back()).string() + "'");
    return files;
}

} // namespace theseus
