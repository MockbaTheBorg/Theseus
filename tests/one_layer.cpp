// Boards with one layer of copper, moving parts to make room, round copper and names on the silkscreen.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <thread>

#include "copper.h"
#include "make_room.h"
#include "place.h"
#include "project.h"
#include "smooth.h"
#include "subcircuit.h"

using namespace theseus;
namespace fs = std::filesystem;

static std::atomic<int> failures = 0;

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #condition);                         \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

namespace {

Project board(const fs::path &file, SymbolStore &store, bool jumpers) {
    Project p;
    p.load(file);
    define(store, p.insides);
    p.pcb = pcb_from_sheet(p.schematic, store);
    p.has_pcb = true;
    set_home_rules(p.pcb.rules);
    set_layers(p.pcb, store, 1, jumpers);
    arrange_parts(p.schematic, p.pcb, store, 5, 254, nullptr, false);
    return p;
}

// All copper is on the back; wire jumpers are straight, end in holes, cross nothing and run over the bare board.
void jumpers(const Library &lib, const fs::path &examples) {
    SymbolStore store(lib);
    Project p = board(examples / "led-chaser/led-chaser.theseus", store, true);
    for (const PlacedPad &x : placed_pads(p.pcb, store))
        CHECK(!x.front && x.back);
    RouteControl control;
    control.seconds = 10;
    CHECK(autoroute(p.schematic, p.pcb, store, control).failed.empty());
    const Netlist sheet = extract_netlist(p.schematic, store);
    CHECK(check_rules(p.pcb, store, &sheet).empty() && compare(p.schematic, p.pcb, store).problems.empty());

    // By hand: one without holes, then through a part.
    Pcb bad = p.pcb;
    const Box body = body_of(bad.parts[0], store);
    const int y = (body.top + body.bottom) / 2;
    bad.tracks.push_back({{body.left - 300, y}, {body.right + 300, y}, kJumper, Front});
    int holes = 0, under = 0;
    for (const Problem &x : check_rules(bad, store, &sheet)) {
        holes += x.text.find("without a hole") != std::string::npos;
        under += x.text.find("runs under " + bad.parts[0].ref) != std::string::npos;
    }
    CHECK(holes == 2 && under == 1);

    // On the silkscreen a jumper is a dashed line, clear of the rings at its ends.
    {
        Pcb d;
        d.rules.via = 180;
        const auto dashes = jumper_dashes(d, {{0, 0}, {0, 1000}, kJumper, Front});
        CHECK(dashes.size() == 8 && dashes.front().first == (Point{0, 120}) && dashes.front().second == (Point{0, 180}) &&
              dashes.back().second == (Point{0, 880}));
        CHECK(jumper_dashes(d, {{0, 0}, {240, 0}, kJumper, Front}).empty());
    }

    // Saved and read again; another number of layers takes the tracks up.
    p.pcb.rounded = p.pcb.teardrops = true;
    p.pcb.names = false;
    p.file = fs::current_path() / "one_layer.theseus";
    p.save();
    Project q;
    q.load(p.file);
    CHECK(q.pcb.single() && q.pcb.jumpers && q.pcb.rounded && q.pcb.teardrops && !q.pcb.names);
    CHECK(q.pcb.tracks.size() == p.pcb.tracks.size());
    const auto files = write_fabrication(q.pcb, store, fs::current_path() / "one_layer", "x", &sheet);
    auto wrote = [&](const std::string &f) { return std::find(files.begin(), files.end(), f) != files.end(); };
    CHECK(wrote("x-B_Cu.gbr") && !wrote("x-F_Cu.gbr") && wrote("x-F_Silkscreen.gbr"));
    {
        std::ifstream f(fs::current_path() / "one_layer/x-B_Cu.gbr"); // closed before it is removed, for Windows
        const std::string copper((std::istreambuf_iterator<char>(f)), {});
        CHECK(copper.find("G75*") != std::string::npos && copper.find("G36*") != std::string::npos);
    }
    fs::remove_all(fs::current_path() / "one_layer");
    fs::remove(p.file);
    set_layers(q.pcb, store, 2, true);
    CHECK(q.pcb.tracks.empty() && q.pcb.vias.empty() && q.pcb.rules.via_drill == 35);
}

// Without jumpers there are none. Parts that are not locked make room, and the others stay.
void making_room(const Library &lib, const fs::path &examples) {
    SymbolStore store(lib);
    Project p = board(examples / "address-decoder/address-decoder.theseus", store, false);
    p.pcb.parts[0].locked = true;
    const Placement fixed = p.pcb.parts[0].place;
    RouteControl control;
    control.seconds = 12;
    const RoomMade m = make_room(p.schematic, p.pcb, store, control);
    CHECK(m.routed.failed.size() <= m.left_before);
    CHECK(m.routed.failed.size() < m.left_before || m.after <= m.before);
    CHECK(p.pcb.parts[0].place.at == fixed.at && p.pcb.parts[0].place.rotation == fixed.rotation);
    CHECK(p.pcb.vias.empty() && std::none_of(p.pcb.tracks.begin(), p.pcb.tracks.end(), [](const Track &t) { return t.layer == Front; }));
    const Netlist sheet = extract_netlist(p.schematic, store);
    CHECK(check_rules(p.pcb, store, &sheet).empty());
    CHECK(compare(p.schematic, p.pcb, store).missing.size() == m.routed.failed.size());
}

// Round copper stays joined, keeps its distance to other nets, and leaves the board itself alone.
void round_copper(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "z80-pio-leds.theseus");
    if (!p.has_pcb) {
        p.pcb = pcb_from_sheet(p.schematic, store);
        arrange_parts(p.schematic, p.pcb, store, 5, 254, nullptr, false);
    }
    RouteControl control;
    control.seconds = 8;
    autoroute(p.schematic, p.pcb, store, control);
    const Netlist sheet = extract_netlist(p.schematic, store);
    const std::vector<PlacedPad> pads = placed_pads(p.pcb, store);
    const CopperNets nets = intended_nets(p.pcb, store, sheet);
    CHECK(smoothed(p.pcb, pads, nets).bends.empty() && smoothed(p.pcb, pads, nets).drops.empty());
    p.pcb.rounded = p.pcb.teardrops = true;
    const Smooth s = smoothed(p.pcb, pads, nets);
    CHECK(s.bends.size() > 50 && s.drops.size() > 50 && s.tracks.size() == p.pcb.tracks.size());

