// SPDX-License-Identifier: AGPL-3.0-or-later
#include "route.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <deque>
#include <memory>
#include <optional>
#include <cmath>
#include <map>
#include <queue>
#include <mutex>
#include <random>
#include <thread>

#include "copper.h"
#include "netlist.h"
#include "tidy.h"

namespace theseus {

using namespace copper;

namespace {

// The grids of the tracks: 1.27 mm first, then halves of it for the connections that found no way.
constexpr double kSteps[] = {127, 63.5, 31.75};
constexpr int kFine = 4;   // points of the clearance maps in one step of the grid
constexpr int kMargin = 8; // for what lies between the points of a map
constexpr int kFree = -1, kTaken = -2;

// For every point of a fine grid: which net may put the centre of a track, or of a via, there. `half` is half the
// width of that track or via, `clearance` that of its net class.
class Map {
  public:
    Map(const Box &outline, int half, int clearance, int edge, double pitch)
        : pitch_(pitch), half_(half), clearance_(clearance), reach_(half + clearance + kMargin) {
        u0_ = static_cast<int>(std::floor(outline.left / pitch_));
        v0_ = static_cast<int>(std::floor(outline.top / pitch_));
        w_ = static_cast<int>(std::ceil(outline.right / pitch_)) - u0_ + 1;
        h_ = static_cast<int>(std::ceil(outline.bottom / pitch_)) - v0_ + 1;
        owner_.assign(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_), kTaken);
        for (int u = u0_; u < u0_ + w_; u++)
            xs_.push_back(at(u, 0).x);
        for (int v = v0_; v < v0_ + h_; v++)
            ys_.push_back(at(0, v).y);
        const int keep = edge + reach_ - kMargin; // the copper itself must stay `edge` from the edge
        for (int v = v0_; v < v0_ + h_; v++)
            for (int u = u0_; u < u0_ + w_; u++) {
                const Point p = at(u, v);
                if (p.x >= outline.left + keep && p.x <= outline.right - keep && p.y >= outline.top + keep &&
                    p.y <= outline.bottom - keep)
                    cell(u, v) = kFree;
            }
    }
    Point at(int u, int v) const {
        return {static_cast<int>(std::lround(u * pitch_)), static_cast<int>(std::lround(v * pitch_))};
    }
    bool lets(int net, int u, int v) const {
        if (u < u0_ || v < v0_ || u >= u0_ + w_ || v >= v0_ + h_)
            return false;
        const int o = owner_[index(u, v)];
        return o == kFree || o == net;
    }
    // Copper of `net`, whose class wants `clearance`: nothing of another net may come closer than the larger of
    // the two clearances.
    void add(const Shape &s, int net, int clearance) { mark(s, net, clearance); }
    // No net may come closer, not even that of `s`: a via in a surface mount pad lets the solder run away.
    void forbid(const Shape &s) { mark(s, kTaken, clearance_); }

  private:
    void mark(const Shape &s, int net, int clearance) {
        const double reach = half_ + std::max(clearance_, clearance) + kMargin;
        const int u1 = std::max(u0_, static_cast<int>(std::floor((s.area.left - reach) / pitch_)));
        const int u2 = std::min(u0_ + w_ - 1, static_cast<int>(std::ceil((s.area.right + reach) / pitch_)));
        const int v1 = std::max(v0_, static_cast<int>(std::floor((s.area.top - reach) / pitch_)));
        const int v2 = std::min(v0_ + h_ - 1, static_cast<int>(std::ceil((s.area.bottom + reach) / pitch_)));
        // As point_gap(at(u, v), s) < reach, with squares instead of roots.
        const double ax = s.a.x, ay = s.a.y, dx = s.b.x - ax, dy = s.b.y - ay, l = dx * dx + dy * dy;
        const double far = s.box ? reach * reach : (reach + s.r) * (reach + s.r);
        for (int v = v1; v <= v2; v++) {
            const double y = ys_[static_cast<std::size_t>(v - v0_)];
            for (int u = u1; u <= u2; u++) {
                const double x = xs_[static_cast<std::size_t>(u - u0_)];
                double d2;
                if (s.box) {
                    const double ex = std::max({s.area.left - x, 0.0, x - s.area.right});
                    const double ey = std::max({s.area.top - y, 0.0, y - s.area.bottom});
                    d2 = ex * ex + ey * ey;
                    if (d2 == 0) // inside, or on the edge, where point_gap gives -1 or 0
                        d2 = -1;
                } else {
                    const double t = l ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l, 0.0, 1.0) : 0;
                    const double px = x - (ax + t * dx), py = y - (ay + t * dy);
                    d2 = px * px + py * py;
                }
                if (d2 < far) {
                    int &o = cell(u, v);
                    o = net != kTaken && (o == kFree || o == net) ? net : kTaken;
                }
            }
        }
    }

    std::size_t index(int u, int v) const {
        return static_cast<std::size_t>(v - v0_) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(u - u0_);
    }
    int &cell(int u, int v) { return owner_[index(u, v)]; }
    double pitch_;
    std::vector<int> xs_, ys_; // at() of each column and row
    int u0_ = 0, v0_ = 0, w_ = 0, h_ = 0, half_, clearance_, reach_;
    std::vector<int> owner_;
};

