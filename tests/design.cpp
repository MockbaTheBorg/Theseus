// Symbols, netlists, project files and the design check. SPDX-License-Identifier: AGPL-3.0-or-later
#include <algorithm>
#include <cstdio>
#include <deque>
#include <fstream>
#include <set>

#include "copper.h"
#include "kicad.h"
#include "project.h"
#include "route.h"
#include "specctra.h"
#include "place.h"
#include "tidy.h"
#include "tracks.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

Part part(const char *ref, const char *module, Point at, int unit = 1, int rotation = 0, bool mirror = false) {
    return {ref, module, unit, {at, rotation, mirror}, {}};
}

void placement() {
    CHECK((Placement{{10, 10}, 1, false}.apply({5, 0}) == Point{10, 5})); // right becomes up
    CHECK((Placement{{0, 0}, 0, true}.apply({5, 2}) == Point{-5, 2}));
    CHECK((Placement{{0, 0}, 1, false}.apply_angle(0) == 90));
    CHECK((Placement{{0, 0}, 1, true}.apply_angle(0) == 270));
}

// Every module must have a symbol whose pins lie on the grid, and match the module.
void symbols(const Library &lib) {
    const SymbolStore store(lib);
    for (const auto &[name, m] : lib.modules()) {
        const Symbol &s = store.symbol(name);
        std::set<std::string> numbers;
        for (const SymbolPin &p : s.pins) {
            numbers.insert(p.number);
            if (p.at.x % kGrid || p.at.y % kGrid)
                std::printf("%s: pin %s is off the grid\n", name.c_str(), p.number.c_str()), failures++;
        }
        if (numbers.size() != m.pins.size())
            std::printf("%s: %zu pins in the symbol, %zu in the module\n", name.c_str(), numbers.size(), m.pins.size()),
                failures++;
    }
}

void wires(const Library &lib) {
    const SymbolStore store(lib);
    // Two resistors, and wires that only cross: R pins are 381 above and below the centre.
    Schematic s;
    s.parts = {part("R1", "resistor", {0, 0}), part("R2", "resistor", {1270, 0})};
    s.wires = {{{0, 381}, {1270, 381}}, {{635, 0}, {635, 762}}};
    s.labels = {{"CROSS", {635, 762}, 0}};
    Netlist n = extract_netlist(s, store);
    CHECK((n.pin_nets[{"R1", "2"}] == n.pin_nets[{"R2", "2"}]));
    CHECK((!n.pin_nets.contains({"R1", "1"}))); // open
    CHECK(n.wire_nets[0] != n.wire_nets[1] && s.junctions(store).empty());

    s.wires[1].a = {635, 381}; // now it ends on the other wire
    n = extract_netlist(s, store);
    CHECK((n.pin_nets[{"R1", "2"}] == "CROSS") && s.junctions(store).size() == 1);
    CHECK(s.open_pins(store).size() == 2);

    // Wires in line become one, but not across the junction.
    s.wires = {{{0, 381}, {254, 381}}, {{254, 381}, {635, 381}}, {{635, 381}, {1270, 381}}, {{635, 381}, {635, 762}},
               {{0, 381}, {127, 381}}, {{5, 5}, {5, 5}}};
    s.tidy(store);
    CHECK(s.wires.size() == 3);
    CHECK((extract_netlist(s, store).pin_nets[{"R2", "2"}] == "CROSS"));

    // Supply symbols and labels are the same net. Supply pins must be on the sheet.
    Schematic g;
    g.parts = {part("U1", "74ls00", {0, 0}, 1), part("#PWR", "vcc", {-762, -254}), part("#PWR", "gnd", {5000, 5000})};
    g.labels = {{"GND", {-762, 254}, 0}};
    n = extract_netlist(g, store);
    CHECK((n.pin_nets[{"U1", "1A"}] == "VCC" && n.pin_nets[{"U1", "1B"}] == "GND"));
    CHECK((n.without_supply == std::vector<std::string>{"U1"} && !n.pin_nets.contains({"U1", "VCC"})));
    g.parts.push_back(part("U1", "74ls00", {0, 9000}, 5));
    CHECK(extract_netlist(g, store).without_supply.empty());
    g.parts.pop_back();

    // Two supplies with their own grounds. Joining the grounds joins the circuits.
    Schematic two;
    two.parts = {part("#PWR", "vcc", {0, 0}), part("#PWR", "gnd", {1270, 0}), part("#PWR", "vcc", {2540, 0}),
                 part("#PWR", "gnd", {3810, 0})};
    two.parts[2].params = {{"net", "+15V"}, {"ground", "GND_ISO"}};
    two.parts[3].params = {{"net", "GND_ISO"}};
    auto c = extract_netlist(two, store).circuit;
    CHECK(c["components"]["#+15V"]["params"]["ground"] == "GND_ISO" && c["nets"]["+15V"].size() == 1 && c["nets"].size() == 4);
    two.wires = {{{1270, 0}, {1270, 508}}, {{1270, 508}, {3810, 508}}, {{3810, 508}, {3810, 0}}};
    c = extract_netlist(two, store).circuit;
    CHECK(c["components"]["#+15V"]["params"]["ground"] == "GND" && c["nets"]["GND"].size() == 2 && c["nets"].size() == 3);
    two.parts.push_back(part("#PWR", "vcc", {5080, 0}));
    two.parts.back().params = {{"net", "+15V"}};
    bool disagree = false;
    try {
        extract_netlist(two, store);
    } catch (const std::exception &) {
        disagree = true;
    }
    CHECK(disagree);

    auto refused = [&](const Schematic &x) {
        try {
            extract_netlist(x, store);
        } catch (const std::exception &) {
            return true;
        }
        return false;
    };
    g.parts.push_back(part("U1", "74ls00", {9000, 0}, 1));
    CHECK(refused(g)); // the same gate twice
    g.parts.back() = part("U1", "74ls32", {9000, 0}, 2);
    CHECK(refused(g)); // one reference, two chips
    g.parts.back() = part("U1", "74ls00", {9000, 0}, 2);
    CHECK(!refused(g) && g.free_unit("U1", store) == 3 && g.free_reference("U") == "U2");
}

void files(const Library &lib) {
    Project p;
    p.file = fs::absolute("design test.theseus");
    p.name = "A \"name\"";
    p.corner = "max";
    p.strict = true;
    p.schematic.parts = {part("U1", "z80", {127, 254}, 1, 3, true)};
    p.schematic.parts[0].params["grade"] = "10";
    p.schematic.wires = {{{1, 2}, {3, 4}}};
    p.schematic.labels = {{"~{INT}", {5, 6}, 2}};
    p.schematic.notes = {{"two\nlines", {7, 8}, 200}};
    p.schematic.no_connects = {{9, 10}};
    p.debugging["U1"] = {{0x100, 0x1a2b},
                         {{"memory", 0x8000, 0x80ff, false, true}, {"I/O", 0x10, 0x10, true, true}},
                         {{"U3: RAM", 0x8000, 4}, {"U1: registers", 0x20, 1}}};
    p.debugging["U2"] = {}; // nothing to keep
    p.save();
    Project q;
    q.load(p.file);
    CHECK(q.debugging.size() == 1 && q.debugging.at("U1") == p.debugging.at("U1"));
    const Schematic &s = q.schematic;
    CHECK(q.name == p.name && q.corner == "max" && q.strict);
    CHECK(s.parts.size() == 1 && s.parts[0].place.rotation == 3 && s.parts[0].place.mirror &&
          s.parts[0].params.at("grade") == "10");
    CHECK(s.wires.size() == 1 && s.wires[0].b == (Point{3, 4}) && s.labels[0].text == "~{INT}" &&
          s.labels[0].rotation == 2);
    CHECK(s.notes[0].text == "two\nlines" && s.no_connects[0] == (Point{9, 10}));
    std::ofstream(p.file) << "{\"theseus\": 1, \"parts\": [{}]}";
    bool refused = false;
    try {
        q.load(p.file);
    } catch (const std::exception &) {
        refused = true;
    }
    CHECK(refused && q.name == p.name); // a broken file leaves the open project alone
    fs::remove(p.file);
    (void)lib;
}

// The design check of a whole computer.
void checking(const Library &lib, const fs::path &folder) {
    const SymbolStore store(lib);
    Project p;
    p.load(folder / "z80-pio-leds.theseus");

    // One capacitor less, and a wire to nowhere.
    std::erase_if(p.schematic.parts, [](const Part &x) { return x.ref == "C2" || x.ref == "R1" || x.ref == "U2"; });
    const auto found = check_design(p, View::Sheet, store);
    auto mentions = [&](const char *text) {
        for (const Problem &x : found)
            if (x.text.find(text) != std::string::npos)
                return true;
        return false;
    };
    CHECK(!mentions("capacitors of about")); // six chips, six capacitors
    CHECK(mentions("wire ends"));
    std::erase_if(p.schematic.parts, [](const Part &x) { return x.ref == "C3"; });
    bool missing = false;
    for (const Problem &x : check_design(p, View::Sheet, store))
        missing |= x.where == "Supply";
    CHECK(missing);
}