    struct Piece {
        copper::Shape shape;
        int sides;
        std::string net;
        bool added;
    };
    std::vector<Piece> all;
    for (std::size_t i = 0; i < pads.size(); i++)
        all.push_back({copper::pad_shape(pads[i]), (pads[i].front ? 1 : 0) | (pads[i].back ? 2 : 0), nets.pads[i], false});
    for (std::size_t i = 0; i < s.tracks.size(); i++)
        all.push_back({copper::line_shape(s.tracks[i].a, s.tracks[i].b, s.tracks[i].width), s.tracks[i].layer == Front ? 1 : 2, nets.tracks[i], false});
    for (std::size_t i = 0; i < p.pcb.vias.size(); i++)
        all.push_back({copper::line_shape(p.pcb.vias[i].at, p.pcb.vias[i].at, p.pcb.vias[i].size), 3, nets.vias[i], false});
    auto chain = [&](const std::vector<Point> &c, int width, Layer side, const std::string &net) {
        for (std::size_t i = 1; i < c.size(); i++)
            all.push_back({copper::line_shape(c[i - 1], c[i], width), side == Front ? 1 : 2, net, true});
    };
    for (const Bend &b : s.bends) {
        const Track &t = s.tracks[b.track];
        CHECK(t.a == b.from || t.b == b.from || t.a == b.to || t.b == b.to);
        const std::vector<Point> points = points_of(b);
        chain(points, t.width, t.layer, nets.tracks[b.track]);
        const double r = std::hypot(b.from.x - b.centre.first, b.from.y - b.centre.second);
        CHECK(std::abs(std::hypot(b.to.x - b.centre.first, b.to.y - b.centre.second) - r) < 1);
        CHECK(std::hypot(b.middle.first - points[points.size() / 2].x, b.middle.second - points[points.size() / 2].y) < r * 0.2 + 2);
    }
    for (const Drop &d : s.drops)
        chain(d.outline, 0, d.layer, d.net);
    int close = 0;
    for (const Piece &a : all)
        if (a.added)
            for (const Piece &b : all)
                if ((a.sides & b.sides) && a.net != b.net && copper::gap(a.shape, b.shape) < p.pcb.rules.clearance_between(a.net, b.net) - 1)
                    close++;
    CHECK(close == 0);
}

