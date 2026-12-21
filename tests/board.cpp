// Random and odd protoboards: everything Theseus says about them is checked against a second, simpler opinion.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <random>
#include <set>

#include "board.h"
#include "project.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

std::mt19937 chance(12345);
int below(int n) { return static_cast<int>(chance() % static_cast<unsigned>(n)); }

// ---------------------------------------------------------------- the second opinion

// What a hole is connected to inside the board, as a text.
std::string strip_text(const Protoboard &b, Point p) {
    for (std::size_t i = 0; i < b.boards.size(); i++) {
        const Board &o = b.boards[i];
        if (!o.has_hole(p))
            continue;
        // Walk over the pieces, from the top or, if it stands, from the right.
        const int along = (o.vertical ? p.y - o.at.y : p.x - o.at.x) / 254;
        int across = (o.vertical ? o.area().right - p.x : p.y - o.at.y) / 254;
        const std::string where = "board" + std::to_string(i);
        for (int piece = 0; piece < 3; piece++) {
            if (!(piece == 0 ? o.first : piece == 1 ? o.strips : o.second))
                continue;
            const int wide = piece == 1 ? 15 : 3;
            if (across < wide) {
                if (piece == 1)
                    return where + (across < 8 ? " upper" : " lower") + std::to_string(along);
                const bool cut = o.columns == 63 && (piece == 0 ? o.split : o.split_second);
                return where + " rail" + std::to_string(piece) + std::to_string(across) + (cut && along > 31 ? " behind" : "");
            }
            across -= wide;
        }
    }
    return std::to_string(p.x) + "," + std::to_string(p.y);
}

using Partition = std::set<std::set<std::string>>; // the pins of every net with at least two

Partition nets_by_hand(const Protoboard &b, const SymbolStore &store) {
    std::map<std::string, std::string> up;
    std::function<std::string(const std::string &)> root = [&](const std::string &x) {
        const auto it = up.find(x);
        return it == up.end() || it->second == x ? x : root(it->second);
    };
    auto join = [&](const std::string &x, const std::string &y) {
        if (const std::string p = root(x), q = root(y); p != q)
            up[p] = q;
    };
    for (const BoardWire &w : b.wires)
        join(strip_text(b, w.points.front()), strip_text(b, w.points.back()));
    for (const BoardPart &x : b.parts)
        for (const PlugPoint &p : plug_points(x, store)) {
            if (p.pin < 0)
                continue;
            const std::string pin = is_supply_symbol(x.module) ? "#" + supply_net(x, store) + ".1"
                                                               : x.ref + "." + store.module(x.module)->pins[p.pin].name;
            join("pin " + pin, strip_text(b, p.at));
        }
    std::map<std::string, std::set<std::string>> nets;
    for (const BoardPart &x : b.parts)
        for (const PlugPoint &p : plug_points(x, store))
            if (p.pin >= 0) {
                const std::string pin = is_supply_symbol(x.module) ? "#" + supply_net(x, store) + ".1"
                                                                   : x.ref + "." + store.module(x.module)->pins[p.pin].name;
                nets[root("pin " + pin)].insert(pin);
            }
    Partition out;
    for (const auto &[name, pins] : nets)
        if (pins.size() > 1)
            out.insert(pins);
    return out;
}

Partition nets_of(const Netlist &n) {
    Partition out;
    for (const auto &[name, pins] : n.circuit.at("nets").items())
        if (pins.size() > 1) {
            std::set<std::string> s;
            for (const auto &p : pins)
                s.insert(p.get<std::string>());
            if (s.size() > 1)
                out.insert(s);
        }
    return out;
}

// One lead per hole, nothing under chips, no board on another, every wire ends somewhere.
std::string disorder(const Protoboard &b, const SymbolStore &store) {
    std::set<int> boards, parts, wires;
    for (std::size_t i = 0; i < b.boards.size(); i++)
        boards.insert(static_cast<int>(i));
    for (std::size_t i = 0; i < b.parts.size(); i++)
        parts.insert(static_cast<int>(i));
    for (std::size_t i = 0; i < b.wires.size(); i++)
        wires.insert(static_cast<int>(i));
    return cannot_place(b, boards, parts, wires, store);
}