Point hole(const Board &b, char row, int column) {
    const int r = row >= 'f' ? Board::kTop + 'j' - row : Board::kBottom + 'e' - row;
    return {b.at.x + column * kPitch, b.at.y + r * kPitch};
}

BoardPart plugged(const char *ref, const char *module, Point at, Point second = {}) {
    BoardPart p;
    p.ref = ref;
    p.module = module;
    p.place.at = at;
    p.second = second;
    return p;
}

void boards(const Library &lib) {
    const SymbolStore store(lib);
    Board b;
    CHECK(b.holes().size() == 830);
    CHECK(b.name(hole(b, 'c', 12)) == "c12" && b.name(hole(b, 'j', 63)) == "j63");
    CHECK(b.strip(hole(b, 'a', 7)) == b.strip(hole(b, 'e', 7)) && b.strip(hole(b, 'e', 7)) != b.strip(hole(b, 'f', 7)));
    const Point left{3 * kPitch, kPitch}, right{61 * kPitch, kPitch};
    CHECK(b.has_hole(left) && b.has_hole(right) && b.strip(left) == b.strip(right));
    b.split = true;
    CHECK(b.strip(left) != b.strip(right) && b.holes().size() == 830);

    // Every chip and small part plugs into a board by all its leads.
    for (const auto &[name, m] : lib.modules()) {
        const Package &k = package_of(m);
        if (k.kind == Package::Beside)
            continue;
        std::set<int> pins;
        Protoboard x;
        x.boards = {Board{}};
        if (k.kind == Package::Header) // a module with headers at both ends stands on boards above and below as well
            x.boards.push_back(Board{{0, -Board::kHeight * kPitch}}), x.boards.push_back(Board{{0, Board::kHeight * kPitch}});
        const bool dip = k.kind == Package::Dip;
        // A DIP lies across the middle: 0.3 inch in rows e and f, 0.6 inch in d and h, 0.9 inch in b and i.
        const char first = dip ? static_cast<char>('e' - std::max(0, -k.leads.back().at.y / kPitch - 3) / 2)
                               : k.kind == Package::Tact ? 'e' : 'c';
        x.parts = {plugged("U1", name.c_str(), hole(x.boards[0], first, 10), hole(x.boards[0], 'c', 10 + k.span))};
        if (k.kind == Package::Header && k.leads.size() > 1 && k.leads[1].at.x == k.leads[0].at.x)
            x.parts[0].place.rotation = 1; // a header that runs down goes along a row of the board
        std::string why = cannot_place(x, {}, {0}, {}, store);
        // A header whose rows are far apart, such as a bare LCD's, needs a row of the board that puts its other
        // row in a row of the next board.
        for (char row = 'a'; k.kind == Package::Header && !why.empty() && row <= 'j'; row++) {
            x.parts[0].place.at = hole(x.boards[0], row, 10);
            why = cannot_place(x, {}, {0}, {}, store);
        }
        for (const PlugPoint &p : plug_points(x.parts[0], store))
            if (p.pin >= 0)
                pins.insert(p.pin);
        if (pins.size() != m.pins.size() || !why.empty())
            std::printf("%s: %zu of %zu pins on the board %s\n", name.c_str(), pins.size(), m.pins.size(), why.c_str()),
                failures++;
    }

    // A divider with a button, built twice: as a schematic and on a board.
    Schematic s;
    s.parts = {part("#PWR", "vcc", {0, 0}), part("#PWR", "gnd", {0, 0}), part("R1", "resistor", {0, 0}),
               part("R2", "resistor", {0, 0}), part("D1", "led", {0, 0}), part("SW1", "button", {0, 0})};
    s.parts[2].params["ohms"] = "470";
    const std::map<std::string, std::string> nets = {{"#PWR.vcc", "VCC"}, {"#PWR.gnd", "GND"}, {"R1.1", "VCC"}, {"R1.2", "MID"},
                                                     {"D1.2", "MID"},     {"D1.1", "LOW"},     {"R2.1", "LOW"}, {"R2.2", "SW"},
                                                     {"SW1.1", "SW"},     {"SW1.2", "GND"}};
    for (std::size_t i = 0; i < s.parts.size(); i++)
        s.parts[i].place.at = {static_cast<int>(i) * 2540, 0};
    for (const PlacedPin &p : placed_pins(s, store)) {
        const Part &x = s.parts[p.part];
        s.labels.push_back({nets.at(x.ref + "." + (is_supply_symbol(x.module) ? x.module : p.pin->number)), p.at, 0});
    }
    Protoboard made = with_missing_wires(s, with_missing_parts(s, {}, store), store);
    Comparison c = compare(s, made, store);
    for (const Problem &p : c.problems)
        std::printf("%s: %s\n", p.where.c_str(), p.text.c_str()), failures++;
    CHECK(made.parts.size() == 6 && made.boards.size() == 1 && c.missing.empty());
    for (const auto &[at, n] : Holes(made, store).used)
        CHECK(n == 1);
    auto turned_round = [&](const char *ref) {
        Protoboard x = made;
        for (BoardPart &p : x.parts)
            if (p.ref == ref)
                std::swap(p.place.at, p.second);
        return compare(s, x, store).problems;
    };
    CHECK(turned_round("R1").empty() && turned_round("R2").empty()); // the same circuit
    CHECK(!turned_round("D1").empty());                              // an LED the wrong way round
    Protoboard wrong = made;
    wrong.wires.pop_back();
    c = compare(s, wrong, store);
    CHECK(c.missing.size() == 1 && !c.problems.empty());
    wrong = made;
    for (BoardPart &p : wrong.parts)
        if (p.ref == "R1") { // short it with a wire
            auto other = [&](Point q) {
                const Holes h(wrong, store);
                for (int i = -4; i < 5; i++)
                    if (const Point o{q.x, q.y + i * kPitch};
                        wrong.boards[0].has_hole(o) && h.free(o) && wrong.boards[0].strip(o) == wrong.boards[0].strip(q))
                        return o;
                return q;
            };
            wrong.wires.push_back({{other(p.place.at), other(p.second)}, false, "red"});
        }
    c = compare(s, wrong, store);
    CHECK(c.problems.size() == 1 && c.problems[0].where == "Wrong connection");

    // Names and values come from the schematic, and an unchanged project file says the same.
    Project p;
    p.schematic = s;
    p.board = made;
    p.has_board = true;
    const Netlist n = p.netlist(View::Board, store);
    CHECK((n.pin_nets.at({"D1", "A"}) == "MID" && n.circuit["components"]["R1"]["params"]["ohms"] == "470"));
    p.file = fs::temp_directory_path() / "theseus-board-test.theseus";
    p.save();
    Project q;
    q.load(p.file);
    fs::remove(p.file);
    CHECK(q.has_board && q.has_sheet && q.netlist(View::Board, store).circuit == n.circuit &&
          q.board.wires.size() == made.wires.size() && q.board.wires[0].colour == made.wires[0].colour);

    // Holes are used once, and nothing goes under a chip.
    Protoboard x;
    x.boards = {Board{}};
    x.parts = {plugged("U1", "z80", hole(x.boards[0], 'd', 5))};
    CHECK(cannot_place(x, {}, {0}, {}, store).empty());
    x.wires = {{{hole(x.boards[0], 'f', 6), hole(x.boards[0], 'a', 40)}, false, "red"}};
    CHECK(cannot_place(x, {}, {}, {0}, store).find("under") != std::string::npos);
    x.wires[0].points[0] = hole(x.boards[0], 'd', 5);
    CHECK(cannot_place(x, {}, {}, {0}, store).find("d5") != std::string::npos);
    x.wires[0].points[0] = hole(x.boards[0], 'a', 5);
    CHECK(cannot_place(x, {}, {}, {0}, store).empty());
    const Protoboard y = moved(x, {{0}, {}, {}, {}}, {kPitch * 3, kPitch}, store); // the board takes all along
    CHECK(y.parts[0].place.at == x.parts[0].place.at + Point({kPitch * 3, kPitch}) && cannot_place(y, {0}, {0}, {0}, store).empty());
}

} // namespace

