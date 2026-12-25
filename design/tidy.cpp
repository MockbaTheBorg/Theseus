// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tidy.h"

#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "copper.h"
#include "tracks.h"

namespace theseus {

using namespace copper;

// ---------------------------------------------------------------- clearance

namespace {

constexpr int kBucket = 254; // the squares of the board that copper is sorted into, 2.54 mm

struct Item {
    Shape shape;
    int sides;
    std::string net;
    bool alive = true;
};

} // namespace

struct Clearance::Data {
    const Pcb *b;
    Box inside; // where the copper itself may be
    int widest;
    std::vector<Item> items;
    std::map<std::pair<int, int>, std::vector<std::size_t>> buckets;
    std::vector<std::size_t> of_track; // the item of each track of the board
    mutable std::vector<unsigned> seen;
    mutable unsigned stamp = 0;

    void put(Item x) {
        const std::size_t id = items.size();
        const Box &a = x.shape.area;
        items.push_back(std::move(x));
        seen.push_back(0);
        for (int j = floor_div(a.top); j <= floor_div(a.bottom); j++)
            for (int i = floor_div(a.left); i <= floor_div(a.right); i++)
                buckets[{i, j}].push_back(id);
    }
    static int floor_div(int v) { return v >= 0 ? v / kBucket : -((-v + kBucket - 1) / kBucket); }