void expect_good(const std::string &name, const Schematic &s, const Protoboard &b, const SymbolStore &store) {
    const Comparison c = compare(s, b, store);
    if (!c.problems.empty())
        std::printf("%s: %zu problems, such as %s: %s\n", name.c_str(), c.problems.size(), c.problems[0].where.c_str(),
                    c.problems[0].text.c_str()),
            failures++;
    if (const std::string why = disorder(b, store); !why.empty())
        std::printf("%s: %s\n", name.c_str(), why.c_str()), failures++;
    if (nets_by_hand(b, store) != nets_of(extract_netlist(b, store)))
        std::printf("%s: the netlist is wrong\n", name.c_str()), failures++;
}

// ---------------------------------------------------------------- whole circuits

// Puts a circuit on boards that begin in different states.
void built(const std::string &name, const Schematic &s, const SymbolStore &store) {
    auto all = [&](Protoboard b) { return with_missing_wires(s, with_missing_parts(s, std::move(b), store), store); };
    const Protoboard plain = all({});
    expect_good(name, s, plain, store);

    Protoboard start; // interrupted rails
    start.boards = {{{0, 0}, true, true}};
    expect_good(name + " on split rails", s, all(start), store);
    for (const auto &[preset, text] : kBoardPresets)
        for (bool vertical : {false, true}) {
            if (preset.starts_with("short") && s.parts.size() > 60)
                continue; // a Z80 does fit, but it takes long
            const Protoboard b = all(board_preset(preset, vertical));
            expect_good(name + " on " + preset + (vertical ? ", standing" : ", lying"), s, b, store);
            for (const Board &x : b.boards)
                CHECK(x.vertical == vertical || preset == "bb-105");
            if (preset == "170" && name.find("Z80 SBC") != std::string::npos) // chips that are too long get a large board
                CHECK(std::any_of(b.boards.begin(), b.boards.end(), [](const Board &x) { return x.columns == Board::kColumns; }));
        }

    start.boards = {{{-12 * kPitch, 7 * kPitch}, false}, {{(Board::kWidth - 12) * kPitch, 5 * kPitch}, true, true}}; // side by side
    expect_good(name + " on two boards side by side", s, all(start), store);

    // Nothing is left to do, so nothing is done.
    const Protoboard again = all(plain);
    CHECK(again.parts.size() == plain.parts.size() && again.wires.size() == plain.wires.size() &&
          again.boards.size() == plain.boards.size());

    // Half of it was taken away, and comes back.
    for (int round = 0; round < 4; round++) {
        Protoboard half = plain;
        std::erase_if(half.wires, [](const BoardWire &) { return below(2) == 0; });
        std::erase_if(half.parts, [](const BoardPart &) { return below(3) == 0; });
        std::set<Point> posts; // no wires to instruments that are gone
        for (const BoardPart &x : half.parts)
            for (const PlugPoint &p : plug_points(x, store))
                posts.insert(p.at);
        std::erase_if(half.wires, [&](const BoardWire &w) {
            return (!half.board_at(w.points.front()) && !posts.contains(w.points.front())) ||
                   (!half.board_at(w.points.back()) && !posts.contains(w.points.back()));
        });
        // Wires of parts that are gone may be in the way only if they connect what does not belong together.
        if (!compare(s, half, store).missing.empty() || !compare(s, half, store).parts.empty())
            expect_good(name + " rebuilt", s, all(half), store);
    }

    // Any wire taken away or plugged in elsewhere is noticed exactly when it matters.
    const Partition wanted = nets_by_hand(plain, store);
    const int count = static_cast<int>(plain.wires.size());
    int told = 0;
    for (int round = 0; round < std::min(60, 3 * count); round++) {
        Protoboard b = plain;
        const int i = below(count);
        if (round % 3 == 0) {
            b.wires.erase(b.wires.begin() + i);
        } else {
            const Board &on = b.boards[below(static_cast<int>(b.boards.size()))];
            const auto holes = on.holes();
            Point &end = round & 1 ? b.wires[i].points.front() : b.wires[i].points.back();
            end = holes[below(static_cast<int>(holes.size()))];
            if (!cannot_place(b, {}, {}, {i}, store).empty())
                continue;
        }
        const bool same = nets_by_hand(b, store) == wanted;
        const Comparison c = compare(s, b, store);
        if (same != c.problems.empty())
            std::printf("%s: wire %d, %s\n", name.c_str(), i, same ? "a false alarm" : "a fault was not noticed"), failures++;
        told += !same;
        if (!same && round % 3 == 0)
            CHECK(!c.missing.empty());
    }
    CHECK(told > 0);

    // Resistors and the like may be turned, all at once. Other parts with two leads may not.
    Protoboard turned = plain;
    for (BoardPart &x : turned.parts)
        if (x.module == "resistor" || x.module == "capacitor" || x.module == "inductor")
            std::swap(x.place.at, x.second);
    expect_good(name + " with turned resistors", s, turned, store);
    for (std::size_t i = 0; i < plain.parts.size(); i++)
        if (const std::string &m = plain.parts[i].module; m == "led" || m == "diode" || m == "capacitor-polarized") {
            Protoboard b = plain;
            std::swap(b.parts[i].place.at, b.parts[i].second);
            if (nets_by_hand(b, store) != wanted)
                CHECK(!compare(s, b, store).problems.empty());
        }
}

