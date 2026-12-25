// SPDX-License-Identifier: AGPL-3.0-or-later
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>

#include "copper.h"
#include "smooth.h"

namespace theseus {

using namespace copper;

namespace {

constexpr int kPitch = 10; // of the map that finds the pieces of a zone, 0.1 mm

// The planned net of a pad: that of its pin on the sheet, or of its supply.
std::string pad_net(const Pcb &b, const PlacedPad &x, const SymbolStore &store, const Netlist &sheet) {
    const PcbPart &part = b.parts[static_cast<std::size_t>(x.part)];
    if (is_supply_symbol(part.module))
        return supply_net(part, store);
    const ModuleInfo *m = store.module(part.module);
    if (!m || x.pin < 0)
        return {};
    const auto it = sheet.pin_nets.find({part.ref, m->pins[static_cast<std::size_t>(x.pin)].name});
    return it == sheet.pin_nets.end() ? std::string() : it->second;
}

int find(std::vector<int> &parent, int i) {
    while (parent[static_cast<std::size_t>(i)] != i)
        i = parent[static_cast<std::size_t>(i)] = parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(i)])];
    return i;
}

// The copper of a zone on a grid of 0.1 mm, to find which pieces it falls into.
class Raster {
  public:
    explicit Raster(const Box &b)
        : x0_(b.left / kPitch - 1), y0_(b.top / kPitch - 1), w_((b.right - b.left) / kPitch + 3),
          h_((b.bottom - b.top) / kPitch + 3), on_(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_), 0) {}
    void draw(const Stroke &s) {
        Box reach = s.area;
        if (!s.box) {
            reach = Box::around(s.a);
            reach.include(s.b);
            const int r = s.width / 2 + kPitch;
            reach = {reach.left - r, reach.top - r, reach.right + r, reach.bottom + r};
        }
        const int u1 = std::max(x0_, reach.left / kPitch - 1), u2 = std::min(x0_ + w_ - 1, reach.right / kPitch + 1);
        const int v1 = std::max(y0_, reach.top / kPitch - 1), v2 = std::min(y0_ + h_ - 1, reach.bottom / kPitch + 1);
        for (int v = v1; v <= v2; v++)
            for (int u = u1; u <= u2; u++) {
                const Point p{u * kPitch, v * kPitch};
                if (s.box ? s.area.contains(p) : point_line(p, s.a, s.b) <= s.width / 2.0)
                    on_[index(u, v)] = s.dark;
            }
    }
    // Numbers the pieces: 0 where there is no copper.
    std::vector<int> pieces() const {
        std::vector<int> out(on_.size(), 0);
        int next = 0;
        std::vector<std::size_t> todo;
        for (std::size_t i = 0; i < on_.size(); i++) {
            if (!on_[i] || out[i])
                continue;
            out[i] = ++next;
            todo.push_back(i);
            while (!todo.empty()) {
                const std::size_t k = todo.back();
                todo.pop_back();
                const std::size_t u = k % static_cast<std::size_t>(w_), v = k / static_cast<std::size_t>(w_);
                const std::size_t around[4] = {u > 0 ? k - 1 : k, u + 1 < static_cast<std::size_t>(w_) ? k + 1 : k,
                                               v > 0 ? k - static_cast<std::size_t>(w_) : k,
                                               v + 1 < static_cast<std::size_t>(h_) ? k + static_cast<std::size_t>(w_) : k};
                for (std::size_t n : around)
                    if (on_[n] && !out[n]) {
                        out[n] = next;
                        todo.push_back(n);
                    }
            }
        }
        return out;
    }
    // Boxes that cover the cells of the pieces that `dead` marks, with a margin of one cell: rows of cells,
    // with equal rows one under the other joined.
    std::vector<Box> cover(const std::vector<int> &pieces, const std::vector<bool> &dead) const {
        std::vector<Box> out;
        std::map<std::pair<int, int>, std::size_t> open; // a run of the row above: its box
        for (int v = 0; v < h_; v++) {
            std::map<std::pair<int, int>, std::size_t> now;
            for (int u = 0; u < w_;) {
                const int k = pieces[index(x0_ + u, y0_ + v)];
                if (!k || !dead[static_cast<std::size_t>(k)]) {
                    u++;
                    continue;
                }
                int end = u;
                while (end + 1 < w_ && pieces[index(x0_ + end + 1, y0_ + v)] == k)
                    end++;
                const int bottom = (y0_ + v) * kPitch + kPitch * 3 / 2;
                if (const auto it = open.find({u, end}); it != open.end()) {
                    out[it->second].bottom = bottom;
                    now[{u, end}] = it->second;
                } else {
                    now[{u, end}] = out.size();
                    out.push_back({(x0_ + u) * kPitch - kPitch * 3 / 2, (y0_ + v) * kPitch - kPitch * 3 / 2,
                                   (x0_ + end) * kPitch + kPitch * 3 / 2, bottom});
                }
                u = end + 1;
            }
            open = std::move(now);
        }
        return out;
    }
    // The piece at a point, from pieces(); 0 for none.
    int piece(const std::vector<int> &pieces, Point p) const {
        const int u = static_cast<int>(std::lround(double(p.x) / kPitch)), v = static_cast<int>(std::lround(double(p.y) / kPitch));
        if (u < x0_ || v < y0_ || u >= x0_ + w_ || v >= y0_ + h_)
            return 0;
        return pieces[index(u, v)];
    }

  private:
    std::size_t index(int u, int v) const {
        return static_cast<std::size_t>(v - y0_) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(u - x0_);
    }
    int x0_, y0_, w_, h_;
    std::vector<std::uint8_t> on_;
};