const int kDx[8] = {1, 1, 0, -1, -1, -1, 0, 1}, kDy[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr int kNone = 8;  // no direction yet
constexpr int kVia = 60;  // what a via costs, in tenths of a step
constexpr int kTurn = 4;  // each eighth of a turn
constexpr int kAcross = 3; // a step against the direction that the side prefers
constexpr int kCrowd = 300; // a step through the copper of another connection, when looking for what to take up
constexpr int kHistory = 30; // each time before that a way went through a point of the grid

class Router {
  public:
    Router(Pcb &b, const SymbolStore &store, const Netlist &sheet, double step) : b_(&b), step_(step) {
        const Rules &r = b.rules;
        // The maps of each net class: those of the rules first, then those of the classes.
        std::vector<std::pair<int, int>> sizes{{r.track, r.clearance}}; // track, clearance
        for (const NetClass &c : r.classes)
            sizes.push_back({c.track, c.clearance});
        for (auto [track, clearance] : sizes) {
            Class &k = classes_.emplace_back();
            k.width = std::max(track, 1);
            for (int side = 0; side < 2; side++) {
                k.tracks.emplace_back(b.outline, k.width / 2, clearance, r.edge, step / kFine);
                k.vias.emplace_back(b.outline, r.via / 2, clearance, r.edge, step / kFine);
            }
        }
        const CopperNets nets = intended_nets(b, store, sheet);
        const std::vector<PlacedPad> pads = placed_pads(b, store);
        for (std::size_t i = 0; i < pads.size(); i++) {
            add(pad_shape(pads[i]), (pads[i].front ? 1 : 0) | (pads[i].back ? 2 : 0), nets.pads[i]);
            if (!pads[i].pad->drill)
                for (Class &k : classes_)
                    for (Map &m : k.vias)
                        m.forbid(pad_shape(pads[i]));
        }
        for (std::size_t i = 0; i < b.tracks.size(); i++) {
            const Track &t = b.tracks[i];
            add(line_shape(t.a, t.b, t.width), t.layer == Front ? 1 : 2, nets.tracks[i]);
        }
        for (std::size_t i = 0; i < b.vias.size(); i++)
            add(line_shape(b.vias[i].at, b.vias[i].at, b.vias[i].size), 3, nets.vias[i]);
        pads_ = pads;
    }

    // With `crowd`, a router of the same board with the copper of other connections too: going through that
    // copper costs more, but is let. `history` counts how often ways went through each point of the grid before.
    // With `window`, the search keeps within that far of the box around the two ends: on a fine grid a search over
    // the whole board takes long.
    bool route(const Missing &m, const Router *crowd = nullptr, std::vector<int> *history = nullptr, int window = 0) {
        const int n = net(m.net);
        const NetClass *c = b_->rules.class_of(m.net);
        const std::size_t ki = c ? static_cast<std::size_t>(c - b_->rules.classes.data()) + 1 : 0;
        const Class &k = classes_[ki];
        const std::vector<Map> &tracks_ = k.tracks, &vias_ = k.vias;
        const int cn = crowd ? const_cast<Router *>(crowd)->net(m.net) : 0;
        const int from = sides_at(m.b) & sides_, to = sides_at(m.a) & sides_;
        if (!from || !to)
            return false;
        const Point s = grid(m.b), t = grid(m.a);
        // A* over (point of the grid, side, direction).
        Box o = b_->outline;
        if (window > 0) {
            Box near = Box::around(m.a);
            near.include(m.b);
            o = {std::max(o.left, near.left - window), std::max(o.top, near.top - window),
                 std::min(o.right, near.right + window), std::min(o.bottom, near.bottom + window)};
        }
        gi0_ = static_cast<int>(std::floor(double(o.left) / step_));
        gj0_ = static_cast<int>(std::floor(double(o.top) / step_));
        gw_ = static_cast<int>(std::ceil(double(o.right) / step_)) - gi0_ + 1;
        gh_ = static_cast<int>(std::ceil(double(o.bottom) / step_)) - gj0_ + 1;
        const std::size_t states = static_cast<std::size_t>(gw_) * static_cast<std::size_t>(gh_) * 2 * 9;
        cost_.assign(states, INT_MAX);
        const std::size_t points = static_cast<std::size_t>(gw_) * static_cast<std::size_t>(gh_) * 2;
        if (history && history->size() != points)
            history->assign(points, 0); // a window of another size starts the counts again
        auto extra = [&](int i, int j, int side, bool crowded) {
            int e = crowded ? kCrowd : 0;
            if (history)
                e += kHistory * (*history)[static_cast<std::size_t>(((j - gj0_) * gw_ + (i - gi0_)) * 2 + side)];
            return e;
        };
        back_.assign(states, -1);
        using Entry = std::pair<int, int>; // estimate, state
        std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
        auto guess = [&](int i, int j) {
            const int dx = std::abs(i - t.x), dy = std::abs(j - t.y);
            return 10 * std::max(dx, dy) + 4 * std::min(dx, dy);
        };
        for (int side = 0; side < 2; side++)
            if ((from >> side & 1) && inside(s.x, s.y) && tracks_[side].lets(n, kFine * s.x, kFine * s.y)) {
                const int k = state(s.x, s.y, side, kNone);
                cost_[static_cast<std::size_t>(k)] = 0;
                open.push({guess(s.x, s.y), k});
            }
        int found = -1;
        while (!open.empty()) {
            const auto [f, k] = open.top();
            open.pop();
            const int g = cost_[static_cast<std::size_t>(k)];
            const int dir = k % 9, side = k / 9 % 2, cell = k / 18;
            const int i = cell % gw_ + gi0_, j = cell / gw_ + gj0_;
            if (f > g + guess(i, j))
                continue; // seen with less already
            if (i == t.x && j == t.y && (to >> side & 1)) {
                found = k;
                break;
            }
            auto reach = [&](int i2, int j2, int side2, int dir2, int c) {
                const int k2 = state(i2, j2, side2, dir2);
                if (g + c < cost_[static_cast<std::size_t>(k2)]) {
                    cost_[static_cast<std::size_t>(k2)] = g + c;
                    back_[static_cast<std::size_t>(k2)] = k;
                    open.push({g + c + guess(i2, j2), k2});
                }
            };
            for (int d = 0; d < 8; d++) {
                int turn = dir == kNone ? 0 : std::abs(d - dir);
                turn = std::min(turn, 8 - turn);
                if (turn == 4)
                    continue;
                const int i2 = i + kDx[d], j2 = j + kDy[d];
                if (!inside(i2, j2) || !clear(tracks_, n, side, i, j, d))
                    continue;
                const bool diagonal = d & 1, along = side == 0 ? kDy[d] == 0 : kDx[d] == 0;
                const bool crowded = crowd && !clear(crowd->classes_[ki].tracks, cn, side, i, j, d);
                reach(i2, j2, side, d,
                      (diagonal ? 14 : 10) + kTurn * turn + (along || !across_ ? 0 : diagonal ? 1 : kAcross) +
                          extra(i2, j2, side, crowded));
            }
            if (sides_ == 3 && vias_[0].lets(n, kFine * i, kFine * j) && vias_[1].lets(n, kFine * i, kFine * j)) {
                const auto &cv = crowd ? crowd->classes_[ki].vias : vias_;
                const bool crowded = crowd && !(cv[0].lets(cn, kFine * i, kFine * j) && cv[1].lets(cn, kFine * i, kFine * j));
                reach(i, j, 1 - side, kNone, via_cost_ + (crowded ? kCrowd : 0));
            }
        }
        if (found < 0)
            return false;
        // Back along the way, into tracks that run straight and vias where the side changes.
        std::vector<std::pair<Point, int>> way; // point of the grid, side
        for (int k = found; k >= 0; k = back_[static_cast<std::size_t>(k)]) {
            const int cell = k / 18;
            way.push_back({{cell % gw_ + gi0_, cell / gw_ + gj0_}, k / 9 % 2});
        }
        std::reverse(way.begin(), way.end());
        if (history)
            for (const auto &[g, side] : way)
                (*history)[static_cast<std::size_t>(((g.y - gj0_) * gw_ + (g.x - gi0_)) * 2 + side)]++;
        auto at = [&](Point g) {
            return Point{static_cast<int>(std::lround(g.x * step_)), static_cast<int>(std::lround(g.y * step_))};
        };
        const std::string &name = m.net;
        auto lay = [&](Point a, Point c, int side, int net) { lay_track(a, c, side, net, k.width, name); };
        lay(m.b, at(way.front().first), way.front().second, n);
        std::size_t start = 0;
        for (std::size_t i = 1; i < way.size(); i++) {
            if (way[i].second != way[i - 1].second) { // a via
                lay(at(way[start].first), at(way[i - 1].first), way[start].second, n);
                const Point v = at(way[i].first);
                b_->vias.push_back({v, b_->rules.via, b_->rules.via_drill});
                if (keep_)
                    add(line_shape(v, v, b_->rules.via), 3, name);
                start = i;
            } else if (i - 1 > start &&
                       direction(way[i - 2].first, way[i - 1].first) != direction(way[i - 1].first, way[i].first)) {
                lay(at(way[start].first), at(way[i - 1].first), way[start].second, n);
                start = i - 1;
            }
        }
        lay(at(way[start].first), at(way.back().first), way[start].second, n);
        lay(at(way.back().first), m.a, way.back().second, n);
        return true;
    }

    void set_via_cost(int c) { via_cost_ = c; }
    // For tracks drawn by hand: the sides a way may use (1 front, 2 back, 3 both with vias), whether the sides
    // prefer a direction, and whether what is laid stays on the maps.
    void set_hand(int sides, bool across, bool keep) { sides_ = sides, across_ = across, keep_ = keep; }
    // A copy of a router works on another board that holds the same copper.
    void set_board(Pcb &b) { b_ = &b; }
    // Copper that was put on the board after the router was made, of the net `name`.
    void take(const std::vector<Track> &tracks, const std::vector<Via> &vias, const std::string &name) {
        for (const Track &t : tracks)
            add(line_shape(t.a, t.b, t.width), t.layer == Front ? 1 : 2, name);
        for (const Via &v : vias)
            add(line_shape(v.at, v.at, v.size), 3, name);
    }

  private:
    int net(const std::string &name) {
        if (name.empty())
            return next_++;
        const auto [it, is_new] = ids_.try_emplace(name, next_);
        if (is_new)
            next_++;
        return it->second;
    }
    // Copper of a net of the sheet (or of none) goes on the maps of every class.
    void add(const Shape &s, int sides, const std::string &name) {
        const int n = net(name), clearance = b_->rules.clearance_of(name);
        for (Class &k : classes_)
            for (int side = 0; side < 2; side++)
                if (sides >> side & 1) {
                    k.tracks[static_cast<std::size_t>(side)].add(s, n, clearance);
                    k.vias[static_cast<std::size_t>(side)].add(s, n, clearance);
                }
    }
    void lay_track(Point a, Point c, int side, int, int width, const std::string &name) {
        if (a == c)
            return;
        b_->tracks.push_back({a, c, width, side == 0 ? Front : Back});
        if (keep_)
            add(line_shape(a, c, width), 1 << side, name);
    }
    // The sides on which copper ends at `p`.
    int sides_at(Point p) const {
        int out = 0;
        for (const PlacedPad &x : pads_)
            if (point_gap(p, pad_shape(x)) <= 0)
                out |= (x.front ? 1 : 0) | (x.back ? 2 : 0);
        for (const Track &t : b_->tracks)
            if (t.a == p || t.b == p)
                out |= t.layer == Front ? 1 : 2;
        for (const Via &v : b_->vias)
            if (v.at == p)
                out |= 3;
        return out ? out : 3;
    }
    Point grid(Point p) const {
        return {static_cast<int>(std::lround(double(p.x) / step_)), static_cast<int>(std::lround(double(p.y) / step_))};
    }
    static int direction(Point a, Point c) {
        for (int d = 0; d < 8; d++)
            if (c.x - a.x == kDx[d] && c.y - a.y == kDy[d])
                return d;
        return kNone;
    }
    bool inside(int i, int j) const { return i >= gi0_ && j >= gj0_ && i < gi0_ + gw_ && j < gj0_ + gh_; }
    int state(int i, int j, int side, int dir) const { return (((j - gj0_) * gw_ + (i - gi0_)) * 2 + side) * 9 + dir; }
    // A step of the grid from (i, j) in direction d on a side, with the points of the map along it.
    static bool clear(const std::vector<Map> &tracks_, int n, int side, int i, int j, int d) {
        for (int k = 1; k <= kFine; k++)
            if (!tracks_[static_cast<std::size_t>(side)].lets(n, kFine * i + k * kDx[d], kFine * j + k * kDy[d]))
                return false;
        return true;
    }

    struct Class {
        int width = 25;
        std::vector<Map> tracks, vias; // by side
    };
    Pcb *b_;
    double step_;
    int next_ = 0;
    std::map<std::string, int> ids_;
    std::vector<Class> classes_;
    std::vector<PlacedPad> pads_;
    int gi0_ = 0, gj0_ = 0, gw_ = 0, gh_ = 0, via_cost_ = kVia, sides_ = 3;
    bool across_ = true, keep_ = true;
    std::vector<int> cost_, back_;
};

Routed route_once(const Schematic &, Pcb &, const SymbolStore &, const RouteControl &, unsigned order = 0);
double new_copper(const Pcb &, std::size_t first_track, std::size_t first_via);
void improve(const Schematic &, Pcb &, const SymbolStore &, const RouteControl &, std::size_t first_track,
             std::size_t first_via);

} // namespace