// Dragging a track keeps what joins it joined, at its angles; net classes give their nets wider tracks.
void track_editing(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    // A U of three tracks: the middle one goes down, the sides shorten to meet it.
    Pcb b;
    b.tracks = {{{0, 1000}, {0, 0}}, {{0, 0}, {1000, 0}}, {{1000, 0}, {1000, 1000}}};
    const Point step = drag_step(b.tracks[1], {300, 400}, 127);
    CHECK((step == Point{0, 381}));
    Pcb u = b;
    CHECK(drag_track(u, store, 1, step) == 1 && u.tracks.size() == 3);
    CHECK((u.tracks[0].b == Point{0, 381} && u.tracks[1].a == Point{0, 381} && u.tracks[1].b == Point{1000, 381} &&
           u.tracks[2].a == Point{1000, 381}));
    // A via holds its end: a new piece joins it.
    Pcb v = b;
    v.tracks.erase(v.tracks.begin());
    v.vias = {{{0, 0}}};
    CHECK(drag_track(v, store, 0, step) == 0 && v.tracks.size() == 3);
    CHECK((v.tracks[2].a == Point{0, 0} && v.tracks[2].b == Point{0, 381}));
    // A neighbour at 45 degrees keeps its angle.
    Pcb d;
    d.tracks = {{{-500, 500}, {0, 0}}, {{0, 0}, {1000, 0}}};
    CHECK(drag_track(d, store, 1, {0, 254}) == 1 && d.tracks.size() == 2);
    CHECK((d.tracks[0].b == Point{-254, 254} && d.tracks[1].a == Point{-254, 254}));
    // Pulled back over itself, a neighbour does not turn round: a new piece joins instead.
    Pcb back;
    back.tracks = {{{0, 1000}, {0, 0}}, {{0, 0}, {1000, 0}}};
    drag_track(back, store, 1, {0, 1270});
    CHECK(back.tracks.size() == 3 && back.tracks[0].b == Point({0, 0}));
    // A via takes the ends of its tracks along, and everything that touches is one.
    Pcb w = v;
    drag_via(w, 0, {127, 0});
    CHECK((w.vias[0].at == Point{127, 0} && w.tracks[2].a == Point{127, 0}));
    const Linked l = linked_copper(v, false, 1);
    CHECK(l.tracks.size() == 3 && l.vias.size() == 1);

    // Push and shove: a track of another net below is pushed down, keeping clear by the rules, and takes its
    // neighbours along; a via in the way stops the shove, and nothing changes.
    {
        Pcb sh;
        sh.outline = {-5000, -5000, 5000, 5000};
        sh.tracks = {{{200, 0}, {800, 0}}, {{-1000, 254}, {0, 254}}, {{0, 254}, {1000, 254}}, {{1000, 254}, {2000, 254}}};
        const CopperNets nets{{}, {"A", "B", "B", "B"}, {}};
        Pcb pushed = sh;
        const std::optional<int> to = shove_drag(pushed, store, nets, 0, {0, 254}, 127);
        CHECK(to && *to == 0 && pushed.tracks[0].a == Point({200, 254}));
        CHECK(check_rules(pushed, store).empty());
        // B goes down a step under A and joins its old line at both ends with new pieces.
        CHECK(pushed.tracks.size() == 6 && pushed.tracks[2].a == Point({0, 381}) && pushed.tracks[2].b == Point({1000, 381}));
        Pcb held = sh;
        held.vias = {{{500, 420}}};
        const CopperNets with_via{{}, {"A", "B", "B", "B"}, {"C"}};
        const Pcb before = held;
        CHECK(!shove_drag(held, store, with_via, 0, {0, 254}, 127));
        CHECK(held.tracks.size() == before.tracks.size() && held.tracks[1].a == before.tracks[1].a);
        // B pushes C in turn.
        Pcb chain = sh;
        chain.tracks.push_back({{-1000, 400}, {2000, 400}});
        const CopperNets three{{}, {"A", "B", "B", "B", "C"}, {}};
        CHECK(shove_drag(chain, store, three, 0, {0, 254}, 127));
        CHECK(chain.tracks[4].a == Point({-1000, 527}) && check_rules(chain, store).empty());
        // A new track of A over B pushes B aside.
        Pcb routed = sh;
        CHECK(shove_route(routed, store, nets, {{{200, 240}, {800, 240}}}, "A", 127));
        CHECK(routed.tracks.size() == 7 && routed.tracks[2].a == Point({0, 381}) && check_rules(routed, store).empty());
    }

    // A class for GND: the rules want its tracks 0.6 mm wide, the router lays them so, and the file keeps it.
    Project p;
    p.load(folder / "../../../tests/pcb/divider.theseus");
    const Netlist sheet = extract_netlist(p.schematic, store);
    p.pcb.rules.classes = {{"Power", 60, 25, {"GND"}}};
    CHECK(check_rules(p.pcb, store).empty());
    const std::vector<Problem> narrow = check_rules(p.pcb, store, &sheet);
    CHECK(!narrow.empty() && narrow[0].text.find("Power") != std::string::npos);
    p.pcb.tracks.erase(p.pcb.tracks.begin() + 5, p.pcb.tracks.end()); // those of GND
    const Routed r = autoroute(p.schematic, p.pcb, store);
    CHECK(r.made > 0 && r.failed.empty());
    const CopperNets nets = intended_nets(p.pcb, store, sheet);
    bool wide = true;
    for (std::size_t i = 5; i < p.pcb.tracks.size(); i++)
        wide &= nets.tracks[i] == "GND" && p.pcb.tracks[i].width == 60;
    CHECK(wide && check_rules(p.pcb, store, &sheet).empty());
    p.file = fs::temp_directory_path() / "theseus-classes-test.theseus";
    p.save();
    Project q;
    q.load(p.file);
    fs::remove(p.file);
    CHECK(q.pcb.rules.classes.size() == 1 && q.pcb.rules.classes[0].track == 60 && q.pcb.rules.classes[0].nets[0] == "GND");

    // A wall of no net down the board on both sides, with two doors that only a track on the grid of 0.3175 mm
    // passes: MID and GND go through them.
    Project walled;
    walled.load(folder / "../../../tests/pcb/divider.theseus");
    walled.pcb.tracks.clear();
    for (const Layer side : {Front, Back})
        for (const auto [top, bottom] : {std::pair{60, 607}, {727, 1242}, {1362, 1640}})
            walled.pcb.tracks.push_back({{1000, top}, {1000, bottom}, 25, side});
    const Routed doors = autoroute(walled.schematic, walled.pcb, store);
    CHECK(doors.failed.empty() && compare(walled.schematic, walled.pcb, store).missing.empty());
    CHECK(check_rules(walled.pcb, store, &sheet).empty());
    bool fine = false;
    for (const Track &t : walled.pcb.tracks)
        fine |= t.a.y == t.b.y && std::abs(t.a.y - 667) <= 1 && std::min(t.a.x, t.b.x) < 1000 && std::max(t.a.x, t.b.x) > 1000;
    CHECK(fine);
}

// A staircase that a grid leaves behind is pulled tight into two pieces at 0 and 45 degrees; a track of another net
// in the way keeps it from going straight through.
void tightening(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "../../../tests/pcb/divider.theseus");
    Pcb &b = p.pcb;
    const Netlist sheet = extract_netlist(p.schematic, store);
    b.tracks.erase(b.tracks.begin() + 2, b.tracks.begin() + 5); // MID, from R1 at (1616, 600) to R2 at (600, 1100)
    Point at{1616, 600};
    while (at.y < 1100) { // steps of 1 mm to the left and down
        const Point left{std::max(at.x - 100, 600), at.y}, down{left.x, std::min(at.y + 100, 1100)};
        b.tracks.push_back({at, left, 25, Front});
        b.tracks.push_back({left, down, 25, Front});
        at = down;
    }
    b.tracks.push_back({at, {600, 1100}, 25, Front});
    std::erase_if(b.tracks, [](const Track &t) { return t.a == t.b; });
    const std::size_t stairs = b.tracks.size();
    CHECK(compare(p.schematic, b, store).missing.empty());
    pull_tight(b, store, sheet);
    CHECK(b.tracks.size() <= stairs - 7 && compare(p.schematic, b, store).missing.empty() && check_rules(b, store, &sheet).empty());
    double length = 0;
    for (const Track &t : b.tracks)
        if (t.a.y >= 600 && t.b.y >= 600 && t.a.y <= 1100 && t.b.y <= 1100) // those of MID
            length += std::hypot(double(t.a.x - t.b.x), double(t.a.y - t.b.y));
    CHECK(length < 1300); // 5.16 mm across and 5 mm at 45 degrees, instead of 15.16 mm of stairs

    b.route_seconds = 90; // the time of the router stays with the board
    p.file = fs::temp_directory_path() / "theseus-tight-test.theseus";
    p.save();
    Project q;
    q.load(p.file);
    fs::remove(p.file);
    CHECK(q.pcb.route_seconds == 90);
}

