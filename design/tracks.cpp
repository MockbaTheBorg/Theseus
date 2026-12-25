// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tracks.h"

#include <cmath>
#include <cstdlib>
#include <deque>
#include <optional>
#include <set>
#include <tuple>

#include "copper.h"

namespace theseus {

namespace {

int sign(int v) { return (v > 0) - (v < 0); }

// The direction of a track as steps of -1, 0 or 1, when it runs at a multiple of 45 degrees.
std::optional<Point> octant(const Track &t) {
    const int dx = t.b.x - t.a.x, dy = t.b.y - t.a.y;
    if (dx == 0 && dy == 0)
        return std::nullopt;
    if (dx != 0 && dy != 0 && std::abs(dx) != std::abs(dy))
        return std::nullopt;
    return Point{sign(dx), sign(dy)};
}

// Where the line through `p` along `d` meets the line through `q` along `e`, if it does at a point of whole units.
std::optional<Point> meet(Point p, Point d, Point q, Point e) {
    const long long det = static_cast<long long>(d.x) * e.y - static_cast<long long>(d.y) * e.x;
    if (det == 0)
        return std::nullopt;
    const long long num = static_cast<long long>(q.x - p.x) * e.y - static_cast<long long>(q.y - p.y) * e.x;
    if (num % det)
        return std::nullopt;
    const long long t = num / det;
    return Point{static_cast<int>(p.x + t * d.x), static_cast<int>(p.y + t * d.y)};
}

} // namespace

Point drag_step(const Track &t, Point by, int grid) {
    const std::optional<Point> d = octant(t);
    if (!d)
        return by;
    const Point across{-d->y, d->x};
    const double length = d->x && d->y ? 2.0 : 1.0; // of `across`, squared
    const long long steps = std::llround((double(by.x) * across.x + double(by.y) * across.y) / (length * grid));
    return {static_cast<int>(steps * grid * across.x), static_cast<int>(steps * grid * across.y)};
}

namespace {

// Moves track `index` as drag_track does, but leaves tracks without length in place, so that indices stay. Returns
// the tracks it changed: the dragged one, the neighbours that met it, and the new pieces at the end of the list.
std::vector<std::size_t> drag_raw(Pcb &b, const std::vector<PlacedPad> &pads, std::size_t index, Point by) {
    if (index >= b.tracks.size() || (by.x == 0 && by.y == 0))
        return {};
    std::vector<std::size_t> touched{index};
    const Track old = b.tracks[index];
    const std::optional<Point> dir = octant(old);
    const int side = old.layer == Front ? 1 : 2;
    auto anchored = [&](Point p) { // a pad or via holds the copper there
        for (const Via &v : b.vias)
            if (v.at == p)
                return true;
        for (const PlacedPad &x : pads)
            if (((x.front ? 1 : 0) | (x.back ? 2 : 0)) & side && copper::point_gap(p, copper::pad_shape(x)) <= 0)
                return true;
        return false;
    };
    Track moved = old;
    moved.a = old.a + by, moved.b = old.b + by;
    std::vector<Track> added;
    for (const bool first : {true, false}) {
        const Point end = first ? old.a : old.b;
        Point &now = first ? moved.a : moved.b;
        std::vector<std::size_t> others;
        for (std::size_t i = 0; i < b.tracks.size(); i++)
            if (i != index && b.tracks[i].layer == old.layer && (b.tracks[i].a == end || b.tracks[i].b == end))
                others.push_back(i);
        if (others.empty() && !anchored(end))
            continue; // a loose end goes along
        if (others.size() == 1 && !anchored(end) && dir) {
            Track &n = b.tracks[others[0]];
            Point &near = n.a == end ? n.a : n.b;
            const Point far = n.a == end ? n.b : n.a;
            const std::optional<Point> e = octant(n);
            if (e) {
                const std::optional<Point> x = meet(now, *dir, far, *e);
                // The neighbour keeps its direction, and does not turn round.
                if (x && (static_cast<long long>(x->x - far.x) * (end.x - far.x) +
                              static_cast<long long>(x->y - far.y) * (end.y - far.y) > 0)) {
                    near = *x;
                    now = *x;
                    touched.push_back(others[0]);
                    continue;
                }
            }
        }
        added.push_back({end, now, old.width, old.layer});
    }
    b.tracks[index] = moved;
    for (const Track &t : added) {
        touched.push_back(b.tracks.size());
        b.tracks.push_back(t);
    }
    return touched;
}

// Tracks without length go. Returns where track `index` is afterwards, or -1 if it went.
int compact(Pcb &b, std::size_t index) {
    int out = static_cast<int>(index);
    std::vector<Track> kept;
    for (std::size_t i = 0; i < b.tracks.size(); i++) {
        if (b.tracks[i].a == b.tracks[i].b) {
            if (i == index)
                out = -1;
            continue;
        }
        if (i == index)
            out = static_cast<int>(kept.size());
        kept.push_back(b.tracks[i]);
    }
    b.tracks = std::move(kept);
    return out;
}

} // namespace

int drag_track(Pcb &b, const SymbolStore &store, std::size_t index, Point by) {
    if (index >= b.tracks.size() || (by.x == 0 && by.y == 0))
        return static_cast<int>(index);
    drag_raw(b, placed_pads(b, store), index, by);
    return compact(b, index);
}

namespace {

constexpr int kMostPushes = 400; // a shove that needs more is given up
constexpr int kMostSteps = 40;   // the farthest a track is pushed at once, in steps of the grid

// The tracks of the board with their nets, while they are pushed about.
class Shover {
  public:
    Shover(Pcb &b, const SymbolStore &store, const CopperNets &nets, int grid)
        : b_(b), pads_(placed_pads(b, store)), grid_(grid), pad_nets_(nets.pads), via_nets_(nets.vias),
          nets_(nets.tracks) {
        nets_.resize(b.tracks.size());
        pad_nets_.resize(pads_.size());
        via_nets_.resize(b.vias.size());
    }