Stroke widened(const Shape &s, int by, bool dark) {
    if (s.box)
        return {s.a, s.b, 0, true, {s.area.left - by, s.area.top - by, s.area.right + by, s.area.bottom + by}, dark};
    return {s.a, s.b, static_cast<int>(std::lround(2 * s.r)) + 2 * by, false, {}, dark};
}

int spoke(const Rules &r) { return std::max(r.track, 30); }

// The points where a piece of copper of the zone's net meets it.
std::vector<Point> anchors(const Pcb &b, const Copper &c, const std::vector<PlacedPad> &pads) {
    std::vector<Point> out;
    if (c.kind == 0) {
        const PlacedPad &p = pads[static_cast<std::size_t>(c.index)];
        const int dx = p.width / 2 + b.rules.clearance + spoke(b.rules) / 2, dy = p.height / 2 + b.rules.clearance + spoke(b.rules) / 2;
        out = {{p.at.x + dx, p.at.y}, {p.at.x - dx, p.at.y}, {p.at.x, p.at.y + dy}, {p.at.x, p.at.y - dy}};
    } else {
        const Point a = c.shape.a, e = c.shape.b;
        const int n = 1 + static_cast<int>(std::hypot(double(e.x - a.x), double(e.y - a.y)) / 50);
        for (int i = 0; i <= n; i++)
            out.push_back({a.x + (e.x - a.x) * i / n, a.y + (e.y - a.y) * i / n});
    }
    return out;
}

} // namespace

CopperNets intended_nets(const Pcb &b, const SymbolStore &store, const Netlist &sheet) {
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    const std::vector<Copper> c = copper_of(b, pads);
    std::vector<int> parent(c.size());
    std::iota(parent.begin(), parent.end(), 0);
    near_pairs(c, 0, [&](std::size_t i, std::size_t j, double g) {
        if (g <= 0)
            parent[static_cast<std::size_t>(find(parent, static_cast<int>(i)))] = find(parent, static_cast<int>(j));
    });
    std::map<int, std::set<std::string>> names; // of each piece of copper
    std::vector<std::string> of_pad(pads.size());
    for (std::size_t i = 0; i < pads.size(); i++)
        if (!(of_pad[i] = pad_net(b, pads[i], store, sheet)).empty())
            names[find(parent, static_cast<int>(i))].insert(of_pad[i]);
    CopperNets out;
    out.pads = of_pad;
    out.tracks.resize(b.tracks.size());
    out.vias.resize(b.vias.size());
    for (std::size_t i = 0; i < c.size(); i++) {
        if (c[i].kind == 0)
            continue;
        const auto it = names.find(find(parent, static_cast<int>(i)));
        if (it != names.end() && it->second.size() == 1)
            (c[i].kind == 1 ? out.tracks : out.vias)[static_cast<std::size_t>(c[i].index)] = *it->second.begin();
    }
    return out;
}