struct Wayfinder::Data {
    Pcb board; // what the router lays goes here for a moment
    const SymbolStore *store;
    Netlist sheet;
    mutable std::optional<Router> router;
};

Wayfinder::Wayfinder(const Pcb &b, const SymbolStore &store, const Netlist &sheet) : d_(std::make_unique<Data>()) {
    d_->board = b;
    d_->store = &store;
    d_->sheet = sheet;
    d_->router.emplace(d_->board, store, sheet, kSteps[1]);
}

Wayfinder::~Wayfinder() = default;

std::optional<Wayfinder::Way> Wayfinder::find(Point from, Point to, Layer side, const std::string &net, bool vias,
                                              int window) const {
    if (from == to)
        return std::nullopt;
    Router &r = *d_->router;
    Pcb &b = d_->board;
    const std::size_t tracks = b.tracks.size(), via_count = b.vias.size();
    r.set_hand(vias ? 3 : side == Front ? 1 : 2, false, false);
    const bool found = r.route({to, from, net}, nullptr, nullptr, window);
    std::optional<Way> out;
    if (found) {
        // Pulled tight: the grid of the router need not be that of the pads, which leaves small jogs at the ends.
        Pcb tight = b;
        pull_tight(tight, *d_->store, d_->sheet, tracks);
        out.emplace();
        out->tracks.assign(tight.tracks.begin() + static_cast<std::ptrdiff_t>(tracks), tight.tracks.end());
        out->vias.assign(b.vias.begin() + static_cast<std::ptrdiff_t>(via_count), b.vias.end());
    }
    b.tracks.resize(tracks);
    b.vias.resize(via_count);
    return out;
}