void names(const Library &lib) {
    SymbolStore store(lib);
    auto name = [&](const std::string &module, std::map<std::string, std::string> params = {}) {
        PcbPart x;
        x.ref = "X1";
        x.module = module;
        x.params = std::move(params);
        return silk_name(x, store);
    };
    CHECK(name("resistor", {{"ohms", "4700"}}) == "4.7K" && name("resistor", {{"ohms", "1M"}}) == "1M");
    CHECK(name("capacitor", {{"farads", "100n"}}) == "100N" && name("electrolytic") == "10U");
    CHECK(name("z80") == "Z80" && name("74ls32") == "74LS32" && name("led").empty() && name("button").empty());
    CHECK(name("clock", {{"frequency", ".2"}}) == "0.2" && name("clock", {{"frequency", "4M"}}) == "4M"); // not 200M
    Pcb b;
    PcbPart x;
    x.ref = "U1";
    x.module = "z80";
    x.place.at = {1000, 1000};
    b.parts.push_back(x);
    const auto texts = silk_texts(b, store);
    CHECK(texts.size() == 2 && texts[1].text == "Z80" && texts[1].kind == SilkText::Name);
    const Box body = body_of(b.parts[0], store);
    CHECK(body.contains(texts[1].at));
    b.names = false;
    CHECK(silk_texts(b, store).size() == 1);
}

} // namespace

// A pad gets a teardrop on a short track too: a shorter one.
void short_teardrops(const Library &lib) {
    SymbolStore store(lib);
    Schematic s;
    s.parts = {{"TP1", "pad", 1, {{0, 0}, 0, false}, {}, {}, false}, {"TP2", "pad", 1, {{0, 1016}, 0, false}, {}, {}, false}};
    s.wires = {{{-254, 0}, {-254, 1016}}};
    Pcb b;
    b.outline = {0, 0, 3000, 3000};
    b.parts = {{"TP1", "pad", 1, {{1000, 1000}, 0, false}, {}, {}, false}, {"TP2", "pad", 1, {{2000, 1500}, 0, false}, {}, {}, false}};
    // 2.54 mm from TP1 to a corner, then on to TP2; and the same from TP2 along a slant of 1.8 mm.
    b.tracks = {{{1000, 1000}, {1000, 1254}, 25, Back}, {{1000, 1254}, {1873, 1373}, 25, Back}, {{1873, 1373}, {2000, 1500}, 25, Back}};
    b.layers = 1;
    b.teardrops = true;
    const Netlist sheet = extract_netlist(s, store);
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    const Smooth smooth = smoothed(b, pads, intended_nets(b, store, sheet));
    for (const PlacedPad &p : pads)
        CHECK(std::count_if(smooth.drops.begin(), smooth.drops.end(), [&](const Drop &d) { return d.outline[0] == p.at; }) == 1);
}

int main(int argc, char **argv) {
    if (argc != 3)
        return 2;
    Library lib;
    lib.scan(argv[1]);
    const fs::path circuits = argv[2];
    names(lib);
    jumpers(lib, circuits / "examples");
    making_room(lib, circuits / "examples");
    round_copper(lib, circuits / "examples/z80-pio-leds");
    short_teardrops(lib);
    std::printf("%s\n", failures ? "FAILED" : "one layer ok");
    return failures != 0;
}