namespace copper {

std::vector<ZoneFill> fills(const Pcb &b, const std::vector<PlacedPad> &pads, const std::vector<Copper> &c,
                            const CopperNets &nets) {
    std::vector<ZoneFill> out;
    const Rules &r = b.rules;
    const Box &o = b.outline;
    const Smooth smooth = smoothed(b, pads, nets);
    for (const Zone &z : b.zones) {
        ZoneFill f{z.layer, z.net, {}};
        const int side = z.layer == Front ? 1 : 2;
        const Box area{o.left + r.edge, o.top + r.edge, o.right - r.edge, o.bottom - r.edge};
        f.strokes.push_back({{}, {}, 0, true, area, true});
        std::vector<Stroke> others;
        std::vector<std::size_t> mine, own; // pads of the zone's net; all of its copper
        for (std::size_t i = 0; i < c.size(); i++) {
            if (!(c[i].sides & side))
                continue;
            const auto &list = c[i].kind == 0 ? nets.pads : c[i].kind == 1 ? nets.tracks : nets.vias;
            const std::string &net = list[static_cast<std::size_t>(c[i].index)];
            if (net != z.net)
                others.push_back(widened(c[i].shape, r.clearance_between(net, z.net), false));
            else if (own.push_back(i); c[i].kind == 0)
                mine.push_back(i);
        }
        for (const Hole &h : b.holes) // the heads of the screws
            others.push_back(widened(hole_shape(h), r.clearance_of(z.net), false));
        auto round = [&](const std::vector<Point> &chain, int width, const std::string &net) {
            for (std::size_t i = 1; i < chain.size(); i++)
                others.push_back(widened(line_shape(chain[i - 1], chain[i], width), r.clearance_between(net, z.net), false));
        };
        for (const Bend &x : smooth.bends)
            if (b.tracks[x.track].layer == z.layer && nets.tracks[x.track] != z.net)
                round(points_of(x), b.tracks[x.track].width, nets.tracks[x.track]);
        for (const Drop &x : smooth.drops)
            if (x.layer == z.layer && x.net != z.net)
                round(x.outline, 0, x.net);
        f.strokes.insert(f.strokes.end(), others.begin(), others.end());
        for (std::size_t i : mine) // a gap around the pads of the net, crossed by four spokes
            f.strokes.push_back(widened(c[i].shape, r.clearance, false));
        for (std::size_t i : mine) {
            const PlacedPad &p = pads[static_cast<std::size_t>(c[i].index)];
            const int dx = p.width / 2 + r.clearance + spoke(r), dy = p.height / 2 + r.clearance + spoke(r);
            for (const Point to : {Point{p.at.x + dx, p.at.y}, Point{p.at.x - dx, p.at.y}, Point{p.at.x, p.at.y + dy},
                                   Point{p.at.x, p.at.y - dy}})
                f.strokes.push_back({p.at, to, spoke(r), false, {}, true});
        }
        f.strokes.insert(f.strokes.end(), others.begin(), others.end()); // spokes keep away from other nets too
        // Pieces of the zone that no copper of its net touches would be dead copper, joined to nothing: they go.
        Raster map(o);
        for (const Stroke &s : f.strokes)
            map.draw(s);
        const std::vector<int> pieces = map.pieces();
        const int count = pieces.empty() ? 0 : *std::max_element(pieces.begin(), pieces.end());
        std::vector<bool> dead(static_cast<std::size_t>(count) + 1, true);
        for (std::size_t i : own)
            for (Point p : anchors(b, c[i], pads))
                dead[static_cast<std::size_t>(map.piece(pieces, p))] = false;
        for (const Box &x : map.cover(pieces, dead))
            f.strokes.push_back({{}, {}, 0, true, x, false});
        out.push_back(std::move(f));
    }
    return out;
}

std::vector<std::vector<std::size_t>> zone_groups(const Pcb &b, const std::vector<PlacedPad> &pads,
                                                  const std::vector<Copper> &c, const CopperNets &nets) {
    std::vector<std::vector<std::size_t>> out;
    const std::vector<ZoneFill> all = fills(b, pads, c, nets);
    for (const ZoneFill &f : all) {
        Raster map(b.outline);
        for (const Stroke &s : f.strokes)
            map.draw(s);
        const std::vector<int> pieces = map.pieces();
        const int side = f.layer == Front ? 1 : 2;
        std::map<int, std::vector<std::size_t>> by_piece;
        for (std::size_t i = 0; i < c.size(); i++) {
            if (!(c[i].sides & side))
                continue;
            const auto &list = c[i].kind == 0 ? nets.pads : c[i].kind == 1 ? nets.tracks : nets.vias;
            if (list[static_cast<std::size_t>(c[i].index)] != f.net)
                continue;
            std::set<int> touched;
            for (Point p : anchors(b, c[i], pads))
                if (const int k = map.piece(pieces, p))
                    touched.insert(k);
            for (int k : touched)
                by_piece[k].push_back(i);
        }
        for (auto &[k, list] : by_piece)
            if (list.size() > 1)
                out.push_back(std::move(list));
    }
    return out;
}

} // namespace copper

std::vector<ZoneFill> fill_zones(const Pcb &b, const SymbolStore &store, const Netlist &sheet) {
    if (b.zones.empty())
        return {};
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    return copper::fills(b, pads, copper_of(b, pads), intended_nets(b, store, sheet));
}

} // namespace theseus