std::optional<Wayfinder::Way> finish_track(const Pcb &b, const SymbolStore &store, const Netlist &sheet,
                                           const Wayfinder &finder, Point from, Layer side, const std::string &net) {
    if (net.empty())
        return std::nullopt;
    // Which copper touches which: the group that `from` is in, and the pads of the net outside it.
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    const std::vector<Copper> copper = copper_of(b, pads);
    std::vector<std::size_t> up(copper.size());
    for (std::size_t i = 0; i < up.size(); i++)
        up[i] = i;
    auto top = [&](std::size_t i) {
        while (up[i] != i)
            i = up[i] = up[up[i]];
        return i;
    };
    near_pairs(copper, 0, [&](std::size_t i, std::size_t j, double g) {
        if (g <= 0)
            up[top(i)] = top(j);
    });
    std::optional<std::size_t> start;
    for (std::size_t i = 0; i < copper.size() && !start; i++)
        if ((copper[i].sides & (side == Front ? 1 : 2)) && point_gap(from, copper[i].shape) <= 0)
            start = top(i);
    const CopperNets nets = intended_nets(b, store, sheet);
    std::vector<std::pair<double, Point>> targets;
    for (std::size_t i = 0; i < copper.size(); i++)
        if (copper[i].kind == 0) {
            const std::size_t pad = static_cast<std::size_t>(copper[i].index);
            if (nets.pads[pad] != net || (start && top(i) == *start))
                continue;
            const Point at = pads[pad].at;
            targets.push_back({std::hypot(double(at.x - from.x), double(at.y - from.y)), at});
        }
    std::sort(targets.begin(), targets.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
    // The nearest first; when it has no way, the next ones, but not many: each search takes a moment.
    for (std::size_t k = 0; k < targets.size() && k < 3; k++) {
        const Point to = targets[k].second;
        if (auto way = finder.find(from, to, side, net, false, 1000))
            return way;
        if (auto way = finder.find(from, to, side, net, true, 2000))
            return way;
    }
    return std::nullopt;
}

Routed autoroute(const Schematic &s, Pcb &b, const SymbolStore &store, const RouteControl &given) {
    RouteControl control = given;
    if (control.seconds > 0)
        control.deadline = std::chrono::steady_clock::now() +
                           std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(control.seconds));
    // New tracks can cut a copper plane into pieces: what it then no longer joins is routed too.
    const std::size_t first = b.tracks.size(), first_via = b.vias.size();
    const Pcb given_board = b;
    auto lay_all = [&](Pcb &board, unsigned order, const RouteControl &c) {
        Routed all;
        for (int pass = 0; pass < 3; pass++) {
            const Routed r = route_once(s, board, store, c, order);
            all.made += r.made;
            all.failed = r.failed;
            if (r.made == 0 || board.zones.empty() || c.stopped())
                break;
        }
        if (all.made > 0 && all.failed.empty() && !c.stopped())
            improve(s, board, store, c, first, first_via);
        return all;
    };
    const Routed all = lay_all(b, 0, control);
    // The time that is left goes to laying everything again in other orders, on several threads: the shortest
    // board, with each via counted as a length of track, stays. When twice as many tries as threads in a row gain
    // nothing, it ends. Only the first thread tells its progress.
    if (all.made > 0 && all.failed.empty() && !control.stopped()) {
        const int threads = static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
        std::mutex lock;
        double best = new_copper(b, first, first_via);
        unsigned next = 1;
        int idle = 0;
        auto work = [&](bool first_thread) {
            RouteControl quiet = control;
            if (!first_thread)
                quiet.progress = nullptr;
            for (;;) {
                unsigned order;
                {
                    const std::lock_guard hold(lock);
                    if (idle >= 2 * threads || control.stopped())
                        return;
                    order = next++;
                }
                Pcb trial = given_board;
                const Routed r = lay_all(trial, order, quiet);
                const double cost = new_copper(trial, first, first_via);
                const std::lock_guard hold(lock);
                if (r.failed.empty() && r.made == all.made && cost < best - 100) {
                    best = cost;
                    b = std::move(trial);
                    idle = 0;
                } else {
                    idle++;
                }
            }
        };
        std::vector<std::thread> pool;
        for (int k = 1; k < threads; k++)
            pool.emplace_back(work, false);
        work(true);
        for (std::thread &t : pool)
            t.join();
    }
    // The new tracks pulled tight, unless that loses a connection, through a plane.
    if (all.made > 0) {
        Pcb tight = b;
        pull_tight(tight, store, extract_netlist(s, store), first);
        if (compare(s, tight, store).missing.size() <= all.failed.size())
            b = std::move(tight);
    }
    return all;
}