// Tracks drawn by hand: a way around a track of another net on the same side, and finishing a track to the pad of
// its net that it does not reach yet.
void hand_routing(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "../../../tests/pcb/divider.theseus");
    Pcb b = p.pcb;
    const Netlist sheet = extract_netlist(p.schematic, store);
    b.tracks.erase(b.tracks.begin() + 2, b.tracks.begin() + 5); // MID, from R1 at (1616, 600) to R2 at (600, 1100)
    b.tracks.push_back({{900, 850}, {1300, 850}, 25, Front});   // in the way, of no net
    const Wayfinder finder(b, store, sheet);
    const auto way = finder.find({1100, 700}, {1100, 1000}, Front, "MID", false);
    CHECK(way && way->vias.empty() && !way->tracks.empty());
    if (way) {
        const Clearance room(b, store, intended_nets(b, store, sheet));
        double length = 0;
        bool clear = true;
        for (const Track &t : way->tracks) {
            clear &= t.layer == Front && room.fits_track(t.a, t.b, t.width, t.layer, "MID");
            length += std::hypot(double(t.b.x - t.a.x), double(t.b.y - t.a.y));
        }
        CHECK(clear && length > 400 && way->tracks.front().a == Point({1100, 700}) && way->tracks.back().b == Point({1100, 1000}));
    }
    CHECK(!finder.find({1100, 700}, {1100, 850}, Front, "MID", false)); // onto the other track: no way

    const auto finished = finish_track(b, store, sheet, finder, {1616, 600}, Front, "MID");
    CHECK(finished.has_value());
    if (finished) {
        b.tracks.insert(b.tracks.end(), finished->tracks.begin(), finished->tracks.end());
        b.vias.insert(b.vias.end(), finished->vias.begin(), finished->vias.end());
        CHECK(compare(p.schematic, b, store).missing.empty() && check_rules(b, store, &sheet).empty());
        const Wayfinder again(b, store, sheet); // nothing left to reach
        CHECK(!finish_track(b, store, sheet, again, {1616, 600}, Front, "MID"));
    }
}

// Arranging the parts of a circuit: the connections get shorter, no two bodies on one side meet, every part
// stays on the board, a locked part stays where it was, and the router still lays everything.
void arranging(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "../led-chaser/led-chaser.theseus"); // small enough to be arranged in a second
    Pcb b = pcb_from_sheet(p.schematic, store);
    b.parts[0].locked = true;
    const Placement kept = b.parts[0].place;
    // A board smaller than room_for_parts() leaves no room for tracks: keeping its size, arranging refuses and
    // changes nothing. Without keeping it, the board grows.
    Pcb shelves = b;
    const Point room = room_for_parts(b, store);
    shelves.outline.right = shelves.outline.left + room.x * 4 / 5;
    shelves.outline.bottom = shelves.outline.top + room.y * 4 / 5;
    Pcb tight = shelves;
    bool refused = false;
    try {
        arrange_parts(p.schematic, tight, store, 1);
    } catch (const std::exception &e) {
        refused = std::string(e.what()).find("make it about") != std::string::npos;
    }
    CHECK(refused && tight.outline == shelves.outline && tight.parts[1].place.at == shelves.parts[1].place.at);
    CHECK(arrange_parts(p.schematic, tight, store, 1, 254, nullptr, false).grown);
    // The board that pcb_from_sheet() makes has the room already.
    const Box made = b.outline;
    const Arranged a = arrange_parts(p.schematic, b, store, 3);
    CHECK(!a.grown && b.outline == made && a.after < 0.9 * a.before && b.parts[0].place.at == kept.at &&
          b.parts[0].place.rotation == kept.rotation);
    // On a board big enough, the size stays.
    Pcb again = b;
    arrange_parts(p.schematic, again, store, 1);
    CHECK(again.outline == b.outline);
    bool apart = true, inside = true;
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        const Box x = body_of(b.parts[i], store);
        inside &= x.left >= b.outline.left && x.top >= b.outline.top && x.right <= b.outline.right && x.bottom <= b.outline.bottom;
        for (std::size_t k = i + 1; k < b.parts.size(); k++) {
            const Box y = body_of(b.parts[k], store);
            apart &= std::min(x.right, y.right) <= std::max(x.left, y.left) || std::min(x.bottom, y.bottom) <= std::max(x.top, y.top);
        }
    }
    CHECK(apart && inside);
    Project q;
    q.pcb = b;
    q.file = fs::temp_directory_path() / "theseus-arrange-test.theseus";
    q.has_pcb = true;
    q.save();
    Project r;
    r.load(q.file);
    fs::remove(q.file);
    CHECK(r.pcb.parts[0].locked && !r.pcb.parts[1].locked);
    RouteControl quick;
    quick.seconds = 5;
    const Routed all = autoroute(p.schematic, b, store, quick);
    const Netlist sheet = extract_netlist(p.schematic, store);
    CHECK(all.failed.empty() && check_rules(b, store, &sheet).empty());
}

// The router of a whole computer: every connection is laid, it tells how far it got, and a stop keeps the most
// connections it had.
void routing(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "z80-pio-leds.theseus");
    const Pcb placed = pcb_from_sheet(p.schematic, store);
    Pcb whole = placed;
    int calls = 0;
    RouteControl watch;
    watch.seconds = 10; // all is laid in less; the rest of the time only shortens the tracks
    watch.progress = [&](const RouteProgress &) { calls++; };
    const Routed all = autoroute(p.schematic, whole, store, watch);
    CHECK(all.failed.empty() && all.made > 100 && calls > all.made);
    const Netlist sheet = extract_netlist(p.schematic, store);
    CHECK(compare(p.schematic, whole, store).missing.empty() && check_rules(whole, store, &sheet).empty());

    // No track runs on top of another of its net, and hardly any turns by 90 degrees away from pads and vias.
    int over = 0, square = 0;
    const std::vector<PlacedPad> pads = placed_pads(whole, store);
    std::map<std::pair<Point, int>, std::vector<Point>> meet;
    for (std::size_t i = 0; i < whole.tracks.size(); i++) {
        const Track &t = whole.tracks[i];
        meet[{t.a, t.layer}].push_back(t.b), meet[{t.b, t.layer}].push_back(t.a);
        const double dx = t.b.x - t.a.x, dy = t.b.y - t.a.y, l = std::hypot(dx, dy);
        for (std::size_t j = 0; j < i; j++) {
            const Track &x = whole.tracks[j];
            auto along = [&](Point p) { return ((p.x - t.a.x) * dx + (p.y - t.a.y) * dy) / l; };
            auto away = [&](Point p) { return std::abs((p.x - t.a.x) * dy - (p.y - t.a.y) * dx) / l; };
            if (x.layer == t.layer && away(x.a) < 5 && away(x.b) < 5 &&
                std::min(l, std::max(along(x.a), along(x.b))) - std::max(0.0, std::min(along(x.a), along(x.b))) > 20)
                over++;
        }
    }
    for (const auto &[where, ends] : meet) {
        const Point p = where.first;
        if (ends.size() == 2 && (ends[0].x - p.x) * double(ends[1].x - p.x) + (ends[0].y - p.y) * double(ends[1].y - p.y) >= 0 &&
            std::none_of(whole.vias.begin(), whole.vias.end(), [&](const Via &v) { return v.at == p; }) &&
            std::none_of(pads.begin(), pads.end(), [&](const PlacedPad &x) {
                return std::abs(x.at.x - p.x) * 2 <= x.width && std::abs(x.at.y - p.y) * 2 <= x.height;
            }))
            square++;
    }
    CHECK(over == 0 && square <= 8);

    // One track, from a pad or fork to the next, is taken up and only its net laid again.
    const Runs::Run run = Runs(whole, pads).of(false, 0);
    CHECK(!run.tracks.empty() && run.ends.size() == 2);
    Pcb cut = whole;
    for (std::size_t k = run.tracks.size(); k-- > 0;)
        cut.tracks.erase(cut.tracks.begin() + static_cast<std::ptrdiff_t>(run.tracks[k]));
    for (std::size_t k = run.vias.size(); k-- > 0;)
        cut.vias.erase(cut.vias.begin() + static_cast<std::ptrdiff_t>(run.vias[k]));
    const std::vector<Missing> open = compare(p.schematic, cut, store).missing;
    CHECK(open.size() == 1);
    RouteControl one;
    one.seconds = 5;
    one.only = {"no such net"};
    CHECK(autoroute(p.schematic, cut, store, one).made == 0);
    one.only = {open.front().net};
    CHECK(autoroute(p.schematic, cut, store, one).made == 1 && compare(p.schematic, cut, store).missing.empty());

    std::atomic<bool> stop = true; // before it starts: nothing
    RouteControl at_once;
    at_once.stop = &stop;
    Pcb none = placed;
    CHECK(autoroute(p.schematic, none, store, at_once).made == 0 && none.tracks.empty());

    stop = false; // after 40 connections
    RouteControl later;
    later.stop = &stop;
    later.progress = [&](const RouteProgress &r) {
        if (r.laid >= 40)
            stop = true;
    };
    Pcb part = placed;
    const Routed some = autoroute(p.schematic, part, store, later);
    CHECK(some.made >= 40 && some.made < all.made && !part.tracks.empty());
    CHECK(compare(p.schematic, part, store).missing.size() == some.failed.size());
}