    std::vector<std::size_t> drag(std::size_t index, Point by) {
        const std::vector<std::size_t> touched = drag_raw(b_, pads_, index, by);
        nets_.resize(b_.tracks.size(), index < nets_.size() ? nets_[index] : std::string());
        return touched;
    }
    std::vector<std::size_t> add(const std::vector<Track> &tracks, const std::string &net) {
        std::vector<std::size_t> out;
        for (const Track &t : tracks) {
            out.push_back(b_.tracks.size());
            b_.tracks.push_back(t);
            nets_.push_back(net);
        }
        return out;
    }

    // Clears the way around `pushers`, which stay where they are; `towards` is how they moved, for tracks that
    // they cross.
    bool settle(const std::vector<std::size_t> &pushers, Point towards) {
        std::set<std::size_t> fixed(pushers.begin(), pushers.end());
        std::deque<std::size_t> open(pushers.begin(), pushers.end());
        for (std::size_t p : pushers)
            if (!clear_of_fixed(p))
                return false;
        int pushes = 0;
        while (!open.empty()) {
            const std::size_t p = open.front();
            open.pop_front();
            for (std::size_t t = 0; t < b_.tracks.size(); t++) {
                if (t == p || !in_the_way(p, t))
                    continue;
                if (fixed.contains(t) || ++pushes > kMostPushes)
                    return false;
                const std::optional<Point> by = push(p, t, towards);
                if (!by)
                    return false;
                for (std::size_t u : drag(t, *by)) {
                    if (!clear_of_fixed(u))
                        return false;
                    open.push_back(u);
                }
            }
        }
        return true;
    }