// ---------------------------------------------------------------- moving things

void moving(const Project &p, const SymbolStore &store) {
    const Protoboard b = with_missing_wires(p.schematic, with_missing_parts(p.schematic, {}, store), store);
    const Partition wanted = nets_by_hand(b, store);
    // An instrument takes the ends of its wires along.
    for (std::size_t i = 0; i < b.parts.size(); i++) {
        if (package_of(*store.module(b.parts[i].module)).kind != Package::Beside)
            continue;
        Items one;
        one.parts = {static_cast<int>(i)};
        CHECK(nets_by_hand(moved(b, one, {-3 * kPitch, -40 * kPitch}, store), store) == wanted);
    }
    // So does a board, also with flat wires that go to the next one.
    for (std::size_t i = 0; i < b.boards.size(); i++) {
        Protoboard x = b;
        for (BoardWire &w : x.wires)
            if (w.points.size() == 2 && w.points[0].x != w.points[1].x && w.points[0].y != w.points[1].y) {
                w.flat = true;
                w.points.insert(w.points.begin() + 1, {w.points[0].x, w.points[1].y});
            }
        Items one;
        one.boards = {static_cast<int>(i)};
        x = moved(x, one, {100 * kPitch, 3 * kPitch}, store);
        CHECK(nets_by_hand(x, store) == wanted && disorder(x, store).empty());
        for (const BoardWire &w : x.wires)
            for (std::size_t k = 1; w.flat && k < w.points.size(); k++)
                CHECK(w.points[k].x == w.points[k - 1].x || w.points[k].y == w.points[k - 1].y);
    }
    // New boards do not land on instruments that stand below.
    Protoboard low;
    low.boards = {Board{}};
    BoardPart psu;
    psu.ref = "PSU9";
    psu.module = "bench-supply";
    psu.place.at = {30 * kPitch, 30 * kPitch};
    low.parts = {psu};
    low = with_missing_parts(p.schematic, low, store);
    CHECK(low.boards.size() > 1 && disorder(low, store).empty());
    // A board cannot be pushed under one either.
    low.boards.resize(1);
    low.parts = {psu};
    Items one;
    one.boards = {0};
    CHECK(!cannot_place(moved(low, one, {0, 20 * kPitch}, store), {0}, {}, {}, store).empty());
}

// ---------------------------------------------------------------- files