// The board goes to an outside router as a Specctra design, and its routes come back from a session.
void specctra(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "../../../tests/pcb/divider.theseus");
    const Netlist sheet = extract_netlist(p.schematic, store);
    p.pcb.rules.classes = {{"Power", 60, 25, {"GND"}}};
    const std::string dsn = dsn_text(p.pcb, store, sheet);
    CHECK(dsn.find("(net \"MID\"") != std::string::npos && dsn.find("(pins R1-2 R2-1)") != std::string::npos);
    CHECK(dsn.find("(class \"Power\" \"GND\"") != std::string::npos && dsn.find("(rule (width 600)") != std::string::npos);
    CHECK(dsn.find("(boundary (path pcb 0") != std::string::npos);
    // Steps of a tenth of a micrometre, y upwards: (161600, -60000) is 16.16, 6 mm on the sheet.
    const std::string ses = R"x((session "x" (routes (resolution um 10) (parser)
        (network_out (net "MID" (wire (path F.Cu 2500 161600 -60000 161600 -85000 180000 -85000))
                                (via "Via[0-1]_700:350_um" 180000 -85000))))))x";
    Pcb b = p.pcb;
    CHECK(read_ses_text(b, ses) == 1);
    CHECK(b.tracks.size() == 2 && b.vias.size() == 1);
    CHECK((b.tracks[0].a == Point{1616, 600} && b.tracks[0].b == Point{1616, 850} && b.tracks[1].b == Point{1800, 850}));
    CHECK(b.tracks[0].width == 25 && b.tracks[0].layer == Front && b.vias[0].at == Point({1800, 850}));
    bool refused = false;
    try {
        read_ses_text(b, "(pcb x)");
    } catch (const std::exception &) {
        refused = true;
    }
    CHECK(refused);
}

// A ground plane joins the pads of its net, keeps away from the others, and is cut by a track across it.
void planes(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "../../../tests/pcb/divider.theseus");
    Pcb &b = p.pcb;
    b.tracks.erase(b.tracks.begin() + 5, b.tracks.end()); // those of GND
    CHECK(compare(p.schematic, b, store).missing.size() == 1);
    b.zones.push_back({"GND", Back});
    Comparison c = compare(p.schematic, b, store);
    CHECK(c.missing.empty() && c.problems.empty());
    CHECK(check_rules(b, store).empty());
    const Netlist sheet = extract_netlist(p.schematic, store);
    const std::vector<ZoneFill> fills = fill_zones(b, store, sheet);
    CHECK(fills.size() == 1 && fills[0].strokes.size() > 4 && fills[0].strokes[0].box && fills[0].strokes[0].dark);
    // The circuit of the board has the plane in it.
    const Netlist board = extract_netlist(b, store, &sheet);
    const auto r2 = board.pin_nets.find({"R2", "2"});
    CHECK(r2 != board.pin_nets.end() && r2->second == "GND");
    // The copper file clears the plane around other nets.
    const fs::path out = fs::current_path() / "planes";
    write_fabrication(b, store, out, "divider", &sheet);
    std::ifstream f(out / "divider-B_Cu.gbr");
    const std::string gerber((std::istreambuf_iterator<char>(f)), {});
    CHECK(gerber.find("%LPC*%") != std::string::npos && gerber.find("G36*") != std::string::npos);
    // Saved and read again.
    p.file = out / "divider.theseus";
    p.save();
    Project q;
    q.load(p.file);
    CHECK(q.pcb.zones.size() == 1 && q.pcb.zones[0].net == "GND" && q.pcb.zones[0].layer == Back);
    // A track of no net across the whole board cuts the plane in two.
    b.tracks.push_back({{b.outline.left + 60, 1250}, {b.outline.right - 60, 1250}, 25, Back});
    c = compare(p.schematic, b, store);
    CHECK(c.missing.size() == 1);
    b.tracks.pop_back();

    // A ring of no net leaves a piece of plane inside that nothing of GND touches: dead copper, which goes.
    auto copper_at = [](const ZoneFill &z, Point at) {
        bool dark = false;
        for (const Stroke &s : z.strokes)
            if (s.box ? s.area.contains(at) : copper::point_line(at, s.a, s.b) <= s.width / 2.0)
                dark = s.dark;
        return dark;
    };
    CHECK(copper_at(fill_zones(b, store, sheet)[0], {1810, 300}));
    const Point ring[] = {{1720, 150}, {1900, 150}, {1900, 450}, {1720, 450}, {1720, 150}};
    for (int i = 0; i < 4; i++)
        b.tracks.push_back({ring[i], ring[i + 1], 25, Back});
    const ZoneFill ringed = fill_zones(b, store, sheet)[0];
    CHECK(!copper_at(ringed, {1810, 300}) && !copper_at(ringed, {1760, 190}) && !copper_at(ringed, {1860, 410}));
    CHECK(copper_at(ringed, {1810, 600}) && copper_at(ringed, {1680, 300})); // the plane outside stays
}

// Texts and references on the silkscreen of each side, in the project file and the Gerber files.
void silkscreen(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "../../../tests/pcb/divider.theseus");
    p.pcb.texts = {{"DIVIDER 1.0", {1000, 300}, 150, 0, Front}, {"UNDER", {1000, 1500}, 100, 1, Back}};
    p.pcb.parts[1].place.mirror = true; // R2 on the back
    p.pcb.names = false; // references only
    const std::vector<SilkText> all = silk_texts(p.pcb, store);
    CHECK(all.size() == 6 && all[0].text == "R1" && all[0].layer == Front && all[1].layer == Back && all[2].text == "VCC");
    CHECK(!strokes_of(all[4]).empty() && box_of(all[4]).right - box_of(all[4]).left > 1000);
    const fs::path out = fs::current_path() / "silkscreen";
    write_fabrication(p.pcb, store, out, "divider");
    auto lines = [&](const char *file) {
        std::ifstream f(out / file);
        const std::string g((std::istreambuf_iterator<char>(f)), {});
        int n = 0;
        for (std::size_t at = g.find("D01*"); at != std::string::npos; at = g.find("D01*", at + 1))
            n++;
        return n;
    };
    CHECK(lines("divider-F_Silkscreen.gbr") > 40 && lines("divider-B_Silkscreen.gbr") > 10);
    p.file = out / "divider.theseus";
    p.save();
    Project q;
    q.load(p.file);
    CHECK(q.pcb.texts.size() == 2 && q.pcb.texts[1].text == "UNDER" && q.pcb.texts[1].rotation == 1 &&
          q.pcb.texts[1].layer == Back && q.pcb.texts[0].size == 150);
}

// A surface mount chip on the back: its pads, paste and place for the machine are on the back.
void underneath(const Library &lib) {
    SymbolStore store(lib);
    Pcb b;
    b.outline = {0, 0, 3000, 2500};
    b.parts.push_back(part("U1", "msp430f1122", {1300, 500}));
    b.parts[0].place.mirror = true;
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    CHECK(pads.size() == 20 && std::all_of(pads.begin(), pads.end(), [](const PlacedPad &p) { return p.back && !p.front; }));
    const fs::path out = fs::current_path() / "underneath";
    fs::remove_all(out);
    const std::vector<std::string> files = write_fabrication(b, store, out, "u");
    CHECK(std::find(files.begin(), files.end(), "u-B_Paste.gbr") != files.end());
    auto text = [&](const char *file) {
        std::ifstream f(out / file);
        return std::string((std::istreambuf_iterator<char>(f)), {});
    };
    CHECK(text("u-B_Paste.gbr").find("D03*") != std::string::npos && text("u-F_Paste.gbr").find("D03*") == std::string::npos);
    CHECK(text("u-F_Cu.gbr").find("D03*") == std::string::npos);
    const std::string positions = text("u-positions.csv");
    CHECK(positions.find("\"U1\",\"msp430f1122\",\"SOIC-20W") != std::string::npos && positions.find(",bottom\n") != std::string::npos);
}

