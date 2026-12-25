// SPDX-License-Identifier: AGPL-3.0-or-later
#include "board.h"
#include "subcircuit.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <regex>
#include <stdexcept>

#include "netlist.h"

namespace theseus {

const std::vector<std::string> kWireColours = {"red",  "black",  "green", "yellow", "blue",
                                               "orange", "white", "purple", "grey", "brown"};

namespace {

constexpr int kMiddle = 32; // first column behind the interruption of a split rail

// Groups of five holes, ten on a long rail and five on a short one.
bool rail_column(int c, int columns) {
    const int from = columns == Board::kColumns ? 3 : 1, to = columns == Board::kColumns ? 61 : 29;
    return c >= from && c <= to && (c - from) % 6 != 5;
}
bool is_rail(int row) { return row <= 2 || row >= 19; }

Point pitches(int x, int y) { return {x * kPitch, y * kPitch}; }

bool on_pitch(Point p) { return p.x % kPitch == 0 && p.y % kPitch == 0; }

long long distance(Point a, Point b) { return static_cast<long long>(std::abs(a.x - b.x)) + std::abs(a.y - b.y); }

bool overlap(const Box &a, const Box &b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

Box turned_box(const Placement &p, const Box &b) {
    Box out = Box::around(p.apply({b.left, b.top}));
    out.include(p.apply({b.right, b.bottom}));
    return out;
}

} // namespace

// ---------------------------------------------------------------- boards

Point Board::hole(int c, int r) const {
    const int y = r < kRail ? r : r < kRail + kStrip ? r - kRail * !first : r - kRail * !first - kStrip * !strips;
    return at + (vertical ? pitches(height() - y, c) : pitches(c, y));
}

Point Board::local(Point p) const {
    const Point d = p - at;
    const int x = vertical ? d.y : d.x;
    int y = vertical ? height() * kPitch - d.x : d.y;
    if (!first)
        y += kRail * kPitch;
    if (!strips && y >= kRail * kPitch)
        y += kStrip * kPitch;
    return {x, y};
}

bool Board::has_hole(Point p) const {
    const Box a = area();
    if (!on_pitch(p - at) || p.x <= a.left || p.x >= a.right || p.y <= a.top || p.y >= a.bottom)
        return false;
    const Point d = local(p);
    const int c = d.x / kPitch, r = d.y / kPitch;
    if (r == 1 || r == 2 || r == 19 || r == 20)
        return rail_column(c, columns);
    return c >= 1 && c <= columns && ((r >= kTop && r < kTop + 5) || (r >= kBottom && r < kBottom + 5));
}

Point Board::strip(Point p) const {
    const Point d = local(p);
    const int c = d.x / kPitch, r = d.y / kPitch;
    if (is_rail(r)) {
        const bool cut = columns == kColumns && (r <= 2 ? split : split_second);
        return hole(cut && c >= kMiddle ? 33 : columns == kColumns ? 3 : 1, r);
    }
    return hole(c, r >= kBottom ? kBottom : kTop);
}

std::vector<Point> Board::holes() const {
    std::vector<Point> out;
    for (int r = 1; r < kHeight; r++)
        if (r < kRail ? first : r < kRail + kStrip ? strips : second)
            for (int c = 1; c <= columns; c++)
                if (const Point p = hole(c, r); has_hole(p))
                    out.push_back(p);
    return out;
}

std::string Board::name(Point hole) const {
    const Point d = local(hole);
    const int c = d.x / kPitch, r = d.y / kPitch;
    if (is_rail(r)) {
        const bool one = r <= 2;
        std::string s = !strips ? "" : vertical ? (one ? "right " : "left ") : (one ? "top " : "bottom ");
        s += std::string(r == 1 || r == 19 ? "+" : "-") + " rail";
        if (columns == kColumns && (one ? split : split_second))
            s += vertical ? (c < kMiddle ? ", upper half" : ", lower half") : (c < kMiddle ? ", left" : ", right");
        return s;
    }
    return std::string(1, r >= kBottom ? static_cast<char>('e' - (r - kBottom)) : static_cast<char>('j' - (r - kTop))) +
           std::to_string(c);
}

std::optional<int> Board::rail_at(Point p) const {
    const Box a = area();
    if (p.x < a.left || p.x > a.right || p.y < a.top || p.y > a.bottom)
        return {};
    const int y = local(p).y;
    if (first && y < kRail * kPitch)
        return 0;
    return second && y > (kRail + kStrip) * kPitch ? std::optional(1) : std::nullopt;
}

std::vector<Board::Line> Board::lines() const {
    std::vector<Line> out;
    for (int r : {1, 2, 19, 20}) {
        if (r < kRail ? !first : !second)
            continue;
        std::map<Point, Line> halves;
        for (int c = 1; c <= columns; c++)
            if (rail_column(c, columns)) {
                const Point p = hole(c, r), head = strip(p);
                Line &l = halves[head];
                l.plus = r == 1 || r == 19;
                l.turned = head != hole(columns == kColumns ? 3 : 1, r);
                l.holes.push_back(p);
            }
        for (bool behind : {false, true})
            for (auto &[head, l] : halves)
                if (l.turned == behind)
                    out.push_back(l);
    }
    return out;
}

const Board *Protoboard::board_at(Point p) const {
    for (const Board &b : boards)
        if (b.has_hole(p))
            return &b;
    return nullptr;
}

std::string Protoboard::hole_name(Point p) const {
    int number = 0;
    const Board *on = board_at(p);
    if (!on)
        return {};
    for (const Board &x : boards) {
        number++;
        if (&x == on)
            break;
    }
    return (boards.size() > 1 ? "board " + std::to_string(number) + " " : "") + on->name(p);
}

Box Protoboard::bounds(const SymbolStore &store) const {
    std::optional<Box> b;
    auto add = [&](const Box &x) {
        if (!b)
            b = x;
        b->include({x.left, x.top});
        b->include({x.right, x.bottom});
    };
    for (const Board &x : boards)
        add(x.area());
    for (const BoardPart &p : parts)
        add(body_of(p, store));
    for (const BoardWire &w : wires)
        for (Point p : w.points)
            add(Box::around(p));
    for (const Note &n : notes)
        add(Box::around(n.at));
    return b.value_or(Box{});
}

// ---------------------------------------------------------------- boards that can be bought

const std::vector<std::pair<std::string, std::string>> kBoardPresets = {
    {"830", "830 points"},
    {"400", "400 points"},
    {"170", "170 points"},
    {"bb-105", "BB-105: 4 strips, 7 rails, posts"},
    {"strip", "Terminal strip, 63 columns"},
    {"short strip", "Terminal strip, 30 columns"},
    {"rail", "Power rail, long"},
    {"short rail", "Power rail, short"},
};

Protoboard board_preset(const std::string &name, bool vertical) {
    Protoboard p;
    Board b;
    b.vertical = vertical;
    if (name != "bb-105") {
        if (name == "400" || name.starts_with("short"))
            b.columns = Board::kShort;
        if (name == "170")
            b.columns = Board::kMini;
        if (name == "170" || name.ends_with("strip"))
            b.first = b.second = false;
        if (name.ends_with("rail"))
            b.strips = b.second = false;
        b.at = pitches(-(vertical ? b.height() : b.length()) / 2, -(vertical ? b.length() : b.height()) / 2);
        p.boards = {b};
        return p;
    }
    // Standing, with the rails beside every strip, and two more lying across them.
    b.vertical = true;
    b.group = 1;
    b.split = b.split_second = true;
    Board rail = b;
    rail.strips = rail.second = false;
    p.boards.push_back(rail);
    b.second = false;
    for (int i = 0; i < 4; i++) {
        b.at = pitches(Board::kRail + i * (Board::kRail + Board::kStrip), 0);
        p.boards.push_back(b);
    }
    rail.vertical = false;
    for (int i : {2, 1}) {
        rail.at = pitches(5, -i * Board::kRail);
        p.boards.push_back(rail);
    }
    const std::pair<const char *, const char *> posts[] = {{"VA", "red"}, {"VB", "blue"}, {"VC", "green"}, {"COM", "black"}};
    const int wide = 5 * Board::kRail + 4 * Board::kStrip;
    for (int i = 0; i < 4; i++) {
        BoardPart x;
        x.ref = posts[i].first;
        x.module = "binding-post";
        x.params["colour"] = posts[i].second;
        x.place.at = pitches(40 + 10 * i, -14);
        x.second = x.place.at;
        p.parts.push_back(x);
    }
    if (!vertical) { // all of it turned back
        for (Board &x : p.boards) {
            const Box a = x.area();
            x.at = {a.top, wide * kPitch - a.right};
            x.vertical = !x.vertical;
        }
        for (BoardPart &x : p.parts)
            x.place.at = x.second = {x.place.at.y, wide * kPitch - x.place.at.x};
    }
    const Point middle = vertical ? pitches(wide / 2, 25) : pitches(25, wide / 2);
    for (Board &x : p.boards)
        x.at = x.at - middle;
    for (BoardPart &x : p.parts)
        x.place.at = x.second = x.place.at - middle;
    return p;
}

bool is_hardware(const ModuleInfo &m) { return m.behavior.is_object() && m.behavior.value("hardware", false); }

namespace {

bool touch(const Box &a, const Box &b) {
    const bool beside = (a.right == b.left || b.right == a.left) && a.top < b.bottom && b.top < a.bottom;
    const bool above = (a.bottom == b.top || b.bottom == a.top) && a.left < b.right && b.left < a.right;
    return beside || above;
}

} // namespace

std::set<int> snapped_together(const Protoboard &b, const std::set<int> &boards) {
    std::set<int> out = boards;
    for (int i : boards)
        for (int j = 0; j < static_cast<int>(b.boards.size()); j++)
            if (b.boards[i].group && b.boards[i].group == b.boards[j].group)
                out.insert(j);
    return out;
}

std::set<int> hardware_of(const Protoboard &b, const std::set<int> &boards, const SymbolStore &store) {
    std::set<int> out;
    for (int i = 0; i < static_cast<int>(b.parts.size()); i++) {
        const ModuleInfo *m = store.module(b.parts[i].module);
        if (!m || !is_hardware(*m))
            continue;
        const Point p = b.parts[i].place.at;
        int nearest = -1;
        double least = 0;
        for (int j = 0; j < static_cast<int>(b.boards.size()); j++) {
            const Box a = b.boards[j].area();
            const double far = std::hypot(std::max({a.left - p.x, 0, p.x - a.right}), std::max({a.top - p.y, 0, p.y - a.bottom}));
            if (nearest < 0 || far < least) {
                nearest = j;
                least = far;
            }
        }
        if (boards.contains(nearest))
            out.insert(i);
    }
    return out;
}

void snap_together(Protoboard &b, const std::set<int> &boards) {
    for (int i : boards)
        for (int j = 0; j < static_cast<int>(b.boards.size()); j++) {
            Board &x = b.boards[i], &y = b.boards[j];
            if (i == j || (x.group && x.group == y.group) || !touch(x.area(), y.area()))
                continue;
            int next = 1;
            for (const Board &o : b.boards)
                next = std::max(next, o.group + 1);
            const int was = y.group, mine = x.group ? x.group : next;
            x.group = y.group = mine;
            if (was)
                for (Board &o : b.boards)
                    if (o.group == was)
                        o.group = mine;
        }
}

Point towards_neighbours(const Protoboard &b, const std::set<int> &moving) {
    constexpr int kReach = 3 * kPitch;
    std::optional<Point> best;
    auto size = [](Point p) { return std::abs(p.x) + std::abs(p.y); };
    for (int i : moving)
        for (int j = 0; j < static_cast<int>(b.boards.size()); j++) {
            if (moving.contains(j))
                continue;
            const Box a = b.boards[i].area(), o = b.boards[j].area();
            auto align = [](int a1, int a2, int o1, int o2) { // the ends of their sides
                for (int d : {o1 - a1, o2 - a2, o2 - a1, o1 - a2})
                    if (std::abs(d) <= kReach)
                        return d;
                return 0;
            };
            auto offer = [&](Point d) {
                if (std::abs(d.x) <= kReach && std::abs(d.y) <= kReach && (!best || size(d) < size(*best)))
                    best = d;
            };
            if (a.top < o.bottom && o.top < a.bottom)
                for (int dx : {o.right - a.left, o.left - a.right})
                    offer({dx, align(a.top, a.bottom, o.top, o.bottom)});
            if (a.left < o.right && o.left < a.right)
                for (int dy : {o.bottom - a.top, o.top - a.bottom})
                    offer({align(a.left, a.right, o.left, o.right), dy});
        }
    return best.value_or(Point{});
}

Protoboard taken_apart(const Protoboard &from, int board) {
    Protoboard b = from;
    const Board whole = b.boards[board];
    std::vector<Board> pieces;
    for (int k = 0; k < 3; k++) {
        if (!(k == 0 ? whole.first : k == 1 ? whole.strips : whole.second))
            continue;
        Board x = whole;
        x.strips = k == 1;
        x.first = k != 1;
        x.second = false;
        x.split = k == 2 ? whole.split_second : whole.split;
        x.split_second = false;
        x.group = 0;
        // Its first hole stays where it was.
        const int row = k == 0 ? 1 : k == 1 ? Board::kTop : 19, own = k == 1 ? Board::kTop : 1;
        x.at = whole.at + (whole.hole(3, row) - x.hole(3, own));
        pieces.push_back(x);
    }
    b.boards.erase(b.boards.begin() + board);
    b.boards.insert(b.boards.begin() + board, pieces.begin(), pieces.end());
    return b;
}

// ---------------------------------------------------------------- wires

namespace {

void drop_needless_corners(std::vector<Point> &p) {
    for (std::size_t k = 1; k + 1 < p.size();)
        if (p[k] == p[k - 1] || p[k] == p[k + 1] || (p[k - 1].x == p[k].x && p[k].x == p[k + 1].x) ||
            (p[k - 1].y == p[k].y && p[k].y == p[k + 1].y))
            p.erase(p.begin() + static_cast<std::ptrdiff_t>(k));
        else
            k++;
}

} // namespace

void straighten(BoardWire &w) {
    if (!w.flat || w.points.size() < 2)
        return;
    auto &p = w.points;
    auto slanted = [&](std::size_t k) { return p[k].x != p[k - 1].x && p[k].y != p[k - 1].y; };
    if (p.size() > 2) { // the corner beside the end keeps the direction of the next piece
        if (slanted(1))
            p[1] = p[1].x == p[2].x ? Point{p[1].x, p[0].y} : Point{p[0].x, p[1].y};
        if (const std::size_t n = p.size() - 1; slanted(n))
            p[n - 1] = p[n - 1].x == p[n - 2].x ? Point{p[n - 1].x, p[n].y} : Point{p[n].x, p[n - 1].y};
    }
    for (std::size_t k = 1; k < p.size(); k++)
        if (slanted(k)) {
            const Point a = p.front(), b = p.back();
            p = {a, b};
            if (a.x != b.x && a.y != b.y)
                p.insert(p.begin() + 1, {a.x, b.y});
            break;
        }
    drop_needless_corners(p);
}

BoardWire bent(const BoardWire &w, std::size_t segment, Point by) {
    BoardWire out = w;
    const Point a = w.points.at(segment), b = w.points.at(segment + 1);
    const Point push = a.y == b.y ? Point{0, by.y} : Point{by.x, 0};
    out.points.assign(w.points.begin(), w.points.begin() + static_cast<std::ptrdiff_t>(segment) + (segment == 0));
    out.points.push_back(a + push);
    out.points.push_back(b + push);
    const bool last = segment + 2 == w.points.size();
    out.points.insert(out.points.end(), w.points.begin() + static_cast<std::ptrdiff_t>(segment) + (last ? 1 : 2), w.points.end());
    drop_needless_corners(out.points);
    return out;
}

double length_mm(const BoardWire &w) {
    double sum = 0;
    for (std::size_t k = 1; k < w.points.size(); k++)
        sum += std::hypot(w.points[k].x - w.points[k - 1].x, w.points[k].y - w.points[k - 1].y) / 100;
    if (w.flat && w.points.size() > 2) // round bends are shorter than corners
        sum -= static_cast<double>(w.points.size() - 2) * (2 - M_PI / 2) * kBend;
    return std::max(sum, 0.0);
}

int jumper_mm(const BoardWire &w) {
    const double needed = length_mm(w) * 1.15 + 15; // up, over and down again
    for (int size : {100, 200, 300, 400, 500})
        if (needed <= size)
            return size;
    return static_cast<int>(std::ceil(needed / 100)) * 100;
}

std::vector<CutLine> cut_list(const Protoboard &b, double bare_end) {
    std::map<std::tuple<int, int, int>, CutLine> lines; // by kind, colour and length
    for (const BoardWire &w : b.wires) {
        if (!w.flat || w.points.size() < 2)
            continue;
        const int visible = static_cast<int>(std::lround(length_mm(w)));
        const int cut = static_cast<int>(std::lround(length_mm(w) + 2 * bare_end));
        const int colour = static_cast<int>(std::find(kWireColours.begin(), kWireColours.end(), w.colour) - kWireColours.begin());
        CutLine &l = lines[{colour, cut, visible}];
        l.colour = w.colour;
        l.visible = visible;
        l.cut = cut;
        auto name = [&](Point p) {
            const std::string n = b.hole_name(p);
            return n.empty() ? "post" : n;
        };
        l.places.push_back(name(w.points.front()) + " - " + name(w.points.back()));
    }
    std::vector<CutLine> out;
    for (auto &[key, l] : lines)
        out.push_back(std::move(l));
    return out;
}

// ---------------------------------------------------------------- packages

namespace {

Package make_package(const ModuleInfo &m) {
    static const std::regex kDip(R"(DIP-(\d+)_W([\d.]+)mm)"), kPitchText(R"(_P([\d.]+)mm)"), kSoic(R"(SOIC-(\d+))");
    Package p;
    const std::string &f = m.footprint;
    std::smatch found;
    if (const auto h = m.behavior.find("protoboard"); h != m.behavior.end()) {
        // "pins": numbers along the header; "down": the header runs downwards from pin 1, otherwise to the right;
        // "boards": by value of "param", or "board": {"size": [w, h], "pin1": [x, y], "window": [l, t, r, b]} in mm.
        p.kind = Package::Header;
        p.name = "module";
        const bool down = h->value("down", false);
        int i = 0;
        for (const auto &n : h->at("pins"))
            p.leads.push_back({n.is_string() ? n.get<std::string>() : std::to_string(n.get<int>()), down ? pitches(0, i++) : pitches(i++, 0)});
        // "more": further headers, each with its "pins" and the place of its first one, "at": [x, y] in pitches from pin 1.
        for (const auto &more : h->value("more", theseus::Json::array())) {
            const int x = more.at("at")[0], y = more.at("at")[1];
            const bool its_down = more.value("down", down);
            int j = 0;
            for (const auto &n : more.at("pins")) {
                p.leads.push_back({n.is_string() ? n.get<std::string>() : std::to_string(n.get<int>()),
                                   its_down ? pitches(x, y + j) : pitches(x + j, y)});
                j++;
            }
        }
        auto mm = [](const theseus::Json &v) { return static_cast<int>(std::lround(v.get<double>() * 100)); };
        auto board = [&](const theseus::Json &b) {
            const int x = mm(b.at("pin1")[0]), y = mm(b.at("pin1")[1]);
            const Box body{-x, -y, mm(b.at("size")[0]) - x, mm(b.at("size")[1]) - y};
            const auto &w = b.at("window");
            return std::pair{body, Box{mm(w[0]) - x, mm(w[1]) - y, mm(w[2]) - x, mm(w[3]) - y}};
        };
        p.param = h->value("param", "");
        const theseus::Json boards = h->value("boards", theseus::Json::object());
        for (const auto &[value, b] : boards.items())
            std::tie(p.bodies[value], p.windows[value]) = board(b);
        const std::string fallback = p.param.empty() ? "" : m.find_param(p.param) ? m.find_param(p.param)->value : "";
        if (h->contains("board"))
            std::tie(p.body, p.window) = board(h->at("board"));
        else if (p.bodies.contains(fallback))
            p.body = p.bodies[fallback], p.window = p.windows[fallback];
        p.covers = {0, 0, -1, -1}; // the board lies above the others, on its pins
    } else if (is_connector(m)) {
        // One row plugs in across the strips. Two rows would join their pins in the strips: they stand beside.
        if (m.size.starts_with("2x"))
            return p;
        const int n = static_cast<int>(m.pins.size());
        p.kind = Package::Pins;
        p.name = m.size.empty() ? "pin" : "pin header " + m.size;
        for (int i = 0; i < n; i++)
            p.leads.push_back({m.pins[static_cast<std::size_t>(i)].number, pitches(i, 0)});
        p.body = {-120, -120, (n - 1) * kPitch + 120, 120};
        p.covers = {0, 0, -1, -1};
    } else if (std::regex_search(f, found, kDip)) {
        const int pins = std::stoi(found[1]), side = pins / 2;
        const int rows = static_cast<int>(std::lround(std::stod(found[2]) / 2.54));
        p.kind = Package::Dip;
        p.name = f.starts_with("Adapter") ? "PLCC-" + found[1].str() + " on an adapter" : "DIP-" + found[1].str();
        for (int i = 1; i <= pins; i++)
            p.leads.push_back({std::to_string(i), i <= side ? pitches(i - 1, 0) : pitches(pins - i, -rows)});
        p.body = {-100, -rows * kPitch + 70, (side - 1) * kPitch + 100, -70};
        p.covers = {0, (1 - rows) * kPitch, (side - 1) * kPitch, -kPitch};
    } else if (std::regex_search(f, found, kSoic)) { // on an adapter to a DIP: 0.3 inch up to 20 pins, else 0.6
        const int pins = std::stoi(found[1]), side = pins / 2, rows = pins <= 20 ? 3 : 6;
        p.kind = Package::Dip;
        p.name = "SOIC-" + found[1].str() + " on an adapter";
        for (int i = 1; i <= pins; i++)
            p.leads.push_back({std::to_string(i), i <= side ? pitches(i - 1, 0) : pitches(pins - i, -rows)});
        p.body = {-100, -rows * kPitch + 70, (side - 1) * kPitch + 100, -70};
        p.covers = {0, (1 - rows) * kPitch, (side - 1) * kPitch, -kPitch};
    } else if (f.starts_with("Oscillator:Oscillator_DIP-")) { // a can with pins only at the corners
        const int pins = f.ends_with("14") ? 14 : 8, side = pins / 2;
        p.kind = Package::Dip;
        p.name = "DIP-" + std::to_string(pins) + " can";
        p.leads = {{"1", {0, 0}},
                   {std::to_string(side), pitches(side - 1, 0)},
                   {std::to_string(side + 1), pitches(side - 1, -3)},
                   {std::to_string(pins), pitches(0, -3)}};
        p.body = {-130, -3 * kPitch - 130, (side - 1) * kPitch + 130, 130};
        p.covers = {0, 0, (side - 1) * kPitch, -3 * kPitch};
    } else if (f.starts_with("Crystal:")) {
        p.kind = Package::Leads;
        p.name = "HC-49";
        p.span = 2;
        p.leads = {{"1", {0, 0}}, {"2", pitches(2, 0)}};
        p.covers = {0, 0, -1, -1};
    } else if (f.find("SW_PUSH_6mm") != std::string::npos) {
        p.kind = Package::Tact;
        p.name = "6 mm button";
        p.leads = {{"1", {0, 0}}, {"1", pitches(0, -3)}, {"2", pitches(2, 0)}, {"2", pitches(2, -3)}};
        p.body = {-46, -681, 554, -81};
        p.covers = {0, 0, -1, -1}; // only the gap in the middle of the board lies under it
    } else if (f.find("Potentiometer_Bourns_3386P") != std::string::npos) {
        p.kind = Package::Trimmer;
        p.name = "3386P";
        p.leads = {{"1", {0, 0}}, {"2", pitches(1, -1)}, {"3", pitches(2, 0)}};
        p.body = {-220, -600, 728, 120};
        p.covers = {0, -2 * kPitch, 2 * kPitch, 0};
    } else if (f.find("TO-92") != std::string::npos || f.find("TO-220") != std::string::npos ||
               f.find("TO-18") != std::string::npos) {
        const bool power = f.find("TO-220") != std::string::npos;
        p.kind = Package::Inline;
        p.name = power ? "TO-220" : f.find("TO-18") != std::string::npos ? "TO-18" : "TO-92";
        for (int i = 0; i < 3; i++)
            p.leads.push_back({std::to_string(i + 1), pitches(i, 0)});
        p.body = power ? Box{-250, -330, 758, 130} : Box{-20, -190, 528, 190};
        p.covers = {0, 0, -1, -1};
    } else if (m.pins.size() == 2 && f.find("_THT:") != std::string::npos) {
        p.kind = Package::Leads;
        p.name = f.substr(f.find(':') + 1);
        p.span = std::regex_search(f, found, kPitchText)
                     ? std::max(1, static_cast<int>(std::lround(std::stod(found[1]) / 2.54)))
                     : 1;
        p.leads = {{m.pins[0].number, {0, 0}}, {m.pins[1].number, pitches(p.span, 0)}};
        if (p.leads[0].number > p.leads[1].number)
            std::swap(p.leads[0].number, p.leads[1].number);
        p.covers = {0, 0, -1, -1};
    }
    return p;
}

} // namespace

const Package &package_of(const ModuleInfo &m) { // asked for very often while the mouse moves
    thread_local std::map<std::string, Package> known;
    const std::string key = m.name + "|" + m.footprint + "|" + std::to_string(m.pins.size());
    if (const auto it = known.find(key); it != known.end())
        return it->second;
    return known.emplace(key, make_package(m)).first->second;
}

namespace {

// The connectors of an instrument; nothing for parts that are plugged into a board.
std::vector<PlugPoint> posts_of(const BoardPart &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    return m && package_of(*m).kind == Package::Beside ? plug_points(x, store) : std::vector<PlugPoint>();
}

} // namespace

Protoboard turned(const Protoboard &from, int part, const SymbolStore &store) {
    Protoboard b = from;
    const auto before = posts_of(b.parts[part], store);
    turn(b.parts[part], store);
    const auto after = posts_of(b.parts[part], store);
    for (BoardWire &w : b.wires) {
        for (Point *end : {&w.points.front(), &w.points.back()})
            for (std::size_t i = 0; i < before.size(); i++)
                if (*end == before[i].at) {
                    *end = after[i].at;
                    break;
                }
        straighten(w);
    }
    return b;
}

Protoboard moved(const Protoboard &from, const Items &items, Point by, const SymbolStore &store) {
    Protoboard b = from;
    std::set<Point> posts;
    for (int i : items.parts)
        for (const PlugPoint &p : posts_of(from.parts[i], store))
            posts.insert(p.at);
    auto goes = [&](Point p) { // with a board or an instrument
        return posts.contains(p) || std::any_of(items.boards.begin(), items.boards.end(),
                                                [&](int i) { return from.boards[i].has_hole(p); });
    };
    auto rides = [&](Point p) { // on a board that moves
        return std::any_of(items.boards.begin(), items.boards.end(), [&](int i) { return from.boards[i].has_hole(p); });
    };
    for (int i : items.boards)
        b.boards[i].at = b.boards[i].at + by;
    for (int i = 0; i < static_cast<int>(b.parts.size()); i++) {
        const ModuleInfo *m = store.module(b.parts[i].module);
        const bool beside = !m || package_of(*m).kind == Package::Beside;
        if (items.parts.contains(i) || (!beside && rides(from.parts[i].place.at)))
            b.parts[i].place.at = b.parts[i].place.at + by;
        if (items.parts.contains(i) || (!beside && rides(from.parts[i].second)))
            b.parts[i].second = b.parts[i].second + by;
    }
    for (int i = 0; i < static_cast<int>(b.wires.size()); i++) {
        auto &points = b.wires[i].points;
        const bool first = goes(points.front()), last = goes(points.back());
        for (std::size_t k = 0; k < points.size(); k++)
            if (items.wires.contains(i) || (k == 0 ? first : k + 1 == points.size() ? last : first && last))
                points[k] = points[k] + by;
        straighten(b.wires[i]);
    }
    for (int i : items.notes)
        b.notes[i].at = b.notes[i].at + by;
    return b;
}

void turn(BoardPart &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    const Package::Kind kind = m ? package_of(*m).kind : Package::Beside;
    x.place.rotation = (x.place.rotation + (kind == Package::Dip || kind == Package::Tact ? 2 : 1)) & 3;
    const Point d = x.second - x.place.at;
    x.second = x.place.at + Point{d.y, -d.x};
}

std::vector<PlugPoint> plug_points(const BoardPart &x, const SymbolStore &store) {
    std::vector<PlugPoint> out;
    const ModuleInfo *m = store.module(x.module);
    if (!m)
        return out;
    const Package p = package_of(*m);
    if (is_hardware(*m))
        return {{0, x.place.at}};
    if (p.kind == Package::Beside) {
        for (const SymbolPin &pin : store.symbol(x.module).pins)
            out.push_back({m->find_pin_number(pin.number), x.place.apply(pin.at)});
    } else if (p.kind == Package::Leads) {
        out = {{m->find_pin_number(p.leads[0].number), x.place.at}, {m->find_pin_number(p.leads[1].number), x.second}};
    } else { // the leads are the pads of the usual package, which may number the pins otherwise
        const FootprintOption *option = m->footprint_option(m->footprint);
        for (const Package::Lead &l : p.leads)
            out.push_back({m->pin_at_pad(option, l.number), x.place.apply(l.at)});
    }
    return out;
}

Box body_of(const BoardPart &x, const SymbolStore &store) {
    const ModuleInfo *m = store.module(x.module);
    const Package p = m ? package_of(*m) : Package{};
    if (m && is_hardware(*m))
        return {x.place.at.x - 230, x.place.at.y - 230, x.place.at.x + 230, x.place.at.y + 230};
    if (p.kind == Package::Beside)
        return turned_box(x.place, store.symbol(x.module).bounds(x.unit));
    if (p.kind == Package::Header)
        return turned_box(x.place, header_board(p, x).first);
    if (p.kind != Package::Leads)
        return turned_box(x.place, p.body);
    Box b = Box::around(x.place.at);
    b.include(x.second);
    return {b.left - 90, b.top - 90, b.right + 90, b.bottom + 90};
}

std::pair<Box, Box> header_board(const Package &p, const BoardPart &x) {
    if (!p.param.empty())
        if (const auto v = x.params.find(p.param); v != x.params.end() && p.bodies.contains(v->second))
            return {p.bodies.at(v->second), p.windows.at(v->second)};
    return {p.body, p.window};
}

Holes::Holes(const Protoboard &b, const SymbolStore &store) {
    for (const BoardPart &x : b.parts) {
        const ModuleInfo *m = store.module(x.module);
        if (!m)
            continue;
        const Package p = package_of(*m);
        if (p.kind == Package::Beside)
            continue;
        std::set<Point> own;
        for (const PlugPoint &q : plug_points(x, store)) {
            used[q.at]++;
            own.insert(q.at);
        }
        if (p.covers.right < p.covers.left)
            continue;
        const Box c = turned_box(x.place, p.covers);
        for (int px = c.left; px <= c.right; px += kPitch)
            for (int py = c.top; py <= c.bottom; py += kPitch)
                if (!own.contains({px, py}))
                    covered.insert({px, py});
    }
    for (const BoardWire &w : b.wires)
        if (w.points.size() > 1) {
            used[w.points.front()]++;
            used[w.points.back()]++;
        }
}

std::string cannot_place(const Protoboard &b, const std::set<int> &boards, const std::set<int> &parts,
                         const std::set<int> &wires, const SymbolStore &store) {
    for (int i : boards) {
        for (int j = 0; j < static_cast<int>(b.boards.size()); j++)
            if (i != j && overlap(b.boards[i].area(), b.boards[j].area()))
                return "there is another board";
        for (const BoardPart &x : b.parts)
            if (const ModuleInfo *m = store.module(x.module);
                m && package_of(*m).kind == Package::Beside && overlap(b.boards[i].area(), body_of(x, store)))
                return (x.ref.starts_with("#") ? x.module : x.ref) + " stands there";
    }
    const Holes holes(b, store);
    std::set<Point> posts; // pins of what stands beside the boards
    for (const BoardPart &x : b.parts)
        if (const ModuleInfo *m = store.module(x.module); m && package_of(*m).kind == Package::Beside)
            for (const PlugPoint &p : plug_points(x, store))
                posts.insert(p.at);
    auto hole = [&](Point p) -> std::string {
        const Board *on = b.board_at(p);
        if (!on)
            return "every lead needs a hole";
        if (const auto it = holes.used.find(p); it != holes.used.end() && it->second > 1)
            return "hole " + b.hole_name(p) + " is taken";
        if (holes.covered.contains(p))
            return "hole " + b.hole_name(p) + " is under a chip";
        return {};
    };
    for (int i : parts) {
        const BoardPart &x = b.parts[i];
        const ModuleInfo *m = store.module(x.module);
        if (!m)
            continue;
        const Package p = package_of(*m);
        if (p.kind == Package::Beside) {
            const Box area = body_of(x, store);
            for (const Board &o : b.boards)
                if (overlap(area, o.area()))
                    return "this stands beside the board";
            continue;
        }
        const Board *under = nullptr;
        for (const PlugPoint &q : plug_points(x, store)) {
            if (const std::string why = hole(q.at); !why.empty())
                return why;
            // The gap between two real boards does not fit the pitch, so nothing stiff bridges it.
            const Board *on = b.board_at(q.at);
            if (p.kind != Package::Leads && p.kind != Package::Header && under && on != under)
                return "its leads would be on two boards";
            under = on;
        }
        if (p.kind == Package::Dip)
            for (int j = 0; j < static_cast<int>(b.parts.size()); j++)
                if (const ModuleInfo *o = store.module(b.parts[j].module);
                    j != i && o && package_of(*o).kind == Package::Dip &&
                    overlap(body_of(x, store), body_of(b.parts[j], store)))
                    return b.parts[j].ref + " is there";
        if (p.covers.right >= p.covers.left) { // what is already plugged in underneath
            const Box c = turned_box(x.place, p.covers);
            std::set<Point> own;
            for (const PlugPoint &q : plug_points(x, store))
                own.insert(q.at);
            for (const auto &[at, n] : holes.used)
                if (c.contains(at) && !own.contains(at))
                    return "something is plugged in under it";
        }
    }
    for (int i : wires)
        for (Point p : {b.wires[i].points.front(), b.wires[i].points.back()})
            if (!posts.contains(p))
                if (const std::string why = hole(p); !why.empty())
                    return why;
    return {};
}

// ---------------------------------------------------------------- nets

namespace {

// Every hole stands for its strip.
int node_at(NetBuilder &n, const Protoboard &b, Point p) {
    const Board *on = b.board_at(p);
    return n.at(on ? on->strip(p) : p);
}

// What an already filled builder is told about the board.
std::vector<Contact> fill(NetBuilder &n, const Protoboard &b, const SymbolStore &store) {
    std::vector<Contact> out;
    std::set<std::string> refs;
    for (const BoardWire &w : b.wires)
        if (w.points.size() > 1)
            n.wire(node_at(n, b, w.points.front()), node_at(n, b, w.points.back()));
    for (const BoardPart &x : b.parts) {
        if (const ModuleInfo *hardware = store.module(x.module); hardware && is_hardware(*hardware))
            continue;
        const ModuleInfo &m = n.add(x);
        const bool supply = is_supply_symbol(x.module);
        if (!supply && !refs.insert(x.ref).second)
            throw std::runtime_error(x.ref + " is used for two different parts");
        std::map<int, int> legs; // several legs of one pin are connected inside the part
        for (const PlugPoint &p : plug_points(x, store)) {
            const int node = node_at(n, b, p.at);
            if (supply) {
                n.join(node, n.named(supply_net(x, store)));
                out.push_back({"#" + supply_net(x, store) + ".1", p.at, node});
                continue;
            }
            if (p.pin < 0)
                continue;
            if (const auto [it, is_new] = legs.try_emplace(p.pin, node); is_new)
                n.pin(x.ref, m.pins[p.pin], node);
            else
                n.wire(it->second, node);
            out.push_back({x.ref + "." + m.pins[p.pin].name, p.at, node});
        }
    }
    return out;
}

} // namespace

Netlist extract_netlist(const Protoboard &b, const SymbolStore &store, const Netlist *sheet) {
    NetBuilder n(store);
    fill(n, b, store);
    Netlist out = n.finish(sheet ? sheet->pin_nets : decltype(sheet->pin_nets){});
    for (const BoardWire &w : b.wires)
        out.wire_nets.push_back(w.points.size() > 1 ? n.net_of(node_at(n, b, w.points.front())) : std::string());
    return out;
}

std::map<Point, std::string> strip_nets(const Protoboard &b, const SymbolStore &store, const Netlist *sheet) {
    NetBuilder n(store);
    fill(n, b, store);
    n.finish(sheet ? sheet->pin_nets : decltype(sheet->pin_nets){});
    std::map<Point, std::string> out;
    const auto points = n.points();
    for (const auto &[p, node] : points)
        if (std::string net = n.net_of(node); !net.empty())
            out[p] = std::move(net);
    return out;
}

// ---------------------------------------------------------------- comparison with the sheet

namespace {

std::vector<const Part *> circuit_parts(const Protoboard &b, const SymbolStore &store) {
    std::vector<const Part *> parts;
    for (const BoardPart &p : b.parts)
        if (const ModuleInfo *m = store.module(p.module); !m || !is_hardware(*m))
            parts.push_back(&p);
    return parts;
}

} // namespace

Comparison compare(const Schematic &s, const Protoboard &b, const SymbolStore &store) {
    NetBuilder n(store);
    const std::vector<Contact> contacts = fill(n, b, store);
    const std::vector<const Part *> parts = circuit_parts(b, store);
    std::vector<std::pair<int, Point>> ends; // of wires
    for (const BoardWire &x : b.wires)
        for (Point p : {x.points.front(), x.points.back()})
            ends.push_back({node_at(n, b, x.points.front()), p});
    return compare_contacts(s, n, contacts, parts, ends, store, [](const ModuleInfo *m) {
        return m && !fits_boards(*m) ? "has no package that fits into a protoboard" : "is in the schematic but not on the board";
    });
}

// ---------------------------------------------------------------- from the sheet to the board

std::optional<BoardPart> part_from_sheet(const Schematic &s, const std::string &ref, const SymbolStore &store) {
    for (const Part &p : s.parts) {
        if ((is_supply_symbol(p.module) ? "#" + supply_net(p, store) : p.ref) != ref)
            continue;
        BoardPart b;
        static_cast<Part &>(b) = p;
        b.unit = 1;
        b.place = {};
        if (const ModuleInfo *m = store.module(p.module))
            b.second = pitches(package_of(*m).span, 0);
        return b;
    }
    return {};
}

void follow_sheet(const Schematic &s, Protoboard &b, const SymbolStore &store) {
    auto name = [&](const Part &p) { return is_supply_symbol(p.module) ? "#" + supply_net(p, store) : p.ref; };
    std::map<std::string, const Part *> sheet;
    for (const Part &p : s.parts)
        if (store.module(p.module))
            sheet.emplace(name(p), &p);
    for (BoardPart &p : b.parts) {
        const ModuleInfo *m = store.module(p.module);
        const auto it = m ? sheet.find(name(p)) : sheet.end();
        if (it == sheet.end())
            continue;
        const Package &was = package_of(*m), &is = package_of(*store.module(it->second->module));
        if (p.module != it->second->module &&
            (was.kind == Package::Beside || was.kind != is.kind || was.leads.size() != is.leads.size() ||
             was.leads.back().at != is.leads.back().at))
            continue; // it has to be replaced by hand
        p.module = it->second->module;
        p.params = it->second->params;
    }
}

Protoboard with_missing_parts(const Schematic &s, Protoboard b, const SymbolStore &store) {
    std::vector<std::pair<BoardPart, Package>> todo;
    for (const std::string &ref : compare(s, b, store).parts)
        if (const auto p = part_from_sheet(s, ref, store); p && fits_boards(*store.module(p->module))) {
            todo.push_back({*p, package_of(*store.module(p->module))});
            // Neighbours on the sheet become neighbours on the board.
            for (const Part &q : s.parts)
                if (q.ref == p->ref) {
                    todo.back().first.place.at = q.place.at;
                    break;
                }
        }
    // Chips first, the biggest at the front, then small parts by their place on the sheet.
    auto order = [](const auto &x) {
        const Point at = x.first.place.at;
        const int chip = x.second.kind == Package::Dip ? -static_cast<int>(x.second.leads.size() / 16) - 1 : 0;
        return std::tuple(x.second.kind == Package::Beside ? 1 : 0, chip, at.x / 4000, at.y, x.first.ref);
    };
    std::sort(todo.begin(), todo.end(), [&](const auto &x, const auto &y) { return order(x) < order(y); });
    // After the biggest chip, each next chip is the one that shares the most nets with those placed before it, so
    // that chips that talk to each other sit side by side.
    {
        const Netlist sheet = extract_netlist(s, store);
        std::map<std::string, std::set<std::string>> nets_of;
        for (const auto &[pin, net] : sheet.pin_nets)
            nets_of[pin.first].insert(net);
        std::size_t chips = 0;
        while (chips < todo.size() && todo[chips].second.kind == Package::Dip)
            chips++;
        std::set<std::string> placed;
        for (std::size_t i = 0; i < chips; i++) {
            std::size_t pick = i;
            int most = -1;
            for (std::size_t j = i; j < chips && i > 0; j++) {
                int shared = 0;
                for (const std::string &net : nets_of[todo[j].first.ref])
                    shared += placed.contains(net);
                if (shared > most)
                    most = shared, pick = j;
            }
            std::rotate(todo.begin() + static_cast<std::ptrdiff_t>(i), todo.begin() + static_cast<std::ptrdiff_t>(pick),
                        todo.begin() + static_cast<std::ptrdiff_t>(pick) + 1);
            placed.insert(nets_of[todo[i].first.ref].begin(), nets_of[todo[i].first.ref].end());
        }
    }

    auto sample = std::find_if(b.boards.begin(), b.boards.end(), [](const Board &x) { return x.strips; });
    if (sample == b.boards.end()) {
        Board first;
        first.vertical = b.boards.empty() || b.boards[0].vertical;
        if (!b.boards.empty()) { // beside the rails that are there
            const Box all = b.bounds(store);
            first.at = first.vertical ? Point{all.right, b.boards[0].at.y} : Point{b.boards[0].at.x, all.bottom};
        }
        b.boards.push_back(first);
        sample = std::prev(b.boards.end());
    }
    const Board kind = *sample;
    auto add_board = [&](const Board &wanted) {
        Board next = wanted;
        next.group = 0;
        const Board *last = nullptr; // the one at the right or at the bottom
        for (const Board &x : b.boards)
            if (x.strips && (!last || (kind.vertical ? x.area().right > last->area().right : x.area().bottom > last->area().bottom)))
                last = &x;
        next.at = kind.vertical ? Point{last->area().right, last->at.y} : Point{last->at.x, last->area().bottom};
        auto taken = [&] { // by other boards, or instruments that stand there
            return std::any_of(b.boards.begin(), b.boards.end(), [&](const Board &x) { return overlap(next.area(), x.area()); }) ||
                   std::any_of(b.parts.begin(), b.parts.end(), [&](const BoardPart &x) {
                       return package_of(*store.module(x.module)).kind == Package::Beside && overlap(next.area(), body_of(x, store));
                   });
        };
        while (taken())
            next.at = next.at + (kind.vertical ? pitches(Board::kRail, 0) : pitches(0, Board::kRail));
        b.boards.push_back(next);
        snap_together(b, {static_cast<int>(b.boards.size()) - 1});
    };
    auto strip_free = [&](const Holes &h, const Board &on, Point first) {
        if (!on.has_hole(first))
            return false;
        const Point at = on.local(first);
        for (int i = 0; i < 5; i++)
            if (!h.free(on.hole(at.x / kPitch, at.y / kPitch + i)))
                return false;
        return true;
    };
    // Bodies of small parts already there, so that none lies on another.
    auto collides = [&](const Box &body) {
        const Box roomy{body.left - 100, body.top - 140, body.right + 100, body.bottom + 100}; // for the texts too
        return std::any_of(b.parts.begin(), b.parts.end(),
                           [&](const BoardPart &p) { return overlap(roomy, body_of(p, store)); });
    };
    auto settle = [&](BoardPart p, const Package &k) {
        for (const Board &on : b.boards) {
            if (!on.strips)
                continue;
            const Holes h(b, store);
            const int turn = on.vertical ? 3 : 0;
            for (int c = 1; c <= on.columns; c++) {
                if (k.kind == Package::Dip || k.kind == Package::Tact) {
                    // Across the middle: a 0.3 inch DIP in rows e and f, 0.6 inch in d and h, 0.9 inch in b and i.
                    const int rows = -k.leads.back().at.y / kPitch;
                    p.place = {on.hole(c, Board::kBottom + std::max(0, rows - 3) / 2), turn, false};
                    bool good = c == 1 || k.kind == Package::Tact ||
                                strip_free(h, on, on.hole(c - 1, Board::kBottom)); // a finger's width
                    for (const Package::Lead &l : k.leads)
                        good = good && on.has_hole(p.place.apply(l.at)) && strip_free(h, on, on.strip(p.place.apply(l.at)));
                    if (!good || collides(body_of(p, store)))
                        continue;
                    b.parts.push_back(p);
                    return true;
                }
                // A module on a header may lie across the board either way, and over the rails.
                const bool header = k.kind == Package::Header;
                for (const int way : header ? std::vector<int>{0, 1, 3, 2} : std::vector<int>{0})
                for (int half : {Board::kBottom, Board::kTop})
                    for (int i = 0; i < 5; i++) {
                        const int row = half == Board::kBottom ? i : 4 - i; // beginning at the middle
                        p.place = {on.hole(c, half + row), (turn + way) & 3, false};
                        p.second = on.hole(c + k.span, half + row);
                        const Box body = body_of(p, store);
                        Box inside = Box::around(on.local({body.left, body.top})); // not over the rails
                        inside.include(on.local({body.right, body.bottom}));
                        bool good = header || (inside.top > 2 * kPitch + 100 && inside.bottom < 19 * kPitch - 100);
                        std::set<Point> strips; // two leads in one strip would be connected
                        for (const PlugPoint &q : plug_points(p, store)) {
                            // The headers of a wide module may plug into two boards side by side.
                            const Board *its = header ? b.board_at(q.at) : &on;
                            good = good && its && its->strips && its->has_hole(q.at) && strip_free(h, *its, its->strip(q.at)) &&
                                   strips.insert(its->strip(q.at)).second;
                        }
                        if (!good || collides(body))
                            continue;
                        b.parts.push_back(p);
                        return true;
                    }
            }
        }
        return false;
    };
    for (auto &[p, k] : todo) {
        if (k.kind == Package::Beside)
            break;
        if (!settle(p, k)) {
            const std::vector<Board> before = b.boards;
            Board large;
            large.vertical = kind.vertical;
            // Another board like the others; else a large one, for chips too long for those. A module with
            // headers on both ends may need two more, side by side.
            bool done = false;
            for (const Board &more : {kind, large}) {
                b.boards = before;
                for (int n = 0; n < (k.kind == Package::Header ? 2 : 1) && !done; n++) {
                    add_board(more);
                    done = settle(p, k);
                }
                if (done)
                    break;
            }
            if (!done)
                throw std::runtime_error(p.ref + " does not fit on a board");
        }
    }
    // Everything else stands in a row above the boards.
    int left = INT_MAX, top = INT_MAX, right = INT_MIN;
    for (const Board &o : b.boards) {
        left = std::min(left, o.at.x);
        top = std::min(top, o.at.y);
        right = std::max(right, o.area().right);
    }
    right = std::max(right, left + Board::kWidth * kPitch);
    auto blocked = [&](const Box &a) {
        return std::any_of(b.parts.begin(), b.parts.end(), [&](const BoardPart &q) {
            return overlap(a, body_of(q, store));
        });
    };
    for (auto &[p, k] : todo) {
        if (k.kind != Package::Beside)
            continue;
        p.place = {};
        const Box own = body_of(p, store);
        for (int bottom = top - 4 * kPitch, at = left;;) {
            auto grid = [](int v) { return static_cast<int>(std::floor(double(v) / kPitch)) * kPitch; };
            p.place.at = {grid(at - own.left + kPitch), grid(bottom - own.bottom)};
            Box a = body_of(p, store);
            const Box wide{a.left - 2 * kPitch, a.top - 2 * kPitch, a.right + 2 * kPitch, a.bottom + kPitch};
            if (!blocked(wide))
                break;
            at += kPitch;
            if (at > right) {
                at = left;
                bottom -= 10 * kPitch;
            }
        }
        b.parts.push_back(p);
    }
    return b;
}

Protoboard with_missing_wires(const Schematic &s, Protoboard b, const SymbolStore &store) {
    std::map<std::string, int> plus, minus; // how many supply pins each net feeds
    {
        NetBuilder n(store);
        const Wiring w = wiring(s, fill(n, b, store), circuit_parts(b, store), n, store);
        for (const BoardPart &p : b.parts)
            if (const ModuleInfo *m = store.module(p.module))
                for (const PinInfo &i : m->pins)
                    if (const auto it = w.wanted.find(p.ref + "." + i.name); it != w.wanted.end()) {
                        plus[it->second] += 2 * (i.type == "power");
                        minus[it->second] += 2 * (i.type == "ground");
                    }
        for (const BoardPart &p : b.parts) // circuits without chips
            if (is_supply_symbol(p.module))
                if (const auto it = w.wanted.find("#" + supply_net(p, store) + ".1"); it != w.wanted.end())
                    (p.module == "gnd" ? minus : plus)[it->second]++;
    }
    auto most = [](const std::map<std::string, int> &m) {
        const auto it = std::max_element(m.begin(), m.end(), [](auto &x, auto &y) { return x.second < y.second; });
        return it == m.end() || it->second == 0 ? std::string() : it->first;
    };
    const std::string positive = most(plus), ground = most(minus);
    auto colour = [&](const std::string &net) {
        if (net == positive)
            return std::string("red");
        if (net == ground)
            return std::string("black");
        std::size_t hash = 0;
        for (char c : net)
            hash = hash * 31 + static_cast<unsigned char>(c);
        return kWireColours[2 + hash % (kWireColours.size() - 2)];
    };

    // Free holes of every net of the board, by node. Posts beside the board take any number of wires.
    Holes holes(b, store);
    std::set<Point> hidden; // a plug there would be hard to reach, so these are the last choice
    for (const BoardPart &x : b.parts) {
        const ModuleInfo *m = store.module(x.module);
        if (!m || package_of(*m).kind == Package::Beside)
            continue;
        const Box a = body_of(x, store);
        const bool two = package_of(*m).kind == Package::Leads, round = two && package_of(*m).span <= 1;
        const int more = round ? 170 : 0;
        for (const Board &on : b.boards)
            for (Point h : on.holes())
                if (h.x >= a.left - more && h.x <= a.right + more && h.y >= a.top - more && h.y <= a.bottom + more)
                    hidden.insert(h);
    }
    // Straight links lie flat on the board where nothing is in the way.
    auto lies_flat = [&](Point p, Point q) {
        const Board *on = b.board_at(p);
        if (!on || !b.board_at(q) || (p.x != q.x && p.y != q.y) || distance(p, q) > 8 * kPitch)
            return false;
        const Point step{(q.x > p.x) - (q.x < p.x), (q.y > p.y) - (q.y < p.y)};
        for (Point x = p + pitches(step.x, step.y); x != q; x = x + pitches(step.x, step.y)) {
            if (holes.used.contains(x) || hidden.contains(x))
                return false;
            for (const BoardPart &o : b.parts)
                if (body_of(o, store).contains(x))
                    return false;
        }
        for (Point x = p; x != q; x = x + pitches(step.x, step.y))
            hidden.insert(x);
        return true;
    };
    auto connect = [&](Point p, Point q, const std::string &net) {
        b.wires.push_back({{p, q}, lies_flat(p, q), colour(net)});
        holes.used[p]++;
        holes.used[q]++;
    };
    // Unused rails take the two nets that nearly every chip needs.
    for (const auto &[net, sign] : {std::pair{positive, 0}, std::pair{ground, 1}}) {
        if (net.empty())
            continue;
        std::set<Point> busy;
        for (const auto &[p, count] : holes.used)
            if (const Board *on = b.board_at(p))
                busy.insert(on->strip(p));
        std::optional<Point> before;
        for (const Board &on : b.boards)
            for (const Board::Line &l : on.lines()) {
                if (l.plus != (sign == 0) || busy.contains(on.strip(l.holes[0])))
                    continue;
                // From one outer end to the next.
                const auto hole = [&](int i) { return l.turned ? l.holes[l.holes.size() - 1 - i] : l.holes[i]; };
                if (before)
                    connect(*before, hole(0), net);
                before = hole(1 + sign);
                // Nothing tells yet that the rail belongs to the net: the first pin will.
            }
    }

    NetBuilder n(store);
    const Wiring w = wiring(s, fill(n, b, store), circuit_parts(b, store), n, store);
    std::map<int, std::vector<Point>> room; // free holes by node
    for (const Board &on : b.boards)
        for (Point p : on.holes())
            if (holes.free(p))
                room[n.find(node_at(n, b, p))].push_back(p);
    std::map<std::string, std::set<int>> nets;
    std::map<int, std::string> owner;
    for (const Contact &c : w.contacts) {
        const int node = n.find(c.node);
        if (const auto it = w.wanted.find(c.pin); it != w.wanted.end()) {
            nets[it->second].insert(node);
            owner.emplace(node, it->second);
        }
        if (!b.board_at(c.at))
            room[node].push_back(c.at);
    }
    for (const auto &[net, sign] : {std::pair{positive, 0}, std::pair{ground, 1}})
        if (!net.empty())
            for (const Board &on : b.boards)
                for (const Board::Line &l : on.lines()) {
                    const int node = n.find(node_at(n, b, l.holes[0]));
                    if (l.plus == (sign == 0) && !owner.contains(node)) {
                        nets[net].insert(node);
                        owner[node] = net;
                    }
                }

    // Short nets first: they have the fewest ways to go.
    std::vector<std::pair<std::string, std::vector<int>>> order;
    for (const auto &[net, nodes] : nets)
        if (nodes.size() > 1)
            order.push_back({net, {nodes.begin(), nodes.end()}});
    std::stable_sort(order.begin(), order.end(),
                     [](const auto &x, const auto &y) { return x.second.size() < y.second.size(); });
    for (auto &[net, nodes] : order) {
        // Begin with the piece that has the most room, such as a rail.
        std::sort(nodes.begin(), nodes.end(), [&](int x, int y) { return room[x].size() < room[y].size(); });
        std::vector<Point> joined = room[nodes.back()];
        nodes.pop_back();
        while (!nodes.empty()) {
            long long best = LLONG_MAX;
            std::size_t which = 0;
            Point from, to;
            for (std::size_t i = 0; i < nodes.size(); i++)
                for (Point p : room[nodes[i]])
                    for (Point q : joined)
                        if (const long long d = distance(p, q) + 100000LL * (hidden.contains(p) + hidden.contains(q));
                            d < best) {
                            best = d;
                            which = i;
                            from = q;
                            to = p;
                        }
            if (best == LLONG_MAX)
                break; // no free hole left; compare() will tell
            connect(from, to, net);
            for (Point p : room[nodes[which]])
                joined.push_back(p);
            for (Point p : {from, to})
                if (b.board_at(p))
                    std::erase(joined, p);
            nodes.erase(nodes.begin() + static_cast<std::ptrdiff_t>(which));
        }
    }
    return b;
}

} // namespace theseus
