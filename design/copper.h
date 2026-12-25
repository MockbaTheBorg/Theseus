// The shapes of copper on a printed circuit board, and how far apart they are. SPDX-License-Identifier: AGPL-3.0-or-later
// For the files of the design library only.
#pragma once

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

#include "pcb.h"

namespace theseus::copper {

// A track or round pad is a line with a radius; a square pad is a box.
struct Shape {
    Point a, b;
    double r = 0;
    bool box = false;
    Box area; // of a box, or around everything
};

inline Shape pad_shape(const PlacedPad &p) {
    Shape s;
    const int w = p.width, h = p.height;
    if (p.pad->shape == Pad::Rect) {
        s.box = true;
        s.a = s.b = p.at;
    } else {
        const int along = std::abs(w - h) / 2;
        s.r = std::min(w, h) / 2.0;
        s.a = w > h ? Point{p.at.x - along, p.at.y} : Point{p.at.x, p.at.y - along};
        s.b = w > h ? Point{p.at.x + along, p.at.y} : Point{p.at.x, p.at.y + along};
    }
    s.area = {p.at.x - w / 2, p.at.y - h / 2, p.at.x + (w + 1) / 2, p.at.y + (h + 1) / 2};
    return s;
}

inline Shape line_shape(Point a, Point b, int width) {
    Shape s{a, b, width / 2.0, false, Box::around(a)};
    s.area.include(b);
    const int r = (width + 1) / 2;
    s.area = {s.area.left - r, s.area.top - r, s.area.right + r, s.area.bottom + r};
    return s;
}

// What a hole for a screw keeps clear of copper: its head, a disc.
inline Shape hole_shape(const Hole &h) { return line_shape(h.at, h.at, h.clear); }

inline Shape box_shape(const Box &x) { return {{x.left, x.top}, {x.right, x.bottom}, 0, true, x}; }

inline double point_line(Point p, Point a, Point b) {
    const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
    double t = l ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l : 0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}

inline long long cross(Point o, Point a, Point b) {
    return static_cast<long long>(a.x - o.x) * (b.y - o.y) - static_cast<long long>(a.y - o.y) * (b.x - o.x);
}

inline bool lines_cross(Point a, Point b, Point c, Point d) {
    auto sign = [](long long v) { return (v > 0) - (v < 0); };
    const int d1 = sign(cross(c, d, a)), d2 = sign(cross(c, d, b)), d3 = sign(cross(a, b, c)), d4 = sign(cross(a, b, d));
    return d1 * d2 < 0 && d3 * d4 < 0;
}

inline double line_line(Point a, Point b, Point c, Point d) {
    if (lines_cross(a, b, c, d))
        return 0;
    return std::min({point_line(a, c, d), point_line(b, c, d), point_line(c, a, b), point_line(d, a, b)});
}

inline double point_box(Point p, const Box &b) {
    const double dx = std::max({b.left - p.x, 0, p.x - b.right}), dy = std::max({b.top - p.y, 0, p.y - b.bottom});
    return std::hypot(dx, dy);
}

inline double line_box(Point a, Point b, const Box &x) {
    if (x.contains(a) || x.contains(b))
        return 0;
    const Point c[4] = {{x.left, x.top}, {x.right, x.top}, {x.right, x.bottom}, {x.left, x.bottom}};
    double best = std::min(point_box(a, x), point_box(b, x));
    for (int i = 0; i < 4; i++) {
        if (lines_cross(a, b, c[i], c[(i + 1) % 4]))
            return 0;
        best = std::min(best, point_line(c[i], a, b));
    }
    return best;
}

// How far apart the edges of the copper are; negative where they overlap.
inline double gap(const Shape &s, const Shape &t) {
    if (s.box && t.box) {
        const double dx = std::max({s.area.left - t.area.right, t.area.left - s.area.right, 0}),
                     dy = std::max({s.area.top - t.area.bottom, t.area.top - s.area.bottom, 0});
        return dx || dy ? std::hypot(dx, dy) : -1;
    }
    if (s.box)
        return line_box(t.a, t.b, s.area) - t.r;
    if (t.box)
        return line_box(s.a, s.b, t.area) - s.r;
    return line_line(s.a, s.b, t.a, t.b) - s.r - t.r;
}

struct Copper {
    Shape shape;
    int sides; // 1 front, 2 back
    int kind;  // 0 pad, 1 track, 2 via
    int index;
};

inline std::vector<Copper> copper_of(const Pcb &b, const std::vector<PlacedPad> &pads) {
    std::vector<Copper> out;
    for (std::size_t i = 0; i < pads.size(); i++)
        out.push_back({pad_shape(pads[i]), (pads[i].front ? 1 : 0) | (pads[i].back ? 2 : 0), 0, static_cast<int>(i)});
    for (std::size_t i = 0; i < b.tracks.size(); i++) {
        const Track &t = b.tracks[i];
        out.push_back({line_shape(t.a, t.b, t.width), t.layer == Front ? 1 : 2, 1, static_cast<int>(i)});
    }
    for (std::size_t i = 0; i < b.vias.size(); i++)
        out.push_back({line_shape(b.vias[i].at, b.vias[i].at, b.vias[i].size), 3, 2, static_cast<int>(i)});
    return out;
}

// Calls `f` for every two pieces of copper that share a side and come closer than `within`.
template <class F> void near_pairs(const std::vector<Copper> &c, int within, F f) {
    std::vector<std::size_t> order(c.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return c[a].shape.area.left < c[b].shape.area.left; });
    for (std::size_t i = 0; i < order.size(); i++) {
        const Copper &x = c[order[i]];
        for (std::size_t j = i + 1; j < order.size(); j++) {
            const Copper &y = c[order[j]];
            if (y.shape.area.left > x.shape.area.right + within)
                break;
            if (!(x.sides & y.sides) || y.shape.area.top > x.shape.area.bottom + within ||
                x.shape.area.top > y.shape.area.bottom + within)
                continue;
            f(order[i], order[j], gap(x.shape, y.shape));
        }
    }
}

// How far a point is from the edge of the copper; negative inside it.
inline double point_gap(Point p, const Shape &s) { return s.box ? point_box(p, s.area) - (s.area.contains(p) ? 1 : 0) : point_line(p, s.a, s.b) - s.r; }

// The zones of the board, made from the planned nets of its copper.
std::vector<ZoneFill> fills(const Pcb &, const std::vector<PlacedPad> &, const std::vector<Copper> &, const CopperNets &);
// The copper that joins through each piece of a zone: indices into the list of copper_of().
std::vector<std::vector<std::size_t>> zone_groups(const Pcb &, const std::vector<PlacedPad> &, const std::vector<Copper> &,
                                                  const CopperNets &);

} // namespace theseus::copper