// Test points: round pads without a hole, which get no solder paste and are not mounted by a machine.
void test_points(const Library &lib) {
    SymbolStore store(lib);
    const ModuleInfo &m = lib.info("pad");
    CHECK(m.footprints.size() == 4 && !is_smd(footprint_of(m)) && !is_bare(footprint_of(m)));
    for (std::size_t i = 1; i < m.footprints.size(); i++) {
        const Footprint &f = footprint_of(m, m.footprints[i].footprint);
        CHECK(!f.guessed && f.pads.size() == 1 && is_smd(f) && is_bare(f) && f.pads[0].shape == Pad::Round);
        CHECK(f.pads[0].width == 50 + 50 * static_cast<int>(i) && f.pads[0].height == f.pads[0].width && f.pads[0].number == "1");
    }
    Pcb b;
    b.outline = {0, 0, 3000, 2500};
    for (const auto &[ref, x] : {std::pair{"TP1", 500}, {"TP2", 1500}, {"TP3", 2500}})
        b.parts.push_back(part(ref, "pad", {x, 1000}));
    set_footprint(b.parts[0], store, m.footprints[1].footprint);
    set_footprint(b.parts[1], store, m.footprints[3].footprint);
    b.parts[1].place.mirror = true;
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    CHECK(pads.size() == 3 && pads[0].front && !pads[0].back && !pads[1].front && pads[1].back && pads[2].front && pads[2].back);
    const fs::path out = fs::current_path() / "test-points";
    fs::remove_all(out);
    write_fabrication(b, store, out, "t");
    write_kicad_pcb(b, store, nullptr, out / "t.kicad_pcb");
    auto count = [&](const char *file, const std::string &what) {
        std::ifstream f(out / file);
        const std::string s((std::istreambuf_iterator<char>(f)), {});
        int n = 0;
        for (std::size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1))
            n++;
        return n;
    };
    for (const char *file : {"t-F_Cu.gbr", "t-B_Cu.gbr", "t-F_Mask.gbr", "t-B_Mask.gbr"})
        CHECK(count(file, "D03*") == 2); // one test point and the pad with a hole
    CHECK(count("t-F_Paste.gbr", "D03*") == 0 && count("t-B_Paste.gbr", "D03*") == 0);
    CHECK(count("t.drl", "X") == 1);
    CHECK(count("t-positions.csv", "TP3") == 1 && count("t-positions.csv", "TP1") + count("t-positions.csv", "TP2") == 0);
    CHECK(count("t.kicad_pcb", "smd circle") == 2 && count("t.kicad_pcb", "(layers \"F.Cu\" \"F.Mask\")") == 1);
    CHECK(count("t.kicad_pcb", "(layers \"B.Cu\" \"B.Mask\")") == 1 && count("t.kicad_pcb", "exclude_from_pos_files") == 2);
    // They are chosen by hand: the preference of the board neither takes them nor changes them.
    prefer_packages(b, store, true);
    CHECK(b.parts[0].footprint == m.footprints[1].footprint && b.parts[2].footprint.empty());
    prefer_packages(b, store, false);
    CHECK(b.parts[0].footprint == m.footprints[1].footprint && b.parts[1].footprint == m.footprints[3].footprint);
}

// Holes for screws: parts and copper keep away from their heads, which the checks tell; they go into a drill file of
// their own, the solder mask, the project file, KiCad and Specctra, and planes keep clear of them.
void mounting_holes(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "../led-chaser/led-chaser.theseus");
    Pcb b = pcb_from_sheet(p.schematic, store);
    b.outline.right += 1200, b.outline.bottom += 1200;
    const Box &o = b.outline;
    for (const Point at : {Point{o.left + 400, o.top + 400}, {o.right - 400, o.top + 400}, {o.left + 400, o.bottom - 400},
                           {o.right - 400, o.bottom - 400}})
        b.holes.push_back({at});
    CHECK(b.holes[0].drill == 320 && b.holes[0].clear == 600 && keepout_of(b.holes[0]).right == o.left + 700);
    arrange_parts(p.schematic, b, store, 2);
    bool clear = true;
    for (const PcbPart &x : b.parts)
        for (const Hole &h : b.holes)
            clear &= copper::gap(copper::hole_shape(h), copper::box_shape(body_of(x, store))) >= 0;
    CHECK(clear && b.holes.size() == 4 && b.holes[3].at == Point({o.right - 400, o.bottom - 400}));
    RouteControl quick;
    quick.seconds = 5;
    CHECK(autoroute(p.schematic, b, store, quick).failed.empty());
    const Netlist sheet = extract_netlist(p.schematic, store);
    CHECK(check_rules(b, store, &sheet).empty());
    for (const Track &t : b.tracks)
        for (const Hole &h : b.holes)
            clear &= copper::gap(copper::hole_shape(h), copper::line_shape(t.a, t.b, t.width)) >= b.rules.clearance;
    CHECK(clear);
    auto told = [&](const Pcb &x, const std::string &what) {
        int n = 0;
        for (const Problem &q : check_rules(x, store, &sheet))
            n += q.text.find(what) != std::string::npos;
        return n;
    };
    Pcb bad = b;
    bad.tracks.push_back({b.holes[0].at, b.holes[0].at + Point{200, 0}, 25, Back});
    bad.holes.push_back({{o.left + 100, o.top + 2000}});
    bad.parts[0].place.at = b.holes[1].at;
    CHECK(told(bad, "a track on the back is closer than 0.20 mm to the head of the screw at 4.00, 4.00 mm") == 1);
    CHECK(told(bad, "a hole for a screw is not on the board") == 1 && told(bad, "lies over a hole for a screw") == 1);
    // Saved and read again.
    const fs::path out = fs::current_path() / "mounting-holes";
    fs::remove_all(out);
    fs::create_directories(out);
    b.holes[1].drill = 270, b.holes[1].clear = 500;
    p.pcb = b;
    p.has_pcb = true;
    p.file = out / "holes.theseus";
    p.save();
    Project q;
    q.load(p.file);
    CHECK(q.pcb.holes.size() == 4 && q.pcb.holes[1].at == b.holes[1].at && q.pcb.holes[1].drill == 270 && q.pcb.holes[1].clear == 500);
    // The files for the factory and for KiCad.
    write_fabrication(b, store, out, "t");
    write_kicad_pcb(b, store, &sheet, out / "t.kicad_pcb");
    auto text = [&](const char *file) {
        std::ifstream f(out / file);
        return std::string((std::istreambuf_iterator<char>(f)), {});
    };
    auto count = [&](const char *file, const std::string &what) {
        const std::string s = text(file);
        int n = 0;
        for (std::size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1))
            n++;
        return n;
    };
    CHECK(count("t-NPTH.drl", "T1C2.700") == 1 && count("t-NPTH.drl", "T2C3.200") == 1 && count("t-NPTH.drl", "\nX") == 4);
    CHECK(text("t.drl").find("C3.200") == std::string::npos);
    CHECK(count("t.kicad_pcb", "np_thru_hole") == 4 && count("t.kicad_pcb", "MountingHole:MountingHole_3.2mm_M3") == 3 &&
          count("t.kicad_pcb", "MountingHole_2.7mm_M2.5") == 1);
    CHECK(dsn_text(b, store, sheet).find("(keepout \"\" (circle signal 6000") != std::string::npos);
    // A plane on the back keeps away from the heads.
    b.zones.push_back({"GND", Back});
    const ZoneFill fill = fill_zones(b, store, sheet).at(0);
    auto copper_at = [&](Point at) {
        bool dark = false;
        for (const Stroke &s : fill.strokes)
            if (s.box ? s.area.contains(at) : copper::point_line(at, s.a, s.b) <= s.width / 2.0)
                dark = s.dark;
        return dark;
    };
    CHECK(!copper_at(b.holes[0].at) && !copper_at(b.holes[0].at + Point{300 + b.rules.clearance - 5, 0}));
    fs::remove_all(out);
}

// A module in two packages: pads by name, a pin that one package leaves out, two pins on one pad.
// Parts of several sizes, and connectors.
void connectors(const Library &lib) {
    const SymbolStore store(lib);
    const ModuleInfo &three = lib.info("pin-header-1x03"), &eight = lib.info("pin-header-2x04");
    CHECK(three.family == "pin-header" && three.size == "1x03" && three.default_size == "1x02");
    CHECK(three.pins.size() == 3 && three.pins[2].name == "3" && three.pins[2].number == "3");
    CHECK(three.sized("2x04") == "pin-header-2x04" && eight.pins.size() == 8);
    CHECK(std::count(three.sizes.begin(), three.sizes.end(), "1x01") == 1 && three.sizes.size() == 20 + 19);
    CHECK(footprint_of(three).pads.size() == 3 && footprint_of(eight).pads.size() == 8);
    CHECK(footprint_of(lib.info("pad")).pads.size() == 1);
    // On a protoboard one row plugs in across the strips; two rows stand beside the boards.
    const Package &k = package_of(three);
    CHECK(k.kind == Package::Pins && k.leads.size() == 3 && k.leads[2].at == (Point{508, 0}));
    CHECK(package_of(eight).kind == Package::Beside);
    CHECK(package_of(lib.info("pad")).kind == Package::Pins && package_of(lib.info("pad")).leads.size() == 1);
    // On the sheet the odd pins of two rows are on the left.
    const Symbol &s = store.symbol("pin-header-2x04");
    auto pin = [&](const std::string &n) {
        return std::find_if(s.pins.begin(), s.pins.end(), [&](const SymbolPin &p) { return p.number == n; })->at;
    };
    CHECK(s.pins.size() == 8 && pin("1").x < 0 && pin("2").x > 0 && pin("1").y == pin("2").y && pin("3").y > pin("1").y);
    // In the simulation a connector only joins its nets.
    Simulator sim{{}};
    const Json c{{"theseus", 1},
                 {"components", {{"J1", {{"module", "pin-header-1x02"}}}, {"TP1", {{"module", "pad"}}}}},
                 {"nets", {{"A", Json::array({"J1.1", "TP1.1"})}, {"B", Json::array({"J1.2"})}}}};
    bool loaded = true;
    try {
        load_circuit(c, "", lib, {}, sim);
    } catch (const std::exception &e) {
        std::printf("%s\n", e.what());
        loaded = false;
    }
    CHECK(loaded);

    // A jumper: its shunts join pins, so the nets of those pins are one while it runs.
    const ModuleInfo &three_way = lib.info("jumper-1x03"), &block = lib.info("jumper-2x04");
    CHECK(is_jumper(three_way) && !is_jumper(three) && jumper_pairs(block, "1-2, 7-8") == (std::vector<std::pair<int, int>>{{0, 1}, {6, 7}}));
    CHECK(next_shunts(three_way, "1-2", 1) == "2-3" && next_shunts(three_way, "2-3", 1) == "" && next_shunts(three_way, "", 1) == "1-2");
    CHECK(next_shunts(three_way, "", 2) == "2-3" && next_shunts(three_way, "2-3", 2) == "" && next_shunts(three_way, "2-3", 0) == "1-2");
    CHECK(next_shunts(block, "", 2) == "3-4" && next_shunts(block, "3-4", 3) == "" && next_shunts(block, "5-6", 1) == "1-2,5-6");
    bool refused = false;
    try {
        jumper_pairs(three_way, "1-9");
    } catch (const std::exception &) {
        refused = true;
    }
    CHECK(refused);
    Simulator run{{}};
    const Json selector{
        {"theseus", 1},
        {"components", {{"JP1", {{"module", "jumper-1x03"}, {"params", {{"shunts", "2-3"}}}}},
                        {"JP2", {{"module", "jumper-1x02"}}},
                        {"#VCC", {{"module", "vcc"}}},
                        {"#GND", {{"module", "gnd"}}}}},
        {"nets", {{"A", Json::array({"JP1.1"})}, {"OUT", Json::array({"JP1.2"})}, {"B", Json::array({"JP1.3"})},
                  {"VCC", Json::array({"#VCC.1", "JP2.1"})}, {"X", Json::array({"JP2.2"})}, {"GND", Json::array({"#GND.1"})}}}};
    load_circuit(selector, "", lib, {}, run);
    CHECK(run.find_net("A") >= 0 && run.find_net("B") >= 0 && run.find_net("OUT") < 0);
    CHECK(run.find_net("VCC") >= 0 && run.find_net("X") < 0); // a supply keeps its name
}