// Files with random damage are refused, or they load and can be looked at. They never crash or hang.
void damaged(const fs::path &good, const Library &lib) {
    SymbolStore store(lib);
    Project p;
    p.load(good);
    define(store, p.insides);
    if (!p.has_board) {
        p.board = with_missing_wires(p.schematic, with_missing_parts(p.schematic, {}, store), store);
        p.has_board = true;
    }
    p.file = fs::temp_directory_path() / "theseus-damaged.theseus";
    p.save();
    theseus::Json whole = read_json(p.file);
    using json = theseus::Json;
    const std::vector<json> odd = {nullptr, true, -1, 0, 7, 2147483647, -2147483648LL, 9000000000000LL, 1e300, 0.5, "", "x",
                                   "../../etc", "U1", "#PWR", "z80", "vcc", "led", json::array(), json::object(),
                                   json::array({1}), json::array({2147483647, -2147483647}), json::array({"a", 2})};
    int loaded = 0, refused = 0;
    for (int round = 0; round < 400; round++) {
        json j = whole;
        for (int k = below(3) + 1; k > 0; k--) {
            json *at = &j;
            while (at->is_structured() && !at->empty() && (at == &j || below(8))) {
                auto it = at->begin();
                std::advance(it, below(static_cast<int>(at->size())));
                at = &*it;
            }
            *at = odd[below(static_cast<int>(odd.size()))];
        }
        std::ofstream(p.file) << j;
        Project q;
        try {
            q.load(p.file);
        } catch (const std::exception &) {
            refused++;
            continue;
        }
        loaded++;
        define(store, q.insides);
        for (const View v : {View::Sheet, View::Board})
            if (v == View::Sheet ? q.has_sheet : q.has_board)
                (void)check_design(q, v, store);
        if (!q.has_board)
            continue;
        (void)q.board.bounds(store);
        (void)disorder(q.board, store);
        try {
            (void)strip_nets(q.board, store);
            (void)with_missing_wires(q.schematic, with_missing_parts(q.schematic, q.board, store), store);
        } catch (const std::exception &) {
        }
        q.save(); // and what loads once loads again as the same
        Project r;
        r.load(p.file);
        CHECK(r.board.wires.size() == q.board.wires.size() && r.board.parts.size() == q.board.parts.size());
    }
    const std::string text = whole.dump();
    for (std::size_t cut : {std::size_t(0), std::size_t(1), text.size() / 2, text.size() - 1}) {
        std::ofstream(p.file) << text.substr(0, cut);
        bool broken = false;
        try {
            Project q;
            q.load(p.file);
        } catch (const std::exception &) {
            broken = true;
        }
        CHECK(broken);
    }
    fs::remove(p.file);
    if (loaded < 10 || refused < 20)
        std::printf("%d damaged files loaded, %d were refused\n", loaded, refused), failures++;
}

// ---------------------------------------------------------------- small things that went wrong or could