  private:
    const Track &track(std::size_t i) const { return b_.tracks[i]; }
    copper::Shape shape(std::size_t i) const { return copper::line_shape(track(i).a, track(i).b, track(i).width); }
    bool joined(const Track &x, const Track &y) const {
        return x.a == y.a || x.a == y.b || x.b == y.a || x.b == y.b;
    }
    bool same_net(const std::string &x, const std::string &y) const { return !x.empty() && x == y; }
    // Whether track `t` comes too close to track `p`, as copper of another net.
    bool in_the_way(std::size_t p, std::size_t t) const {
        const Track &x = track(p), &y = track(t);
        if (x.layer != y.layer || y.a == y.b || x.a == x.b || same_net(nets_[p], nets_[t]))
            return false;
        if (joined(x, y) && (nets_[p].empty() || nets_[t].empty())) // copper of no known net: one piece
            return false;
        return copper::gap(shape(p), shape(t)) < b_.rules.clearance_between(nets_[p], nets_[t]);
    }
    // Whether track `i` keeps clear of the pads, vias, holes for screws and edge, which do not move.
    bool clear_of_fixed(std::size_t i) const {
        const Track &t = track(i);
        if (t.a == t.b)
            return true;
        const copper::Shape s = shape(i);
        const int side = t.layer == Front ? 1 : 2;
        for (std::size_t k = 0; k < pads_.size(); k++) {
            const PlacedPad &x = pads_[k];
            if (!(((x.front ? 1 : 0) | (x.back ? 2 : 0)) & side) || same_net(pad_nets_[k], nets_[i]))
                continue;
            const copper::Shape pad = copper::pad_shape(x);
            const double g = copper::gap(s, pad);
            const bool ends_on = copper::point_gap(t.a, pad) <= 0 || copper::point_gap(t.b, pad) <= 0;
            if (!ends_on && g < b_.rules.clearance_between(pad_nets_[k], nets_[i]))
                return false;
        }
        for (std::size_t k = 0; k < b_.vias.size(); k++) {
            const Via &v = b_.vias[k];
            if (same_net(via_nets_[k], nets_[i]) || v.at == t.a || v.at == t.b)
                continue;
            if (copper::gap(s, copper::line_shape(v.at, v.at, v.size)) < b_.rules.clearance_between(via_nets_[k], nets_[i]))
                return false;
        }
        for (const Hole &h : b_.holes)
            if (copper::gap(s, copper::hole_shape(h)) < b_.rules.clearance_of(nets_[i]))
                return false;
        const Box &o = b_.outline;
        const int keep = b_.rules.edge + t.width / 2;
        for (Point e : {t.a, t.b})
            if (e.x < o.left + keep || e.x > o.right - keep || e.y < o.top + keep || e.y > o.bottom - keep)
                return false;
        return true;
    }
    // How far `t` has to go, square to itself, to clear `p`: away from the side where `p` is.
    std::optional<Point> push(std::size_t p, std::size_t t, Point towards) const {
        const std::optional<Point> d = octant(track(t));
        if (!d)
            return std::nullopt;
        const Point across{-d->y, d->x};
        const Track &x = track(p), &y = track(t);
        const long long where = (static_cast<long long>(x.a.x + x.b.x) / 2 - y.a.x) * across.x +
                                (static_cast<long long>(x.a.y + x.b.y) / 2 - y.a.y) * across.y;
        int away = where > 0 ? -1 : where < 0 ? 1 : 0;
        if (away == 0) {
            const long long along = static_cast<long long>(towards.x) * across.x + static_cast<long long>(towards.y) * across.y;
            away = (along > 0) - (along < 0);
        }
        if (away == 0)
            return std::nullopt;
        const int need = b_.rules.clearance_between(nets_[p], nets_[t]);
        for (int k = 1; k <= kMostSteps; k++) {
            const Point by{away * k * grid_ * across.x, away * k * grid_ * across.y};
            if (copper::gap(shape(p), copper::line_shape(y.a + by, y.b + by, y.width)) >= need)
                return by;
        }
        return std::nullopt;
    }