// Parts left out of the simulation: they stay in the design, cost nothing, and the pins they join are one net.
void left_out(const Library &lib) {
    const ModuleInfo &gate = lib.info("74ls04"), &guard = lib.info("ds1210");
    CHECK(gate.find_param("simulate") && gate.find_param("simulate")->value == "true" && gate.find_param("joins"));
    CHECK(guard.find_param("simulate")->value == "false" && guard.find_param("joins")->value == "VCCI-VCCO, CE-CEO");
    CHECK(!lib.info("vcc").find_param("simulate") && !lib.info("oscilloscope").find_param("simulate"));
    const auto circuit = [](const Json &u2_params) {
        return Json{{"theseus", 1},
                    {"components", {{"U1", {{"module", "74ls04"}}},
                                    {"U2", {{"module", "ds1210"}, {"params", u2_params}}},
                                    {"X1", {{"module", "oscillator-dip14"}, {"params", {{"simulate", "false"}}}}},
                                    {"#VCC", {{"module", "vcc"}}},
                                    {"#GND", {{"module", "gnd"}}}}},
                    {"nets", {{"VCC", Json::array({"#VCC.1", "U1.VCC", "U2.VCCI", "X1.VCC"})},
                              {"GND", Json::array({"#GND.1", "U1.GND", "U2.GND", "X1.GND"})},
                              {"CLK", Json::array({"X1.OUT", "U1.1A"})},
                              {"SEL", Json::array({"U1.1Y", "U2.CE"})},
                              {"SELO", Json::array({"U2.CEO", "U1.2A"})},
                              {"VOUT", Json::array({"U2.VCCO"})}}}};
    };
    Simulator run{{}};
    const auto warnings = load_circuit(circuit(Json::object()), "", lib, {}, run);
    CHECK(run.find_module("X1") < 0 && run.find_module("U2") < 0 && run.find_module("U1") >= 0);
    CHECK(run.find_net("SEL") >= 0 && run.find_net("SELO") < 0 && run.find_net("VOUT") < 0); // joined
    bool clock_floats = false; // only the oscillator drives U1's input, and it is left out on purpose
    for (const Warning &w : warnings)
        clock_floats |= w.code == std::string("floating-input") && w.message.find("1A") != std::string::npos;
    CHECK(!clock_floats);
    Simulator bad{{}};
    bool refused = false;
    try {
        load_circuit(circuit(Json{{"joins", "VCCI-NOPE"}}), "", lib, {}, bad);
    } catch (const std::exception &e) {
        refused = std::string(e.what()).find("NOPE") != std::string::npos;
    }
    CHECK(refused);
    // The other way: parts that only the simulation has, which the boards leave out.
    CHECK(lib.info("serial-terminal").find_param("board") && lib.info("floppy-drive").find_param("board")->value == "false");
    SymbolStore store(lib);
    Schematic sheet;
    const auto add = [&](const char *ref, const char *module, std::map<std::string, std::string> params = {}) {
        Part &q = sheet.parts.emplace_back();
        q.ref = ref, q.module = module, q.params = std::move(params);
        q.place.at = {static_cast<int>(sheet.parts.size()) * 5080, 0};
    };
    add("R1", "resistor");
    add("TERM1", "serial-terminal", {{"board", "false"}});
    add("FD1", "floppy-drive");
    add("U1", "74ls04", {{"simulate", "false"}}); // only on the boards
    CHECK(!on_boards(sheet.parts[1], store) && !on_boards(sheet.parts[2], store) && on_boards(sheet.parts[3], store));
    const Pcb pcb = with_sheet(sheet, {}, store);
    std::set<std::string> placed;
    for (const PcbPart &q : pcb.parts)
        placed.insert(q.ref);
    CHECK(placed.contains("R1") && placed.contains("U1") && !placed.contains("TERM1") && !placed.contains("FD1"));
    for (const Problem &q : compare(sheet, pcb, store).problems)
        CHECK(q.where != "TERM1" && q.where != "FD1");
    Pcb stray = pcb;
    PcbPart &old = stray.parts.emplace_back(PcbPart{});
    old.ref = "TERM1", old.module = "serial-terminal";
    bool told = false;
    for (const Problem &q : compare(sheet, stray, store).problems)
        told |= q.where == "TERM1" && q.text.find("only in the simulation") != std::string::npos;
    CHECK(told);
    Protoboard proto = with_missing_parts(sheet, {}, store);
    for (const BoardPart &q : proto.parts)
        CHECK(q.ref != "TERM1" && q.ref != "FD1");

    Simulator on{{}};
    load_circuit(circuit(Json{{"simulate", "true"}}), "", lib, {}, on);
    CHECK(on.find_net("SELO") >= 0 && on.find_net("VOUT") >= 0); // a connector then, which joins nothing
}

void packages() {
    const fs::path dir = fs::current_path() / "packages" / "twopack";
    fs::create_directories(dir);
    std::ofstream(dir / "module.json") << R"({"api": 1, "name": "twopack", "behavior": {},
        "kicad": {"footprint": "Package_DIP:DIP-8_W7.62mm"},
        "packages": [{"footprint": "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm", "numbers": {"NC": null, "E": 5, "A": "3", "C": "1"}}],
        "pins": [{"name": "A", "number": 1, "type": "in"}, {"name": "B", "number": 2, "type": "in"},
                 {"name": "C", "number": 3, "type": "in"}, {"name": "GND", "number": 4, "type": "ground"},
                 {"name": "D", "number": 5, "type": "in"}, {"name": "E", "number": 6, "type": "in"},
                 {"name": "NC", "number": 7, "type": "nc"}, {"name": "VCC", "number": 8, "type": "power"}]})";
    fs::create_directories(dir.parent_path() / "plainpack");
    std::ofstream(dir.parent_path() / "plainpack" / "module.json") << R"({"api": 1, "name": "plainpack", "behavior": {},
        "kicad": {"footprint": "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal"},
        "packages": [{"footprint": "Resistor_SMD:R_0805_2012Metric"}],
        "pins": [{"name": "1", "number": 1, "type": "passive"}, {"name": "2", "number": 2, "type": "passive"}]})";
    Library lib;
    lib.scan(dir.parent_path());
    SymbolStore store(lib);
    const ModuleInfo &m = lib.info("twopack");
    CHECK(m.footprints.size() == 2 && m.footprint == "Package_DIP:DIP-8_W7.62mm");
    CHECK(!is_smd(footprint_of(m)) && is_smd(footprint_of(m, m.footprints[1].footprint)));
    CHECK(preferred_footprint(m, true) == m.footprints[1].footprint && preferred_footprint(m, false).empty());
    const ModuleInfo &plain = lib.info("plainpack"); // a second package without a map of pads
    CHECK(is_smd(footprint_of(plain, plain.footprints[1].footprint)) && !is_smd(footprint_of(plain)));
    Pcb b;
    b.parts.push_back(part("U1", "twopack", {1000, 1000}));
    auto pins = [&] {
        std::map<std::string, std::string> out; // pad -> pin
        for (const PlacedPad &p : placed_pads(b, store))
            out[p.pad->number] = p.pin < 0 ? "-" : m.pins[static_cast<std::size_t>(p.pin)].name;
        return out;
    };
    CHECK(pins() == (std::map<std::string, std::string>{{"1", "A"}, {"2", "B"}, {"3", "C"}, {"4", "GND"}, {"5", "D"},
                                                        {"6", "E"}, {"7", "NC"}, {"8", "VCC"}}));
    const Box dip = body_of(b.parts[0], store);
    prefer_packages(b, store, true);
    CHECK(b.smd && b.parts[0].footprint == m.footprints[1].footprint);
    const Netlist joined = extract_netlist(b, store); // D and E share pad 5
    CHECK(joined.pin_nets.at({"U1", "D"}) == joined.pin_nets.at({"U1", "E"}));
    const Box soic = body_of(b.parts[0], store); // the middle stays
    CHECK(std::abs((dip.left + dip.right) - (soic.left + soic.right)) <= 254 &&
          std::abs((dip.top + dip.bottom) - (soic.top + soic.bottom)) <= 254);
    CHECK(pins() == (std::map<std::string, std::string>{{"1", "C"}, {"2", "B"}, {"3", "A"}, {"4", "GND"}, {"5", "D"},
                                                        {"6", "-"}, {"7", "-"}, {"8", "VCC"}}));
    // Wired on the sheet to B, NC has no pad in SOIC-8.
    Schematic s;
    s.parts.push_back(part("U1", "twopack", {1000, 1000}));
    for (const PlacedPin &p : placed_pins(s, store))
        if (p.pin->name == "NC" || p.pin->name == "B")
            s.labels.push_back({"X", p.at});
    auto told = [&] {
        for (const Problem &p : compare(s, b, store).problems)
            if (p.text.find("pin NC is connected") != std::string::npos)
                return true;
        return false;
    };
    CHECK(told());
    prefer_packages(b, store, false);
    CHECK(!b.smd && b.parts[0].footprint.empty() && !told());
}