namespace {

// The copper that one connection got.
struct Laid {
    std::vector<Track> tracks;
    std::vector<Via> vias;
};

// Whether two pieces of copper of different nets on a common side come closer than the rules let them.
bool too_close(const Rules &r, const std::string &n1, const Shape &a, int sides1, const std::string &n2, const Shape &c,
               int sides2) {
    if ((n1 == n2 && !n1.empty()) || !(sides1 & sides2))
        return false;
    return gap(a, c) < r.clearance_between(n1, n2);
}

// Every connection that `laid` does not have yet is laid in turn. One that finds no way is laid on the board as it
// was, with none of the new tracks; the connections whose tracks lie in that way are taken up and laid again after it.
Routed rip_up_and_route(const Pcb &base, Pcb &out, const SymbolStore &store, const Netlist &sheet,
                        const std::vector<Missing> &missing, std::vector<std::optional<Laid>> &laid,
                        const RouteControl &control, int round, double step) {
    const int window = step < kSteps[0] ? 1000 : 0; // 10 mm around each connection on the finer grids
    constexpr int kRipsEach = 8, kRipsAll = 1500;
    laid.resize(missing.size());
    std::vector<int> ripped(missing.size(), 0);
    std::deque<std::size_t> queue;
    for (std::size_t i = 0; i < missing.size(); i++)
        if (!laid[i])
            queue.push_back(i);
    Pcb trial = base;
    const Router fresh(trial, store, sheet, step); // the maps of the board as it was, copied for each new start
    auto router = std::make_unique<Router>(fresh);
    auto rebuild = [&] {
        trial = base;
        router = std::make_unique<Router>(fresh);
        for (std::size_t j = 0; j < laid.size(); j++)
            if (const auto &l = laid[j]) {
                trial.tracks.insert(trial.tracks.end(), l->tracks.begin(), l->tracks.end());
                trial.vias.insert(trial.vias.end(), l->vias.begin(), l->vias.end());
                router->take(l->tracks, l->vias, missing[j].net);
            }
    };
    auto lay = [&](std::size_t i) {
        const std::size_t t0 = trial.tracks.size(), v0 = trial.vias.size();
        if (!router->route(missing[i], nullptr, nullptr, window))
            return false;
        laid[i] = Laid{{trial.tracks.begin() + static_cast<std::ptrdiff_t>(t0), trial.tracks.end()},
                       {trial.vias.begin() + static_cast<std::ptrdiff_t>(v0), trial.vias.end()}};
        return true;
    };
    if (!queue.empty() && queue.size() < missing.size())
        rebuild(); // with what was laid before
    int rips = 0;
    std::vector<int> history; // of the ways that took others up
    std::vector<bool> failed(missing.size(), false);
    // The most connections at any time, kept for a stop: taking up connections makes fewer for a while.
    auto count = [&] {
        return static_cast<int>(std::count_if(laid.begin(), laid.end(), [](const auto &l) { return l.has_value(); }));
    };
    std::vector<std::optional<Laid>> best = laid;
    int best_count = count();
    auto report = [&](bool fewer_vias) {
        const int n = count();
        if (n > best_count) {
            best_count = n;
            best = laid;
        }
        if (control.progress)
            control.progress({n, static_cast<int>(missing.size()), rips, round, fewer_vias});
    };
    while (!queue.empty()) {
        report(false);
        if (control.stopped()) {
            laid = best;
            rebuild();
            break;
        }
        const std::size_t i = queue.front();
        queue.pop_front();
        failed[i] = false;
        if (lay(i))
            continue;
        // The way it would take without the new tracks.
        Pcb probe = base;
        Router prober = fresh;
        prober.set_board(probe);
        if (rips >= kRipsAll || !prober.route(missing[i], router.get(), &history, window)) {
            failed[i] = true;
            continue;
        }
        const std::string &net = missing[i].net;
        std::vector<std::pair<Shape, int>> way; // shape, sides
        for (std::size_t k = base.tracks.size(); k < probe.tracks.size(); k++)
            way.push_back({line_shape(probe.tracks[k].a, probe.tracks[k].b, probe.tracks[k].width),
                           probe.tracks[k].layer == Front ? 1 : 2});
        for (std::size_t k = base.vias.size(); k < probe.vias.size(); k++)
            way.push_back({line_shape(probe.vias[k].at, probe.vias[k].at, probe.vias[k].size), 3});
        std::vector<std::size_t> victims;
        for (std::size_t j = 0; j < laid.size(); j++) {
            if (!laid[j])
                continue;
            bool hit = false;
            const std::string &other = missing[j].net;
            for (const Track &t : laid[j]->tracks)
                for (const auto &[w, sides] : way)
                    hit = hit || too_close(base.rules, net, w, sides, other, line_shape(t.a, t.b, t.width),
                                           t.layer == Front ? 1 : 2);
            for (const Via &v : laid[j]->vias)
                for (const auto &[w, sides] : way)
                    hit = hit || too_close(base.rules, net, w, sides, other, line_shape(v.at, v.at, v.size), 3);
            if (hit)
                victims.push_back(j);
        }
        const bool spent = std::any_of(victims.begin(), victims.end(), [&](std::size_t j) { return ripped[j] >= kRipsEach; });
        if (victims.empty() || spent) {
            failed[i] = true;
            continue;
        }
        for (std::size_t j : victims) {
            laid[j].reset();
            ripped[j]++;
            rips++;
        }
        rebuild();
        if (!lay(i))
            failed[i] = true;
        for (std::size_t j : victims)
            queue.push_back(j);
    }
    // Fewer vias: each connection with vias is laid again where vias cost much more, if it still finds a way.
    constexpr int kDearVia = 400;
    for (std::size_t i = 0; i < missing.size(); i++) {
        if (control.stopped())
            break;
        report(true);
        if (!laid[i] || laid[i]->vias.empty())
            continue;
        const Laid before = *laid[i];
        laid[i].reset();
        rebuild();
        router->set_via_cost(kDearVia);
        if (!lay(i) || laid[i]->vias.size() >= before.vias.size()) {
            laid[i] = before;
            rebuild();
        }
    }
    Routed r;
    for (std::size_t i = 0; i < missing.size(); i++) {
        if (laid[i])
            r.made++;
        else
            r.failed.push_back(missing[i]);
    }
    out = std::move(trial);
    return r;
}

// Shortest connections first; another `order` than 0 stretches each length by a random factor up to 2, which mixes
// the order while short connections still mostly go first.
Routed route_once(const Schematic &s, Pcb &b, const SymbolStore &store, const RouteControl &control, unsigned order) {
    std::vector<Missing> missing = compare(s, b, store).missing;
    std::erase_if(missing, [](const Missing &m) { return m.a == m.b; });
    std::vector<std::pair<double, Missing>> keyed;
    std::mt19937 random(order);
    std::uniform_real_distribution<double> stretch(1, 2);
    for (Missing &m : missing)
        keyed.push_back({std::hypot(double(m.a.x - m.b.x), double(m.a.y - m.b.y)) * (order ? stretch(random) : 1), std::move(m)});
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
    for (std::size_t i = 0; i < keyed.size(); i++)
        missing[i] = std::move(keyed[i].second);
    const Netlist sheet = extract_netlist(s, store);
    // What could not be laid goes first in the next round; the best round stays. Four rounds on the grid of
    // 1.27 mm, all connections anew each time. Then, while connections still fail, the best of them goes on to
    // each finer grid in turn, with what it laid kept, so that only the rest and what they take up are laid there.
    Routed best;
    Pcb best_board = b;
    std::vector<Missing> best_missing;
    std::vector<std::optional<Laid>> best_laid;
    for (int round = 0; round < 6; round++) {
        const bool coarse = round < 4;
        if (!coarse)
            missing = best_missing;
        std::vector<std::optional<Laid>> laid = coarse ? std::vector<std::optional<Laid>>() : best_laid;
        Pcb trial;
        Routed out = rip_up_and_route(b, trial, store, sheet, missing, laid, control, round + 1, kSteps[coarse ? 0 : round - 3]);
        if (round == 0 || out.failed.size() < best.failed.size()) {
            best = out;
            best_board = std::move(trial);
            best_missing = missing;
            best_laid = std::move(laid);
        }
        if (best.failed.empty() || control.stopped())
            break;
        if (!coarse)
            continue;
        std::vector<Missing> next = out.failed;
        for (const Missing &m : missing)
            if (std::none_of(out.failed.begin(), out.failed.end(), [&](const Missing &f) {
                    return f.net == m.net && f.a == m.a && f.b == m.b;
                }))
                next.push_back(m);
        missing = std::move(next);
    }
    b = std::move(best_board);
    return best;
}

// ---------------------------------------------------------------- shorter tracks, fewer vias

// The copper that the router laid for one connection: tracks and vias that join one another, from one pad to another.
struct Chain {
    std::vector<std::size_t> tracks, vias;
    std::vector<Point> ends; // on pads, or on copper that was there before
    std::string net;
    double length = 0;
};

constexpr double kViaLength = 760; // what a via is worth in length of track, as the router weighs it

// The length of the tracks from `first_track` on, with each via from `first_via` on as kViaLength.
double new_copper(const Pcb &b, std::size_t first_track, std::size_t first_via) {
    double l = kViaLength * static_cast<double>(b.vias.size() - first_via);
    for (std::size_t i = first_track; i < b.tracks.size(); i++)
        l += std::hypot(double(b.tracks[i].a.x - b.tracks[i].b.x), double(b.tracks[i].a.y - b.tracks[i].b.y));
    return l;
}

double octile(Point a, Point c) {
    const double dx = std::abs(a.x - c.x), dy = std::abs(a.y - c.y);
    return std::max(dx, dy) + (std::sqrt(2.0) - 1) * std::min(dx, dy);
}

std::vector<Chain> chains_of(const Pcb &b, const std::vector<PlacedPad> &pads, const CopperNets &nets, std::size_t first_track,
                             std::size_t first_via) {
    std::map<Point, std::vector<std::size_t>> tracks_at;
    for (std::size_t i = 0; i < b.tracks.size(); i++)
        tracks_at[b.tracks[i].a].push_back(i), tracks_at[b.tracks[i].b].push_back(i);
    std::map<Point, std::vector<std::size_t>> vias_at;
    for (std::size_t i = 0; i < b.vias.size(); i++)
        vias_at[b.vias[i].at].push_back(i);
    auto on_pad = [&](Point p, int sides) {
        for (const PlacedPad &x : pads)
            if ((((x.front ? 1 : 0) | (x.back ? 2 : 0)) & sides) && point_gap(p, pad_shape(x)) <= 0)
                return true;
        return false;
    };
    std::vector<bool> track_in(b.tracks.size()), via_in(b.vias.size());
    std::vector<Chain> out;
    for (std::size_t start = first_track; start < b.tracks.size(); start++) {
        if (track_in[start])
            continue;
        Chain c;
        bool alone = true; // all of one net, and the new copper only
        std::vector<std::pair<Point, int>> open;
        auto take_track = [&](std::size_t i) {
            if (track_in[i])
                return;
            track_in[i] = true;
            c.tracks.push_back(i);
            const Track &t = b.tracks[i];
            c.length += std::hypot(double(t.a.x - t.b.x), double(t.a.y - t.b.y));
            const int side = t.layer == Front ? 1 : 2;
            open.push_back({t.a, side});
            open.push_back({t.b, side});
        };
        take_track(start);
        c.net = nets.tracks[start];
        while (!open.empty()) {
            const auto [p, sides] = open.back();
            open.pop_back();
            bool old = false;
            if (on_pad(p, sides)) {
                if (std::find(c.ends.begin(), c.ends.end(), p) == c.ends.end())
                    c.ends.push_back(p);
                continue; // through a pad is another connection
            }
            for (const std::size_t i : tracks_at[p])
                if (sides & (b.tracks[i].layer == Front ? 1 : 2)) {
                    if (i < first_track)
                        old = true;
                    else {
                        alone &= nets.tracks[i] == c.net;
                        take_track(i);
                    }
                }
            for (const std::size_t i : vias_at[p]) {
                if (i < first_via) {
                    old = true;
                } else if (!via_in[i]) {
                    via_in[i] = true;
                    c.vias.push_back(i);
                    alone &= nets.vias[i] == c.net;
                    open.push_back({p, 3});
                }
            }
            if (old && std::find(c.ends.begin(), c.ends.end(), p) == c.ends.end())
                c.ends.push_back(p);
        }
        if (alone && !c.net.empty() && c.ends.size() == 2)
            out.push_back(std::move(c));
    }
    return out;
}

// Each connection the router laid is taken up and laid again on the board with all the others; when its new way
// is shorter, counting each via as a length of track, it stays. Connections that waste the most go first. Rounds go
// on while they still gain and there is time.
void improve(const Schematic &s, Pcb &b, const SymbolStore &store, const RouteControl &control, std::size_t first_track,
             std::size_t first_via) {
    const Netlist sheet = extract_netlist(s, store);
    const std::size_t missing_before = b.zones.empty() ? 0 : compare(s, b, store).missing.size();
    int better = 0;
    for (int round = 0; round < 10 && !control.stopped(); round++) {
        const std::vector<PlacedPad> pads = placed_pads(b, store);
        std::vector<Chain> chains = chains_of(b, pads, intended_nets(b, store, sheet), first_track, first_via);
        auto waste = [](const Chain &c) { return c.length + kViaLength * c.vias.size() - octile(c.ends[0], c.ends[1]); };
        std::erase_if(chains, [&](const Chain &c) { return waste(c) < 100; }); // within a millimetre of the best
        std::stable_sort(chains.begin(), chains.end(), [&](const Chain &x, const Chain &y) { return waste(x) > waste(y); });
        // The chains are found by their ends: the indices change as the board does.
        std::vector<std::tuple<Point, Point, std::string>> todo;
        for (const Chain &c : chains)
            todo.push_back({c.ends[0], c.ends[1], c.net});
        int gained = 0;
        for (std::size_t n = 0; n < todo.size() && !control.stopped(); n++) {
            if (control.progress) {
                RouteProgress p;
                p.improving = true;
                p.laid = static_cast<int>(n);
                p.total = static_cast<int>(todo.size());
                p.round = round + 1;
                p.better = better;
                control.progress(p);
            }
            const auto &[e0, e1, net] = todo[n];
            const std::vector<Chain> now = chains_of(b, placed_pads(b, store), intended_nets(b, store, sheet), first_track, first_via);
            const auto c = std::find_if(now.begin(), now.end(), [&](const Chain &x) {
                return x.net == net && ((x.ends[0] == e0 && x.ends[1] == e1) || (x.ends[0] == e1 && x.ends[1] == e0));
            });
            if (c == now.end())
                continue;
            const double before = c->length + kViaLength * c->vias.size();
            Pcb trial = b;
            std::vector<bool> drop_track(b.tracks.size()), drop_via(b.vias.size());
            for (const std::size_t i : c->tracks)
                drop_track[i] = true;
            for (const std::size_t i : c->vias)
                drop_via[i] = true;
            trial.tracks.clear();
            trial.vias.clear();
            for (std::size_t i = 0; i < b.tracks.size(); i++)
                if (!drop_track[i])
                    trial.tracks.push_back(b.tracks[i]);
            for (std::size_t i = 0; i < b.vias.size(); i++)
                if (!drop_via[i])
                    trial.vias.push_back(b.vias[i]);
            const std::size_t t0 = trial.tracks.size(), v0 = trial.vias.size();
            // On the grid of 1.27 mm, and on that of 0.635 mm near the connection; the shorter way wins.
            Pcb chosen;
            double after = before - 50;
            for (const double step : {kSteps[0], kSteps[1]}) {
                Pcb t = trial;
                Router r(t, store, sheet, step);
                if (!r.route({e1, e0, net}, nullptr, nullptr, step < kSteps[0] ? 1000 : 0))
                    continue;
                double l = kViaLength * static_cast<double>(t.vias.size() - v0);
                for (std::size_t i = t0; i < t.tracks.size(); i++)
                    l += std::hypot(double(t.tracks[i].a.x - t.tracks[i].b.x), double(t.tracks[i].a.y - t.tracks[i].b.y));
                if (l < after) {
                    after = l;
                    chosen = std::move(t);
                }
            }
            if (chosen.tracks.empty() && chosen.vias.empty())
                continue;
            trial = std::move(chosen);
            if (!b.zones.empty() && compare(s, trial, store).missing.size() > missing_before)
                continue;
            b = std::move(trial);
            gained++;
            better++;
        }
        if (gained == 0)
            break;
    }
}

} // namespace

} // namespace theseus
