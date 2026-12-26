// SPDX-License-Identifier: AGPL-3.0-or-later
#include "project.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>
#include <stdexcept>

namespace theseus {

using json = theseus::Json;
namespace fs = std::filesystem;

// ---------------------------------------------------------------- files

namespace {

json point(Point p) { return json::array({p.x, p.y}); }
int coordinate(const json &j) { // a hundred metres are enough, and leave room to calculate
    const double v = j.get<double>();
    if (!(v >= -1e7 && v <= 1e7))
        throw std::runtime_error("a position is out of range");
    return static_cast<int>(v);
}
Point point(const json &j) { return {coordinate(j.at(0)), coordinate(j.at(1))}; }

Board read_board(const json &o) {
    Board b;
    b.at = point(o.at("at"));
    const json split = o.value("split", json(false));
    b.split = split == true || split == "first";
    b.split_second = split == true || split == "second";
    b.columns = o.value("columns", Board::kColumns);
    b.first = o.value("first", true);
    b.strips = o.value("strips", true);
    b.second = o.value("second", true);
    b.split = b.split && b.first;
    b.split_second = b.split_second && b.second;
    b.vertical = o.value("vertical", false);
    b.group = std::max(0, o.value("group", 0));
    const bool mini = b.columns == Board::kMini && b.strips && !b.first && !b.second;
    if ((b.columns != Board::kColumns && b.columns != Board::kShort && !mini) || (!b.strips && (!b.first || b.second)))
        throw std::runtime_error("there is no such board");
    return b;
}

Pcb read_pcb(const json &j) {
    Pcb b;
    const json &o = j.at("outline");
    b.outline = {coordinate(o.at(0)), coordinate(o.at(1)), coordinate(o.at(2)), coordinate(o.at(3))};
    if (b.outline.right <= b.outline.left || b.outline.bottom <= b.outline.top)
        throw std::runtime_error("the board has no area");
    const json rules = j.value("rules", json::object());
    Rules &r = b.rules;
    for (auto [key, value] : {std::pair{"track", &r.track}, {"clearance", &r.clearance}, {"via", &r.via},
                              {"via_drill", &r.via_drill}, {"edge", &r.edge}, {"ring", &r.ring}})
        *value = std::clamp(rules.value(key, *value), 1, 10000);
    for (const json &c : rules.value("classes", json::array())) { // name, track, clearance, nets
        NetClass &k = r.classes.emplace_back();
        k.name = c.at("name");
        k.track = std::clamp(c.value("track", r.track), 1, 10000);
        k.clearance = std::clamp(c.value("clearance", r.clearance), 1, 10000);
        k.nets = c.value("nets", std::vector<std::string>());
    }
    for (const json &q : j.value("parts", json::array())) {
        PcbPart &p = b.parts.emplace_back();
        p.ref = q.at("ref");
        p.module = q.at("module");
        p.place = {point(q.at("at")), q.value("rotation", 0) & 3, q.value("back", false)};
        p.params = q.value("params", std::map<std::string, std::string>());
        p.footprint = q.value("footprint", "");
        p.locked = q.value("locked", false);
    }
    b.smd = j.value("smd", false);
    b.layers = j.value("layers", 2) == 1 ? 1 : 2;
    b.jumpers = j.value("jumpers", true);
    b.names = j.value("names", true);
    b.rounded = j.value("rounded", false);
    b.teardrops = j.value("teardrops", false);
    b.route_seconds = std::clamp(j.value("route_seconds", 60), 1, 3600);
    for (const json &q : j.value("tracks", json::array())) // x1, y1, x2, y2, width, and "back"
        b.tracks.push_back({{coordinate(q.at(0)), coordinate(q.at(1))}, {coordinate(q.at(2)), coordinate(q.at(3))},
                            std::clamp(q.at(4).get<int>(), 1, 10000), q.size() > 5 && q[5] == "back" ? Back : Front});
    for (const json &q : j.value("vias", json::array())) // x, y, size, drill
        b.vias.push_back({point(q), std::clamp(q.at(2).get<int>(), 1, 10000), std::clamp(q.at(3).get<int>(), 1, 10000)});
    for (const json &q : j.value("holes", json::array())) { // for screws: x, y, drill, clear
        const int drill = std::clamp(q.at(2).get<int>(), 1, 10000);
        b.holes.push_back({point(q), drill, std::clamp(q.at(3).get<int>(), drill, 20000)});
    }
    for (const json &q : j.value("texts", json::array())) // on the silkscreen
        b.texts.push_back({q.at("text").get<std::string>(), point(q.at("at")), std::clamp(q.value("size", 120), 20, 2000),
                           q.value("rotation", 0) & 3, q.value("side", "front") == "back" ? Back : Front});
    for (const json &q : j.value("zones", json::array())) // a copper plane: net, and "front" or "back"
        b.zones.push_back({q.at("net").get<std::string>(), q.value("side", "back") == "front" ? Front : Back});
    return b;
}

Schematic read_sheet(const json &j) {
    Schematic s;
    for (const json &o : j.value("parts", json::array())) {
        Part &q = s.parts.emplace_back();
        q.ref = o.at("ref");
        q.module = o.at("module");
        q.unit = o.value("unit", 1);
        q.place = {point(o.at("at")), o.value("rotation", 0) & 3, o.value("mirror", false)};
        q.params = o.value("params", std::map<std::string, std::string>());
    }
    for (const json &o : j.value("wires", json::array()))
        s.wires.push_back({{coordinate(o.at(0)), coordinate(o.at(1))}, {coordinate(o.at(2)), coordinate(o.at(3))}});
    for (const json &o : j.value("labels", json::array()))
        s.labels.push_back({o.at("text"), point(o.at("at")), o.value("rotation", 0) & 3});
    for (const json &o : j.value("notes", json::array()))
        s.notes.push_back({o.at("text"), point(o.at("at")), o.value("size", 127)});
    for (const json &o : j.value("no_connects", json::array()))
        s.no_connects.push_back(point(o));
    for (const json &o : j.value("plots", json::array()))
        s.plots.push_back(plot_from_json(o));
    return s;
}

} // namespace

void Project::load(const fs::path &path) {
    const json j = read_json(path);
    Project p;
    try {
        if (j.at("theseus").get<int>() != 1)
            throw std::runtime_error("made by a newer version of Theseus");
        const std::string design = j.value("design", "schematic");
        if (design != "schematic" && design != "protoboard")
            throw std::runtime_error("unknown kind of design '" + design + "'");
        p.has_sheet = design == "schematic";
        p.has_board = !p.has_sheet || j.contains("boards");
        p.file = fs::absolute(path);
        p.name = j.value("name", path.stem().string());
        p.corner = j.value("corner", "typ");
        p.strict = j.value("strict", false);
        p.speed = std::max(j.value("speed", 1.0), 0.0);
        for (const json &o : j.value("builds", json::array()))
            p.builds.push_back({o.at("source"), o.at("output"), o.value("tool", "command"), o.value("command", "")});
        for (const json &o : j.value("panel", json::array())) {
            PanelItem &i = p.panel.emplace_back();
            i.ref = o.at("ref");
            i.name = o.value("name", "");
            i.look = o.value("look", "");
            i.colour = o.value("colour", "");
            i.key = o.value("key", "");
            i.placed = o.contains("at");
            if (i.placed)
                i.at = point(o["at"]);
            i.scale = std::clamp(o.value("scale", 1.0), 0.4, 4.0);
            i.hidden = o.value("hidden", false);
        }
        for (const json &o : j.value("presets", json::array()))
            p.presets.push_back({o.at("name"), o.at("positions")});
        auto address = [](const json &v) { return std::stoull(v.get<std::string>(), nullptr, 16); };
        for (const json &o : j.value("debugging", json::array())) {
            Debugging &d = p.debugging[o.at("chip").get<std::string>()];
            for (const json &b : o.value("breakpoints", json::array()))
                d.breakpoints.push_back(address(b));
            for (const json &w : o.value("watches", json::array()))
                d.watches.push_back({w.at("space"), address(w.at("first")), address(w.value("last", w.at("first"))),
                                     w.value("read", false), w.value("write", true)});
            for (const json &w : o.value("watched", json::array()))
                d.watched.push_back({w.at("memory"), address(w.at("at")), std::clamp(w.value("count", 1), 1, 64)});
        }
        p.schematic = read_sheet(j);
        const json insides = j.value("subcircuits", json::object());
        for (const auto &[key, o] : insides.items()) {
            Inside &x = p.insides[key];
            x.base = o.value("base", "");
            x.title = o.value("title", key);
            x.footprint = o.value("footprint", "");
            for (const json &q : o.at("pins"))
                x.pins.push_back({q.at(1), q.at(0), q.at(2)});
            if (const std::string why = pins_problem(x.pins); !why.empty())
                throw std::runtime_error("subcircuit " + key + ": " + why);
            x.sheet = read_sheet(o);
        }
        for (const json &o : j.value("boards", json::array()))
            p.board.boards.push_back(read_board(o));
        for (const json &o : j.value("board_parts", json::array())) {
            BoardPart &q = p.board.parts.emplace_back();
            q.ref = o.at("ref");
            q.module = o.at("module");
            q.place = {point(o.at("at")), o.value("rotation", 0) & 3, o.value("mirror", false)};
            q.second = o.contains("second") ? point(o["second"]) : q.place.at;
            q.params = o.value("params", std::map<std::string, std::string>());
        }
        for (const json &o : j.value("board_wires", json::array())) {
            BoardWire &w = p.board.wires.emplace_back();
            for (const json &x : o.at("points"))
                w.points.push_back(point(x));
            if (w.points.size() < 2)
                throw std::runtime_error("a wire of the board has no end");
            w.flat = o.value("flat", false);
            w.colour = o.value("colour", "green");
        }
        for (const json &o : j.value("board_notes", json::array()))
            p.board.notes.push_back({o.at("text"), point(o.at("at")), o.value("size", 127)});
        if (j.contains("pcb")) {
            if (!p.has_sheet)
                throw std::runtime_error("a printed circuit board is made from a schematic");
            p.pcb = read_pcb(j.at("pcb"));
            p.has_pcb = true;
        }
    } catch (const std::exception &e) {
        throw std::runtime_error(path.string() + ": " + e.what());
    }
    *this = std::move(p);
}

void Project::save() const {
    // One item per line, so that version control shows useful differences.
    std::string out = "{\n  \"theseus\": 1,\n  \"design\": " + json(has_sheet ? "schematic" : "protoboard").dump() +
                      ",\n  \"name\": " + json(name).dump() +
                      ",\n  \"corner\": " + json(corner).dump() + ",\n  \"strict\": " + (strict ? "true" : "false") +
                      (speed == 1 ? "" : ",\n  \"speed\": " + json(speed).dump());
    std::string indent = "  ";
    auto list = [&](const char *key, const std::vector<json> &items) {
        out += ",\n" + indent + "\"" + std::string(key) + "\": [";
        for (std::size_t i = 0; i < items.size(); i++)
            out += (i ? ",\n  " : "\n  ") + indent + items[i].dump();
        out += items.empty() ? "]" : "\n" + indent + "]";
    };
    auto part = [](const Part &p) {
        json o{{"ref", p.ref}, {"module", p.module}, {"at", point(p.place.at)}};
        if (p.unit != 1)
            o["unit"] = p.unit;
        if (p.place.rotation)
            o["rotation"] = p.place.rotation;
        if (p.place.mirror)
            o["mirror"] = true;
        if (!p.params.empty())
            o["params"] = p.params;
        return o;
    };
    std::vector<json> items;
    if (!builds.empty()) {
        for (const Build &b : builds) {
            json o{{"source", b.source}, {"output", b.output}, {"tool", b.tool}};
            if (b.tool == "command")
                o["command"] = b.command;
            items.push_back(o);
        }
        list("builds", items);
    }
    if (!panel.empty()) {
        items.clear();
        for (const PanelItem &i : panel) {
            json o{{"ref", i.ref}};
            if (!i.name.empty())
                o["name"] = i.name;
            if (!i.look.empty())
                o["look"] = i.look;
            if (!i.colour.empty())
                o["colour"] = i.colour;
            if (!i.key.empty())
                o["key"] = i.key;
            if (i.placed)
                o["at"] = point(i.at);
            if (i.scale != 1)
                o["scale"] = i.scale;
            if (i.hidden)
                o["hidden"] = true;
            items.push_back(std::move(o));
        }
        list("panel", items);
    }
    if (!presets.empty()) {
        items.clear();
        for (const Preset &x : presets)
            items.push_back({{"name", x.name}, {"positions", x.positions}});
        list("presets", items);
    }
    if (std::any_of(debugging.begin(), debugging.end(), [](const auto &d) { return d.second != Debugging{}; })) {
        items.clear();
        auto hex = [](std::uint64_t a) {
            char text[24];
            std::snprintf(text, sizeof text, "%04llX", static_cast<unsigned long long>(a));
            return std::string(text);
        };
        for (const auto &[chip, d] : debugging) {
            if (d == Debugging{})
                continue;
            json o{{"chip", chip}};
            if (!d.breakpoints.empty()) {
                o["breakpoints"] = json::array();
                for (std::uint64_t b : d.breakpoints)
                    o["breakpoints"].push_back(hex(b));
            }
            for (const Watch &w : d.watches) {
                json x{{"space", w.space}, {"first", hex(w.first)}};
                if (w.last != w.first)
                    x["last"] = hex(w.last);
                x["read"] = w.read;
                x["write"] = w.write;
                o["watches"].push_back(x);
            }
            for (const Watched &w : d.watched) {
                json x{{"memory", w.memory}, {"at", hex(w.address)}};
                if (w.count != 1)
                    x["count"] = w.count;
                o["watched"].push_back(x);
            }
            items.push_back(std::move(o));
        }
        list("debugging", items);
    }
    auto write_sheet = [&](const Schematic &s) {
        items.clear();
        for (const Part &p : s.parts)
            items.push_back(part(p));
        list("parts", items);
        items.clear();
        for (const Wire &w : s.wires)
            items.push_back(json::array({w.a.x, w.a.y, w.b.x, w.b.y}));
        list("wires", items);
        items.clear();
        for (const Label &l : s.labels) {
            json o{{"text", l.text}, {"at", point(l.at)}};
            if (l.rotation)
                o["rotation"] = l.rotation;
            items.push_back(std::move(o));
        }
        list("labels", items);
        items.clear();
        for (const Note &n : s.notes)
            items.push_back({{"text", n.text}, {"at", point(n.at)}, {"size", n.size}});
        list("notes", items);
        items.clear();
        for (Point p : s.no_connects)
            items.push_back(point(p));
        list("no_connects", items);
        items.clear();
        for (const Plot &p : s.plots)
            items.push_back(plot_json(p));
        list("plots", items);
    };
    write_sheet(schematic);
    if (has_board) {
        items.clear();
        for (const Board &b : board.boards) {
            json o{{"at", point(b.at)}};
            const bool both = b.strips && b.second && b.first;
            if (b.split && (b.split_second || !both))
                o["split"] = true;
            else if (b.split || b.split_second)
                o["split"] = b.split ? "first" : "second";
            if (b.columns != Board::kColumns)
                o["columns"] = b.columns;
            for (const auto &[key, there] : {std::pair("first", b.first), std::pair("strips", b.strips), std::pair("second", b.second)})
                if (!there)
                    o[key] = false;
            if (b.vertical)
                o["vertical"] = true;
            if (b.group)
                o["group"] = b.group;
            items.push_back(std::move(o));
        }
        list("boards", items);
        items.clear();
        for (const BoardPart &p : board.parts) {
            json o = part(p);
            if (p.second != p.place.at)
                o["second"] = point(p.second);
            items.push_back(std::move(o));
        }
        list("board_parts", items);
        items.clear();
        for (const BoardWire &w : board.wires) {
            json points = json::array();
            for (Point p : w.points)
                points.push_back(point(p));
            json o{{"points", std::move(points)}, {"colour", w.colour}};
            if (w.flat)
                o["flat"] = true;
            items.push_back(std::move(o));
        }
        list("board_wires", items);
        items.clear();
        for (const Note &n : board.notes)
            items.push_back({{"text", n.text}, {"at", point(n.at)}, {"size", n.size}});
        list("board_notes", items);
    }
    if (has_pcb) {
        const Rules &r = pcb.rules, d;
        const Box &o = pcb.outline;
        out += ",\n  \"pcb\": {\n    \"outline\": " + json::array({o.left, o.top, o.right, o.bottom}).dump();
        json rules = json::object();
        for (auto [key, value, standard] : {std::tuple{"track", r.track, d.track}, {"clearance", r.clearance, d.clearance},
                                            {"via", r.via, d.via}, {"via_drill", r.via_drill, d.via_drill},
                                            {"edge", r.edge, d.edge}, {"ring", r.ring, d.ring}})
            if (value != standard)
                rules[key] = value;
        for (const NetClass &c : r.classes)
            rules["classes"].push_back({{"name", c.name}, {"track", c.track}, {"clearance", c.clearance}, {"nets", c.nets}});
        if (!rules.empty())
            out += ",\n    \"rules\": " + rules.dump();
        if (pcb.smd)
            out += ",\n    \"smd\": true";
        if (pcb.single())
            out += ",\n    \"layers\": 1";
        if (!pcb.jumpers)
            out += ",\n    \"jumpers\": false";
        if (pcb.rounded)
            out += ",\n    \"rounded\": true";
        if (pcb.teardrops)
            out += ",\n    \"teardrops\": true";
        if (!pcb.names)
            out += ",\n    \"names\": false";
        if (pcb.route_seconds != 60)
            out += ",\n    \"route_seconds\": " + std::to_string(pcb.route_seconds);
        indent = "    ";
        items.clear();
        for (const PcbPart &p : pcb.parts) {
            json o = part(p);
            o.erase("mirror");
            if (p.place.mirror)
                o["back"] = true;
            if (!p.footprint.empty())
                o["footprint"] = p.footprint;
            if (p.locked)
                o["locked"] = true;
            items.push_back(std::move(o));
        }
        list("parts", items);
        items.clear();
        for (const Track &t : pcb.tracks) {
            json o = json::array({t.a.x, t.a.y, t.b.x, t.b.y, t.width});
            if (t.layer == Back)
                o.push_back("back");
            items.push_back(std::move(o));
        }
        list("tracks", items);
        items.clear();
        for (const Via &v : pcb.vias)
            items.push_back(json::array({v.at.x, v.at.y, v.size, v.drill}));
        list("vias", items);
        items.clear();
        for (const Hole &h : pcb.holes)
            items.push_back(json::array({h.at.x, h.at.y, h.drill, h.clear}));
        list("holes", items);
        items.clear();
        for (const PcbText &n : pcb.texts) {
            json o = {{"text", n.text}, {"at", point(n.at)}, {"size", n.size}};
            if (n.rotation)
                o["rotation"] = n.rotation;
            if (n.layer == Back)
                o["side"] = "back";
            items.push_back(std::move(o));
        }
        list("texts", items);
        items.clear();
        for (const Zone &z : pcb.zones)
            items.push_back({{"net", z.net}, {"side", z.layer == Front ? "front" : "back"}});
        list("zones", items);
        out += "\n  }";
        indent = "  ";
    }
    std::vector<Part> all = schematic.parts;
    all.insert(all.end(), board.parts.begin(), board.parts.end());
    all.insert(all.end(), pcb.parts.begin(), pcb.parts.end());
    const Insides used = used_insides(all, insides);
    bool first = true;
    indent = "      ";
    for (const auto &[key, x] : used) {
        out += (first ? ",\n  \"subcircuits\": {\n    " : ",\n    ") + json(key).dump() + ": {\n      \"title\": " + json(x.title).dump();
        first = false;
        for (const auto &[name, value] : {std::pair("base", x.base), std::pair("footprint", x.footprint)})
            if (!value.empty())
                out += ",\n      " + json(name).dump() + ": " + json(value).dump();
        items.clear();
        for (const PinInfo &p : x.pins)
            items.push_back({p.number, p.name, p.type});
        list("pins", items);
        write_sheet(x.sheet);
        out += "\n    }";
    }
    if (!first)
        out += "\n  }";
    out += "\n}\n";

    const fs::path temporary = file.string() + ".new";
    {
        std::ofstream f(temporary, std::ios::binary);
        f << out;
        f.close();
        if (!f)
            throw std::runtime_error("cannot write '" + temporary.string() + "'");
    }
    fs::rename(temporary, file);
}

Netlist Project::netlist(View view, const SymbolStore &store) const {
    Netlist net = drawn(view, store);
    flatten(net, insides, store);
    return net;
}

std::vector<Instance> Project::everything(View view) const {
    std::vector<const Part *> parts;
    if (view == View::Sheet)
        for (const Part &p : schematic.parts)
            parts.push_back(&p);
    else if (view == View::Pcb)
        for (const PcbPart &p : pcb.parts)
            parts.push_back(&p);
    else
        for (const BoardPart &p : board.parts)
            parts.push_back(&p);
    return instances(parts, insides);
}

Netlist Project::drawn(View view, const SymbolStore &store) const {
    if (view == View::Sheet)
        return extract_netlist(schematic, store);
    if (view == View::Pcb) {
        const Netlist names = extract_netlist(schematic, store);
        return extract_netlist(pcb, store, &names);
    }
    if (!has_sheet)
        return extract_netlist(board, store);
    Netlist names; // a broken sheet must not keep the board from running
    try {
        names = extract_netlist(schematic, store);
    } catch (const std::exception &) {
    }
    return extract_netlist(board, store, &names);
}

// ---------------------------------------------------------------- design check

std::vector<Problem> check_design(const Project &project, View view, const SymbolStore &store) {
    const Schematic &s = project.schematic;
    const bool board = view != View::Sheet;
    std::vector<Problem> out;
    // The board against the sheet first, then the rules of the factory.
    auto pcb_problems = [&] {
        std::vector<Problem> all;
        try {
            all = compare(s, project.pcb, store).problems;
        } catch (const std::exception &e) {
            all.push_back({"Schematic", e.what()});
        }
        std::vector<Problem> rules;
        try {
            const Netlist sheet = extract_netlist(s, store);
            rules = check_rules(project.pcb, store, &sheet);
        } catch (const std::exception &) {
            rules = check_rules(project.pcb, store);
        }
        all.insert(all.end(), rules.begin(), rules.end());
        all.insert(all.end(), out.begin(), out.end());
        return all;
    };
    Netlist net, drawn; // `drawn` has the chips as they are on the board
    try {
        drawn = project.drawn(view, store);
        net = project.netlist(view, store);
        for (const std::string &ref : net.without_supply)
            out.push_back({ref, kNoSupply});
        if (!out.empty())
            return out;
        for (const Warning &w : net.warnings)
            out.push_back({w.source, w.message});
        Simulator sim({});
        std::set<std::string> excused; // inputs marked as open on purpose
        const auto pins = board && !project.has_sheet ? std::vector<PlacedPin>() : placed_pins(s, store);
        for (const PlacedPin &p : pins)
            if (std::find(s.no_connects.begin(), s.no_connects.end(), p.at) != s.no_connects.end()) {
                const ModuleInfo *m = store.module(s.parts[p.part].module);
                if (int i = m->find_pin_number(p.pin->number); i >= 0)
                    excused.insert(s.parts[p.part].ref + " input " + m->pins[i].name + " ");
            }
        for (const Warning &w : load_circuit(net.circuit, project.folder(), store.library(), {}, sim)) {
            const std::string key = w.source + " " + w.message;
            if (std::none_of(excused.begin(), excused.end(), [&](const std::string &e) { return key.starts_with(e); }))
                out.push_back({w.source, w.message});
        }
    } catch (const std::exception &e) {
        out.push_back({"Circuit", e.what()});
        return view == View::Pcb ? pcb_problems() : out;
    }

    // One small capacitor across the supply for every chip.
    std::vector<std::string> chips;
    std::set<std::set<std::string>> chip_supplies;
    for (const auto &[ref, c] : drawn.circuit.at("components").items()) {
        std::vector<std::string> plus;
        std::string minus;
        for (const PinInfo &p : store.module(c.at("module"))->pins)
            if (const auto it = drawn.pin_nets.find({ref, p.name}); it != drawn.pin_nets.end()) {
                if (p.type == "power")
                    plus.push_back(it->second);
                if (p.type == "ground")
                    minus = it->second;
            }
        for (const std::string &p : plus)
            chip_supplies.insert({p, minus});
    }
    int capacitors = 0;
    for (const auto &[ref, c] : drawn.circuit.at("components").items()) {
        const ModuleInfo &m = *store.module(c.at("module"));
        if (std::any_of(m.pins.begin(), m.pins.end(), [](const PinInfo &p) { return p.type == "power"; }))
            chips.push_back(ref);
        if (m.name != "capacitor")
            continue;
        std::set<std::string> ends;
        for (const char *pin : {"1", "2"})
            if (auto it = drawn.pin_nets.find({ref, pin}); it != drawn.pin_nets.end())
                ends.insert(it->second);
        double farads = 0;
        const json params = c.value("params", json::object());
        parse_number(params.value("farads", m.find_param("farads")->value), farads);
        capacitors += chip_supplies.contains(ends) && farads >= 9e-9 && farads <= 1.1e-6;
    }
    if (const int missing = static_cast<int>(chips.size()) - capacitors; missing > 0) {
        std::string list;
        for (const std::string &c : chips)
            list += (list.empty() ? "" : ", ") + c;
        out.push_back({"Supply", std::to_string(chips.size()) + " chips (" + list + ") but only " +
                                     std::to_string(capacitors) +
                                     " capacitors of about 100 nF across their supplies. A real board needs one next to "
                                     "each chip."});
    }

    if (view == View::Pcb)
        return pcb_problems();
    if (board) {
        if (project.has_sheet) {
            try {
                const std::vector<Problem> differences = compare(s, project.board, store).problems;
                out.insert(out.begin(), differences.begin(), differences.end());
            } catch (const std::exception &e) {
                out.insert(out.begin(), {"Schematic", e.what()});
            }
        }
        const Protoboard &b = project.board; // nobody could build this
        auto indices = [](std::size_t n) {
            std::set<int> all;
            for (std::size_t i = 0; i < n; i++)
                all.insert(static_cast<int>(i));
            return all;
        };
        if (const std::string why = cannot_place(b, indices(b.boards.size()), {}, {}, store); !why.empty())
            out.push_back({"Protoboard", why});
        for (int i : indices(b.parts.size()))
            if (const std::string why = cannot_place(b, {}, {i}, {}, store); !why.empty())
                out.push_back({b.parts[i].ref, why});
        for (int i : indices(b.wires.size()))
            if (const std::string why = cannot_place(b, {}, {}, {i}, store); !why.empty())
                out.push_back({"Wire", b.wires[i].colour + " wire: " + why});
        return out;
    }

    // Wires that end in nothing.
    std::map<Point, int> ends;
    for (const PlacedPin &p : placed_pins(s, store))
        ends[p.at]++;
    for (const Label &l : s.labels)
        ends[l.at]++;
    for (const Wire &w : s.wires) {
        ends[w.a]++;
        ends[w.b]++;
    }
    int loose = 0;
    for (const Wire &w : s.wires)
        for (Point p : {w.a, w.b})
            loose += ends[p] == 1 && std::count_if(s.wires.begin(), s.wires.end(),
                                                   [&](const Wire &o) { return on_wire(o, p); }) == 1;
    if (loose)
        out.push_back({"Wires", std::to_string(loose) + " wire ends are not connected to anything"});
    std::map<std::string, int> uses;
    for (std::size_t i = 0; i < s.labels.size(); i++)
        uses[s.labels[i].text]++;
    for (const auto &[text, n] : uses)
        if (n == 1 && !net.circuit.at("components").contains("#" + text)) {
            const auto pins = net.circuit.at("nets").value(text, json::array()).size();
            if (pins < 2)
                out.push_back({text, "this label is used only once and connects nothing"});
        }
    return out;
}

} // namespace theseus