// The shapes of surface mount packages and two-row headers, as KiCad numbers their pads.
void shapes() {
    static std::deque<ModuleInfo> keep; // footprints are kept by the address of their module
    auto make = [&](const std::string &footprint, int pins) -> const Footprint & {
        ModuleInfo &m = keep.emplace_back();
        m.name = "shape" + std::to_string(keep.size());
        m.footprint = footprint;
        m.footprints.push_back({footprint, {}});
        for (int i = 1; i <= pins; i++)
            m.pins.push_back({"P" + std::to_string(i), std::to_string(i), "passive"});
        return footprint_of(m);
    };
    auto pad = [](const Footprint &f, const std::string &n) {
        return *std::find_if(f.pads.begin(), f.pads.end(), [&](const Pad &p) { return p.number == n; });
    };
    std::ofstream dump(fs::current_path() / "shapes.txt");
    for (const auto &[name, pins, count, smd] :
         {std::tuple<std::string, int, int, bool>{"Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm", 20, 20, true},
          {"Package_SO:SSOP-28_5.3x10.2mm_P0.65mm", 28, 28, true},
          {"Package_SO:SOIC-14_3.9x8.7mm_P1.27mm", 14, 14, true},
          {"Package_QFP:TQFP-32_7x7mm_P0.8mm", 32, 32, true},
          {"Package_QFP:LQFP-44_10x10mm_P0.8mm", 44, 44, true},
          {"Connector_IDC:IDC-Header_2x20_P2.54mm_Vertical", 40, 40, false},
          {"Connector_PinHeader_2.54mm:PinHeader_2x05_P2.54mm_Vertical", 10, 10, false},
          {"Resistor_SMD:R_0805_2012Metric", 2, 2, true}, {"Capacitor_SMD:C_0603_1608Metric", 2, 2, true},
          {"LED_SMD:LED_1206_3216Metric", 2, 2, true}, {"Diode_SMD:D_SOD-123", 2, 2, true},
          {"Diode_SMD:D_SMA", 2, 2, true}, {"Package_TO_SOT_SMD:SOT-23", 3, 3, true},
          {"Package_TO_SOT_SMD:SOT-223-3_TabPin2", 3, 4, true}}) {
        const Footprint &f = make(name, pins);
        CHECK(!f.guessed && static_cast<int>(f.pads.size()) == count && is_smd(f) == smd);
        dump << name;
        for (const Pad &p : f.pads)
            dump << ' ' << p.number << ' ' << p.at.x << ' ' << p.at.y << ' ' << p.width << ' ' << p.height;
        dump << '\n';
    }
    const Footprint &tssop = make("Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm", 20);
    CHECK(pad(tssop, "2").at.y - pad(tssop, "1").at.y == 65 && pad(tssop, "11").at.y == pad(tssop, "10").at.y);
    const Footprint &qfp = make("Package_QFP:TQFP-32_7x7mm_P0.8mm", 32);
    CHECK(pad(qfp, "1").at.x < 0 && pad(qfp, "1").at.y < 0 && pad(qfp, "9").at.y > 0 && pad(qfp, "17").at.x > 0 &&
          pad(qfp, "25").at.y < 0 && pad(qfp, "2").at.y - pad(qfp, "1").at.y == 80);
    const Footprint &dsub = make("Connector_Dsub:DSUB-9_Pins_Horizontal_P2.77x2.84mm_EdgePinOffset4.94mm_Housed_MountingHolesOffset7.48mm", 10);
    CHECK(!dsub.guessed && dsub.pads.size() == 11 && pad(dsub, "6").at.y == pad(dsub, "9").at.y && pad(dsub, "1").at.y == 0);
    const Footprint &jack = make("Connector_BarrelJack:BarrelJack_Horizontal", 3);
    CHECK(!jack.guessed && jack.pads.size() == 3 && pad(jack, "3").at.y > 0);
    const Footprint &idc = make("Connector_IDC:IDC-Header_2x20_P2.54mm_Vertical", 40);
    CHECK(pad(idc, "2").at == (Point{254, 0}) && pad(idc, "3").at == (Point{0, 254}) && pad(idc, "40").at == (Point{254, 4826}));
}

// The board for KiCad: every part, track, via, text and plane, with the nets of the schematic.
void kicad(const Library &lib, const fs::path &folder) {
    SymbolStore store(lib);
    Project p;
    p.load(folder / "../../../tests/pcb/divider.theseus");
    p.pcb.texts = {{"SAY \"HI\"", {1000, 300}, 150, 1, Back}};
    p.pcb.zones = {{"GND", Back}};
    const Netlist sheet = extract_netlist(p.schematic, store);
    const fs::path file = fs::current_path() / "divider.kicad_pcb";
    write_kicad_pcb(p.pcb, store, &sheet, file);
    std::ifstream f(file);
    const std::string k((std::istreambuf_iterator<char>(f)), {});
    auto count = [&](const std::string &what) {
        int n = 0;
        for (std::size_t at = k.find(what); at != std::string::npos; at = k.find(what, at + 1))
            n++;
        return n;
    };
    int depth = 0, lowest = 0;
    bool quoted = false, escaped = false;
    for (const char c : k) {
        if (quoted) {
            quoted = escaped || c != '"';
            escaped = !escaped && c == '\\';
        } else {
            quoted = c == '"';
            depth += c == '(' ? 1 : c == ')' ? -1 : 0;
            lowest = std::min(lowest, depth);
        }
    }
    CHECK(depth == 0 && lowest == 0 && k.starts_with("(kicad_pcb (version 20221018)"));
    CHECK(count("(footprint ") == 4 && count("(pad ") == 6 && count("(segment ") == 7 && count("(via ") == 1);
    CHECK(count("(net_name \"GND\")") == 1 && count("\"MID\")") >= 3 && count("(gr_rect ") == 1);
    CHECK(count("(gr_text \"SAY \\\"HI\\\"\" (at 10 3 90) (layer \"B.SilkS\")") == 1);
    CHECK(count("(fp_text value \"10k\"") == 2 && count("\"Resistor_THT:") == 2);
}

int main(int argc, char **argv) {
    if (argc != 3)
        return 2;
    Library lib;
    lib.scan(argv[1]);
    placement();
    symbols(lib);
    wires(lib);
    files(lib);
    checking(lib, argv[2]);
    boards(lib);
    planes(lib, argv[2]);
    track_editing(lib, argv[2]);
    specctra(lib, argv[2]);
    tightening(lib, argv[2]);
    arranging(lib, argv[2]);
    hand_routing(lib, argv[2]);
    routing(lib, argv[2]);
    silkscreen(lib, argv[2]);
    underneath(lib);
    test_points(lib);
    mounting_holes(lib, argv[2]);
    packages();
    connectors(lib);
    left_out(lib);
    shapes();
    kicad(lib, argv[2]);
    std::printf("%s\n", failures ? "FAILED" : "design ok");
    return failures != 0;
}