    bool fits(const Shape &s, int sides, const std::string &net) const {
        if (!inside.contains({s.area.left, s.area.top}) || !inside.contains({s.area.right, s.area.bottom}))
            return false;
        stamp++;
        const Box a{s.area.left - widest, s.area.top - widest, s.area.right + widest, s.area.bottom + widest};
        for (int j = floor_div(a.top); j <= floor_div(a.bottom); j++)
            for (int i = floor_div(a.left); i <= floor_div(a.right); i++) {
                const auto it = buckets.find({i, j});
                if (it == buckets.end())
                    continue;
                for (const std::size_t id : it->second) {
                    if (seen[id] == stamp)
                        continue;
                    seen[id] = stamp;
                    const Item &x = items[id];
                    if (!x.alive || !(x.sides & sides) || (!net.empty() && x.net == net))
                        continue;
                    if (gap(s, x.shape) < b->rules.clearance_between(net, x.net))
                        return false;
                }
            }
        return true;
    }
};

Clearance::Clearance(const Pcb &b, const SymbolStore &store, const CopperNets &nets) : Clearance(b, placed_pads(b, store), nets) {}

Clearance::Clearance(const Pcb &b, const std::vector<PlacedPad> &pads, const CopperNets &nets) : d_(std::make_unique<Data>()) {
    d_->b = &b;
    const Rules &r = b.rules;
    d_->inside = {b.outline.left + r.edge, b.outline.top + r.edge, b.outline.right - r.edge, b.outline.bottom - r.edge};
    d_->widest = r.widest_clearance() + 1;
    for (std::size_t i = 0; i < pads.size(); i++)
        d_->put({pad_shape(pads[i]), (pads[i].front ? 1 : 0) | (pads[i].back ? 2 : 0), i < nets.pads.size() ? nets.pads[i] : ""});
    for (std::size_t i = 0; i < b.tracks.size(); i++) {
        d_->of_track.push_back(d_->items.size());
        const Track &t = b.tracks[i];
        d_->put({line_shape(t.a, t.b, t.width), t.layer == Front ? 1 : 2, i < nets.tracks.size() ? nets.tracks[i] : ""});
    }
    for (std::size_t i = 0; i < b.vias.size(); i++)
        d_->put({line_shape(b.vias[i].at, b.vias[i].at, b.vias[i].size), 3, i < nets.vias.size() ? nets.vias[i] : ""});
    for (const Hole &h : b.holes) // a net that no copper has, so that every net keeps clear of it
        d_->put({hole_shape(h), 3, "\x01hole"});
}

Clearance::~Clearance() = default;

bool Clearance::fits_track(Point a, Point c, int width, Layer side, const std::string &net) const {
    return d_->fits(line_shape(a, c, width), side == Front ? 1 : 2, net);
}

bool Clearance::fits_via(Point at, int size, const std::string &net) const {
    return d_->fits(line_shape(at, at, size), 3, net);
}

void Clearance::leave_out_track(std::size_t index) {
    if (index < d_->of_track.size())
        d_->items[d_->of_track[index]].alive = false;
}

void Clearance::add_track(const Track &t, const std::string &net) {
    d_->put({line_shape(t.a, t.b, t.width), t.layer == Front ? 1 : 2, net});
}

// ---------------------------------------------------------------- pulling tight

namespace {

double length(Point a, Point c) { return std::hypot(double(c.x - a.x), double(c.y - a.y)); }

// The ways from a to c at 0, 45 and 90 degrees with one corner at most: straight if it can be, otherwise the
// diagonal first or last.
std::vector<std::vector<Point>> octilinear(Point a, Point c) {
    const int dx = c.x - a.x, dy = c.y - a.y;
    if (dx == 0 || dy == 0 || std::abs(dx) == std::abs(dy))
        return {{a, c}};
    const int m = std::min(std::abs(dx), std::abs(dy)), sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
    return {{a, {a.x + sx * m, a.y + sy * m}, c}, {a, {c.x - sx * m, c.y - sy * m}, c}};
}

// The ways to cut off a corner that turns by 90 degrees or more, the largest first: from a point on one leg to one as
// far along the other, so that both new corners are blunter. None for other corners, or legs too short to cut.
std::vector<std::pair<Point, Point>> cuts(Point p, Point a, Point c) {
    auto octant = [&](Point q) -> std::optional<Point> {
        const int dx = q.x - p.x, dy = q.y - p.y;
        if (dx && dy && std::abs(std::abs(dx) - std::abs(dy)) > 1)
            return std::nullopt;
        return Point{(dx > 0) - (dx < 0), (dy > 0) - (dy < 0)};
    };
    const auto u = octant(a), v = octant(c);
    if (!u || !v || *u == *v || u->x * v->x + u->y * v->y < 0)
        return {};
    auto reach = [&](Point q) { return std::max(std::abs(q.x - p.x), std::abs(q.y - p.y)); };
    std::vector<std::pair<Point, Point>> out;
    for (int d = std::min({127, reach(a) / 2, reach(c) / 2}); d >= 20; d /= 2)
        out.push_back({{p.x + u->x * d, p.y + u->y * d}, {p.x + v->x * d, p.y + v->y * d}});
    return out;
}

// Cuts off the sharp corners of the tracks from `first` on, away from pads, vias and forks.
void blunt_corners(Pcb &b, const SymbolStore &store, const Netlist &sheet, std::size_t first) {
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    for (int round = 0; round < 3; round++) { // cutting a very sharp corner leaves a square one
        const CopperNets nets = intended_nets(b, store, sheet);
        Clearance room(b, store, nets);
        std::map<std::pair<Point, int>, std::vector<std::size_t>> at;
        for (std::size_t i = 0; i < b.tracks.size(); i++)
            for (Point p : {b.tracks[i].a, b.tracks[i].b})
                at[{p, b.tracks[i].layer}].push_back(i);
        std::vector<Track> added;
        for (const auto &[where, list] : at) {
            const auto &[p, side] = where;
            if (list.size() != 2 || (side == Front && b.single()) || list[0] < first || list[1] < first || nets.tracks[list[0]].empty() ||
                b.tracks[list[0]].width != b.tracks[list[1]].width)
                continue;
            Track &x = b.tracks[list[0]], &y = b.tracks[list[1]];
            Point &xp = x.a == p ? x.a : x.b, &yp = y.a == p ? y.a : y.b;
            const auto ways = cuts(p, x.a == p ? x.b : x.a, y.a == p ? y.b : y.a);
            const int bit = side == Front ? 1 : 2;
            const Point corner = p;
            if (ways.empty() || std::any_of(b.vias.begin(), b.vias.end(), [&](const Via &v) { return v.at == corner; }) ||
                std::any_of(pads.begin(), pads.end(), [&](const PlacedPad &q) {
                    return (((q.front ? 1 : 0) | (q.back ? 2 : 0)) & bit) && point_gap(corner, pad_shape(q)) <= 0;
                }))
                continue;
            const auto ends = std::find_if(ways.begin(), ways.end(), [&](const auto &w) {
                return room.fits_track(w.first, w.second, x.width, x.layer, nets.tracks[list[0]]);
            });
            if (ends == ways.end())
                continue;
            xp = ends->first, yp = ends->second;
            added.push_back({ends->first, ends->second, x.width, x.layer});
        }
        if (added.empty())
            break;
        b.tracks.insert(b.tracks.end(), added.begin(), added.end());
    }
}

} // namespace

int pull_tight(Pcb &b, const SymbolStore &store, const Netlist &sheet, std::size_t first) {
    first = split_at_forks(b, first);
    const CopperNets nets = intended_nets(b, store, sheet);
    Clearance room(b, store, nets);
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    std::vector<bool> gone(b.tracks.size(), false);
    std::vector<Track> added;
    for (const Layer side : {Front, Back}) {
        const int bit = side == Front ? 1 : 2;
        auto mine = [&](std::size_t i) {
            return i >= first && b.tracks[i].layer == side && !(side == Front && b.single()) && // wire jumpers are straight
                   i < nets.tracks.size() && !nets.tracks[i].empty();
        };
        std::map<Point, std::vector<std::size_t>> at; // the tracks of this side that end at a point
        for (std::size_t i = 0; i < b.tracks.size(); i++)
            if (b.tracks[i].layer == side)
                at[b.tracks[i].a].push_back(i), at[b.tracks[i].b].push_back(i);
        std::set<Point> stops; // where a run must keep its point: vias, pads, forks and the tracks of others
        for (const auto &[p, list] : at)
            if (list.size() != 2 || !mine(list[0]) || !mine(list[1]))
                stops.insert(p);
        for (const Via &v : b.vias)
            stops.insert(v.at);
        for (const PlacedPad &x : pads)
            if (((x.front ? 1 : 0) | (x.back ? 2 : 0)) & bit)
                for (const auto &[p, list] : at)
                    if (point_gap(p, pad_shape(x)) <= 0)
                        stops.insert(p);
        std::vector<bool> walked(b.tracks.size(), false);
        for (const Point start : stops) {
            const auto from = at.find(start);
            if (from == at.end())
                continue;
            for (const std::size_t first_track : from->second) {
                if (!mine(first_track) || walked[first_track])
                    continue;
                // Along the run to the next stop.
                std::vector<Point> points{start};
                std::vector<std::size_t> run;
                std::size_t t = first_track;
                Point p = start;
                bool same = true;
                while (true) {
                    walked[t] = true;
                    run.push_back(t);
                    p = b.tracks[t].a == p ? b.tracks[t].b : b.tracks[t].a;
                    points.push_back(p);
                    same &= nets.tracks[t] == nets.tracks[first_track] && b.tracks[t].width == b.tracks[first_track].width;
                    if (stops.contains(p))
                        break;
                    const std::vector<std::size_t> &next = at[p];
                    t = next[0] == t ? next[1] : next[0];
                    if (walked[t])
                        break; // a loop
                }
                if (!same || run.size() < 2)
                    continue;
                const std::string &net = nets.tracks[first_track];
                const int width = b.tracks[first_track].width;
                std::vector<double> sum{0}; // the length of the run up to each point
                for (std::size_t i = 1; i < points.size(); i++)
                    sum.push_back(sum.back() + length(points[i - 1], points[i]));
                // From each point, the farthest point that a short way reaches.
                std::vector<Point> out{points[0]};
                for (std::size_t i = 0; i + 1 < points.size();) {
                    std::size_t j = points.size() - 1;
                    std::vector<Point> way;
                    for (; j > i + 1; j--) {
                        for (const std::vector<Point> &w : octilinear(points[i], points[j])) {
                            double l = 0;
                            bool clear = true;
                            for (std::size_t k = 1; k < w.size() && clear; k++) {
                                l += length(w[k - 1], w[k]);
                                clear = room.fits_track(w[k - 1], w[k], width, side, net);
                            }
                            if (clear && l <= sum[j] - sum[i] + 0.5) {
                                way = w;
                                break;
                            }
                        }
                        if (!way.empty())
                            break;
                    }
                    if (way.empty())
                        way = {points[i], points[i + 1]};
                    out.insert(out.end(), way.begin() + 1, way.end());
                    i = j;
                }
                if (out.size() >= points.size())
                    continue; // nothing to gain
                for (const std::size_t k : run) {
                    gone[k] = true;
                    room.leave_out_track(k);
                }
                for (std::size_t k = 1; k < out.size(); k++) {
                    const Track n{out[k - 1], out[k], width, side};
                    added.push_back(n);
                    room.add_track(n, net);
                }
            }
        }
    }
    int removed = 0;
    std::vector<Track> kept;
    for (std::size_t i = 0; i < b.tracks.size(); i++)
        if (!gone[i])
            kept.push_back(b.tracks[i]);
        else
            removed++;
    kept.insert(kept.end(), added.begin(), added.end());
    b.tracks = std::move(kept);
    blunt_corners(b, store, sheet, first);
    return removed - static_cast<int>(added.size());
}

} // namespace theseus