void corners(const SymbolStore &store) {
    // Nothing at all.
    const Protoboard none;
    CHECK(extract_netlist(none, store).circuit.at("nets").empty() && compare({}, none, store).problems.empty());
    CHECK(with_missing_wires({}, with_missing_parts({}, {}, store), store).wires.empty());
    // Boards next to each other share no holes, and every hole has one name.
    Board a, b{{Board::kWidth * kPitch, 0}, false}, c{{0, Board::kHeight * kPitch}, true};
    std::set<Point> seen;
    for (const Board &x : {a, b, c}) {
        std::map<std::string, int> names;
        for (Point p : x.holes()) {
            CHECK(seen.insert(p).second);
            names[x.name(p)]++;
            CHECK(x.has_hole(x.strip(p)) && x.strip(x.strip(p)) == x.strip(p));
        }
        for (const auto &[name, n] : names)
            CHECK(n == 1 || name.find("rail") != std::string::npos);
    }
    CHECK(seen.size() == 3 * 830);
    CHECK(!a.has_hole({127, 1270}) && !a.has_hole({-254, 1270}) && !a.has_hole({254, 3 * 254}));

    // Every board that can be bought, with the holes it should have.
    const std::map<std::string, std::size_t> holes_of = {{"830", 830}, {"400", 400}, {"170", 170}, {"strip", 630}, {"short strip", 300},
                                                         {"rail", 100}, {"short rail", 50}, {"bb-105", 4 * 630 + 7 * 100}};
    for (const auto &[name, text] : kBoardPresets)
        for (bool vertical : {false, true}) {
            const Protoboard p = board_preset(name, vertical);
            std::set<Point> all;
            for (const Board &o : p.boards) {
                for (Point h : o.holes()) {
                    CHECK(all.insert(h).second && o.has_hole(h) && o.strip(o.strip(h)) == o.strip(h) && o.area().contains(h));
                    const Point l = o.local(h);
                    CHECK(o.hole(l.x / kPitch, l.y / kPitch) == h);
                }
                // Looking at every hole of the area finds the same ones.
                std::size_t n = 0, lines = 0;
                for (int px = o.area().left; px <= o.area().right; px += kPitch)
                    for (int py = o.area().top; py <= o.area().bottom; py += kPitch)
                        n += o.has_hole({px, py});
                CHECK(n == o.holes().size());
                for (const Board::Line &l : o.lines()) {
                    lines += l.holes.size();
                    for (Point h : l.holes)
                        CHECK(o.strip(h) == o.strip(l.holes[0]) && o.rail_at(h) &&
                              o.name(h).find(l.plus ? "+ rail" : "- rail") != std::string::npos);
                }
                CHECK(lines == (o.holes().size() - (o.strips ? std::size_t(o.columns) * 10 : 0)));
            }
            CHECK(all.size() == holes_of.at(name) && disorder(p, store).empty());
        }
    // On a board that stands, a is at the left, column 1 at the top, and + at the right of each rail.
    Board up;
    up.vertical = true;
    CHECK(up.name({5 * kPitch, kPitch}) == "a1" && up.name({16 * kPitch, 63 * kPitch}) == "j63");
    CHECK(up.name({2 * kPitch, 3 * kPitch}) == "left + rail" && up.name({19 * kPitch, 3 * kPitch}) == "right - rail");

    // All of them come back from a file as they were.
    Project kept;
    kept.name = "Boards";
    kept.has_sheet = false;
    kept.has_board = true;
    for (const auto &[name, text] : kBoardPresets)
        for (bool vertical : {false, true}) {
            kept.board = board_preset(name, vertical);
            kept.board.boards[0].split = vertical;
            kept.board.boards[0].split_second = !vertical && kept.board.boards[0].second;
            kept.file = fs::temp_directory_path() / "theseus-boards.theseus";
            kept.save();
            Project back;
            back.load(kept.file);
            CHECK(back.board.boards.size() == kept.board.boards.size() && back.board.parts.size() == kept.board.parts.size());
            for (std::size_t i = 0; i < std::min(back.board.boards.size(), kept.board.boards.size()); i++) {
                const Board &x = back.board.boards[i], &y = kept.board.boards[i];
                CHECK(x.at == y.at && x.split == (y.split && y.first) && x.split_second == (y.split_second && y.second) && x.columns == y.columns &&
                      x.vertical == y.vertical && x.group == y.group && x.holes() == y.holes());
            }
        }
    fs::remove(kept.file);

    // Boards snap to each other, go together, and can be taken apart.
    Protoboard two;
    two.boards = {up, up};
    two.boards[1].at = {23 * kPitch, 2 * kPitch};
    const Point snap = towards_neighbours(two, {1});
    CHECK((snap == Point{-2 * kPitch, -2 * kPitch}));
    two.boards[1].at = two.boards[1].at + snap;
    snap_together(two, {1});
    CHECK(two.boards[0].group && two.boards[0].group == two.boards[1].group && snapped_together(two, {0}).size() == 2);
    two.boards[1].at.x += 50 * kPitch;
    CHECK(towards_neighbours(two, {1}) == Point{});
    for (const auto &[name, text] : kBoardPresets) {
        const Protoboard p = board_preset(name, true);
        std::set<Point> before, after;
        for (const Board &o : p.boards)
            for (Point h : o.holes())
                before.insert(h);
        Protoboard q = p;
        for (int i = static_cast<int>(p.boards.size()) - 1; i >= 0; i--)
            q = taken_apart(q, i);
        for (const Board &o : q.boards) {
            CHECK(o.first + o.strips + o.second == 1);
            for (Point h : o.holes()) {
                after.insert(h);
                CHECK(p.board_at(h)->name(h).back() == o.name(h).back());
            }
        }
        CHECK(before == after && disorder(q, store).empty());
    }

    // A chip cannot stand with one row on each of two strips. A resistor can.
    Protoboard gap;
    gap.boards = {up, up};
    gap.boards[0].first = gap.boards[1].first = gap.boards[0].second = gap.boards[1].second = false;
    gap.boards[1].at.x = gap.boards[0].area().right;
    BoardPart chip;
    chip.ref = "U1";
    chip.module = "2764"; // its rows are six holes apart
    chip.place = {gap.boards[0].hole(3, 5), 3, false}; // row j of the left one
    gap.parts = {chip};
    CHECK(cannot_place(gap, {}, {0}, {}, store).find("two boards") != std::string::npos);
    chip.module = "resistor";
    chip.place = {gap.boards[0].hole(3, 5), 0, false};
    chip.second = gap.boards[1].hole(3, 16);
    gap.parts = {chip};
    CHECK(cannot_place(gap, {}, {0}, {}, store).empty());

    // Wires: corners follow the ends, segments can be pushed aside, and lengths.
    BoardWire w3{{{0, 0}, {2540, 0}, {2540, 2540}}, true, "red"};
    CHECK(std::abs(length_mm(w3) - (50.8 - 0.4292 * kBend)) < 0.01);
    BoardWire w5 = bent(w3, 0, {77, 508});
    CHECK((w5.points == std::vector<Point>{{0, 0}, {0, 508}, {2540, 508}, {2540, 2540}}));
    CHECK((bent(w5, 1, {0, -508}).points == w3.points));
    w5.points.back() = {3048, 3048};
    straighten(w5);
    CHECK((w5.points == std::vector<Point>{{0, 0}, {0, 508}, {3048, 508}, {3048, 3048}}));
    BoardWire straight{{{0, 0}, {2540, 0}}, true, "red"};
    CHECK((bent(straight, 0, {0, 254}).points == std::vector<Point>{{0, 0}, {0, 254}, {2540, 254}, {2540, 0}}));
    CHECK((jumper_mm({{{0, 0}, {2540, 0}}, false, "red"}) == 100 && jumper_mm({{{0, 0}, {16000, 0}}, false, "red"}) == 200));
    Protoboard cuts;
    cuts.boards = {Board{}};
    cuts.wires = {{{{254, 12 * 254}, {10 * 254, 12 * 254}}, true, "red"}, {{{254, 13 * 254}, {10 * 254, 13 * 254}}, true, "red"},
                  {{{254, 14 * 254}, {20 * 254, 14 * 254}}, true, "black"}, {{{508, 14 * 254}, {20 * 254, 15 * 254}}, false, "red"}};
    const auto list = cut_list(cuts);
    CHECK(list.size() == 2 && list[0].places.size() == 2 && list[0].visible == 23 && list[0].cut == 37 && list[0].places[0] == "e1 - e10");

    Protoboard x;
    x.boards = {a, {{Board::kWidth * kPitch - kPitch, 0}, false}};
    CHECK(!disorder(x, store).empty()); // one hole too close
    x.boards = {a};

    // A problem that only the hands would notice is told by the design check.
    Project p;
    p.has_sheet = false;
    p.has_board = true;
    p.board.boards = {a};
    BoardWire w{{a.holes()[200], {-5 * kPitch, -5 * kPitch}}, false, "red"};
    p.board.wires = {w};
    CHECK(!check_design(p, View::Board, store).empty()); // it ends in the air
    p.board.wires = {{{a.holes()[200], a.holes()[300]}, false, "red"}, {{a.holes()[200], a.holes()[400]}, false, "red"}};
    CHECK(!check_design(p, View::Board, store).empty()); // two wires in one hole
    p.board.wires.pop_back();
    CHECK(check_design(p, View::Board, store).empty());

    // A wire from a strip to itself, and two wires side by side, change nothing.
    Protoboard y;
    y.boards = {a};
    BoardPart r;
    r.ref = "R1";
    r.module = "resistor";
    r.place.at = {10 * kPitch, 12 * kPitch};
    r.second = {15 * kPitch, 12 * kPitch};
    y.parts = {r};
    y.wires = {{{{10 * kPitch, 13 * kPitch}, {10 * kPitch, 14 * kPitch}}, false, "red"}};
    CHECK(nets_of(extract_netlist(y, store)).empty() && nets_by_hand(y, store).empty());
    // Two parts with one name are refused, and so is an unknown part.
    y.parts.push_back(r);
    for (const char *module : {"resistor", "no-such-part"}) {
        y.parts.back().module = module;
        bool refused = false;
        try {
            extract_netlist(y, store);
        } catch (const std::exception &) {
            refused = true;
        }
        CHECK(refused);
        CHECK(y.bounds(store).right > 0);
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3)
        return 2;
    Library lib;
    lib.scan(argv[1]);
    const SymbolStore store(lib);
    corners(store);
    std::set<fs::path> files;
    for (const auto &f : fs::recursive_directory_iterator(argv[2]))
        if (f.path().extension() == ".theseus")
            files.insert(f.path());
    CHECK(files.size() > 10);
    for (const fs::path &f : files) {
        Project p;
        p.load(f);
        if (p.has_sheet && p.insides.empty()) // the chips in the others cannot be plugged in
            built(p.name, p.schematic, store);
        if (p.name == "led-chaser" || f.stem() == "z80-pio-leds")
            moving(p, store);
        if (f.stem() == "led-chaser" || f.stem() == "voltage-regulators" || f.stem() == "address-decoder")
            damaged(f, lib);
    }
    std::printf("%s\n", failures ? "FAILED" : "boards ok");
    return failures != 0;
}