    Pcb &b_;
    std::vector<PlacedPad> pads_;
    int grid_;
    std::vector<std::string> pad_nets_, via_nets_, nets_;
};

} // namespace

std::optional<int> shove_drag(Pcb &b, const SymbolStore &store, const CopperNets &nets, std::size_t index, Point by,
                              int grid) {
    if (index >= b.tracks.size())
        return std::nullopt;
    Pcb work = b;
    Shover s(work, store, nets, grid);
    if (!s.settle(s.drag(index, by), by))
        return std::nullopt;
    b = std::move(work);
    return compact(b, index);
}

bool shove_route(Pcb &b, const SymbolStore &store, const CopperNets &nets, const std::vector<Track> &tracks,
                 const std::string &net, int grid) {
    Pcb work = b;
    Shover s(work, store, nets, grid);
    if (!s.settle(s.add(tracks, net), {}))
        return false;
    b = std::move(work);
    compact(b, 0);
    return true;
}

void drag_via(Pcb &b, std::size_t index, Point by) {
    if (index >= b.vias.size())
        return;
    const Point at = b.vias[index].at;
    for (Track &t : b.tracks) {
        if (t.a == at)
            t.a = t.a + by;
        if (t.b == at)
            t.b = t.b + by;
    }
    b.vias[index].at = at + by;
    std::erase_if(b.tracks, [](const Track &t) { return t.a == t.b; });
}

Runs::Runs(const Pcb &b, const std::vector<PlacedPad> &pads, std::size_t first_track, std::size_t first_via)
    : b_(b), pads_(pads), first_track_(first_track), first_via_(first_via) {
    for (std::size_t i = 0; i < b.tracks.size(); i++)
        tracks_[b.tracks[i].a].push_back(i), tracks_[b.tracks[i].b].push_back(i);
    for (std::size_t i = 0; i < b.vias.size(); i++)
        vias_[b.vias[i].at].push_back(i);
}

// Whether a track that comes to a point on these sides ends there.
bool Runs::ends_at(Point p, int sides) const {
    for (const PlacedPad &x : pads_)
        if ((((x.front ? 1 : 0) | (x.back ? 2 : 0)) & sides) && copper::point_gap(p, copper::pad_shape(x)) <= 0)
            return true;
    return false;
}

Runs::Run Runs::of(bool via, std::size_t index) const {
    Run out;
    std::set<std::size_t> tracks, vias;
    std::vector<std::pair<Point, int>> open;
    auto take_track = [&](std::size_t i) {
        if (!tracks.insert(i).second)
            return;
        const int side = b_.tracks[i].layer == Front ? 1 : 2;
        open.push_back({b_.tracks[i].a, side});
        open.push_back({b_.tracks[i].b, side});
    };
    if (via)
        open.push_back({b_.vias.at(index).at, 3});
    else
        take_track(index);
    std::set<Point> ends;
    while (!open.empty()) {
        auto [p, sides] = open.back();
        open.pop_back();
        const auto holes = vias_.find(p);
        if (holes != vias_.end())
            sides = 3;
        std::vector<std::size_t> here;
        bool old = false;
        if (const auto at = tracks_.find(p); at != tracks_.end())
            for (std::size_t i : at->second)
                if (sides & (b_.tracks[i].layer == Front ? 1 : 2)) {
                    here.push_back(i);
                    old = old || i < first_track_;
                }
        if (holes != vias_.end())
            for (std::size_t i : holes->second)
                old = old || i < first_via_;
        if (old || here.size() > 2 || ends_at(p, sides)) {
            ends.insert(p);
            continue;
        }
        if (holes != vias_.end())
            vias.insert(holes->second.begin(), holes->second.end());
        for (std::size_t i : here)
            take_track(i);
    }
    out.tracks.assign(tracks.begin(), tracks.end());
    out.vias.assign(vias.begin(), vias.end());
    out.ends.assign(ends.begin(), ends.end());
    return out;
}

std::size_t split_at_forks(Pcb &b, std::size_t first) {
    std::vector<Track> out;
    std::size_t now = b.tracks.size();
    for (std::size_t i = 0; i < b.tracks.size(); i++) {
        if (i == first)
            now = out.size();
        const Track &t = b.tracks[i];
        const double dx = t.b.x - t.a.x, dy = t.b.y - t.a.y, l = dx * dx + dy * dy;
        std::map<double, Point> cuts; // by how far along the segment
        auto offer = [&](Point p) {
            if (p == t.a || p == t.b || l == 0 || copper::point_line(p, t.a, t.b) > 2)
                return;
            if (const double at = ((p.x - t.a.x) * dx + (p.y - t.a.y) * dy) / l; at > 0 && at < 1)
                cuts.emplace(at, p);
        };
        for (const Track &x : b.tracks)
            if (x.layer == t.layer)
                offer(x.a), offer(x.b);
        for (const Via &v : b.vias)
            offer(v.at);
        Point from = t.a;
        for (const auto &[at, p] : cuts) {
            out.push_back({from, p, t.width, t.layer});
            from = p;
        }
        out.push_back({from, t.b, t.width, t.layer});
    }
    if (first >= b.tracks.size())
        now = out.size();
    // The same segment twice, as where two tracks ran on top of each other, stays once.
    std::set<std::tuple<Point, Point, Layer, int>> seen;
    std::vector<Track> kept;
    std::size_t begin = 0;
    for (std::size_t i = 0; i < out.size(); i++) {
        if (i == now)
            begin = kept.size();
        const Track &t = out[i];
        if (seen.insert({std::min(t.a, t.b), std::max(t.a, t.b), t.layer, t.width}).second)
            kept.push_back(t);
    }
    if (now >= out.size())
        begin = kept.size();
    b.tracks = std::move(kept);
    return begin;
}

Linked linked_copper(const Pcb &b, bool via, std::size_t index) {
    std::vector<bool> track_in(b.tracks.size()), via_in(b.vias.size());
    std::vector<std::pair<Point, int>> open; // a point, and the sides (1 front, 2 back) on which it joins
    auto take_track = [&](std::size_t i) {
        if (track_in[i])
            return;
        track_in[i] = true;
        const int side = b.tracks[i].layer == Front ? 1 : 2;
        open.push_back({b.tracks[i].a, side});
        open.push_back({b.tracks[i].b, side});
    };
    auto take_via = [&](std::size_t i) {
        if (via_in[i])
            return;
        via_in[i] = true;
        open.push_back({b.vias[i].at, 3});
    };
    if (via ? index < b.vias.size() : index < b.tracks.size())
        via ? take_via(index) : take_track(index);
    while (!open.empty()) {
        const auto [p, sides] = open.back();
        open.pop_back();
        for (std::size_t i = 0; i < b.tracks.size(); i++)
            if ((b.tracks[i].a == p || b.tracks[i].b == p) && sides & (b.tracks[i].layer == Front ? 1 : 2))
                take_track(i);
        for (std::size_t i = 0; i < b.vias.size(); i++)
            if (b.vias[i].at == p)
                take_via(i);
    }
    Linked out;
    for (std::size_t i = 0; i < track_in.size(); i++)
        if (track_in[i])
            out.tracks.push_back(i);
    for (std::size_t i = 0; i < via_in.size(); i++)
        if (via_in[i])
            out.vias.push_back(i);
    return out;
}

} // namespace theseus
