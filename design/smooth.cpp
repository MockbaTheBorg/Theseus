// SPDX-License-Identifier: AGPL-3.0-or-later
#include "smooth.h"

#include <cmath>
#include <map>
#include <optional>

#include "copper.h"
#include "tidy.h"

namespace theseus {

namespace {

constexpr double kReach = 150; // how far from a corner its bend begins, where there is room
constexpr double kLeast = 20;

struct Vec {
    double x, y;
};
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y}; }
Vec operator*(Vec a, double k) { return {a.x * k, a.y * k}; }
Vec vec(Point p) { return {double(p.x), double(p.y)}; }
Point point(Vec v) { return {static_cast<int>(std::lround(v.x)), static_cast<int>(std::lround(v.y))}; }
double length(Point a, Point b) { return std::hypot(double(b.x - a.x), double(b.y - a.y)); }
Vec towards(Point a, Point b) {
    const double l = length(a, b);
    return {(b.x - a.x) / l, (b.y - a.y) / l};
}
double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }

// The bend at corner p, `reach` along the legs in directions u and v.
std::optional<Bend> bend_at(Point p, Vec u, Vec v, double reach, std::size_t track) {
    const Point a = point(vec(p) + u * reach), c = point(vec(p) + v * reach);
    const double turn = M_PI - std::acos(std::clamp(dot(u, v), -1.0, 1.0)), chord = length(a, c);
    if (a == c || turn < 0.05)
        return std::nullopt;
    const double r = std::max(reach / std::tan(turn / 2), chord / 2);
    const Vec mid{(a.x + c.x) / 2.0, (a.y + c.y) / 2.0};
    Vec in{-(c.y - a.y) / chord, (c.x - a.x) / chord}; // square to the chord, away from the corner
    if (dot(in, {mid.x - p.x, mid.y - p.y}) < 0)
        in = in * -1;
    const Vec centre = mid + in * std::sqrt(std::max(0.0, r * r - chord * chord / 4));
    const Vec middle = centre + in * -r;
    // With y downwards a positive cross product turns clockwise.
    const bool clockwise = (a.x - centre.x) * (c.y - centre.y) - (a.y - centre.y) * (c.x - centre.x) > 0;
    return Bend{a, c, {centre.x, centre.y}, {middle.x, middle.y}, clockwise, track};
}

} // namespace

std::vector<Point> points_of(const Bend &b) {
    const Vec c{b.centre.first, b.centre.second};
    const double r = std::hypot(b.from.x - c.x, b.from.y - c.y);
    const double start = std::atan2(b.from.y - c.y, b.from.x - c.x);
    double sweep = std::remainder(std::atan2(b.to.y - c.y, b.to.x - c.x) - start, 2 * M_PI);
    std::vector<Point> out{b.from};
    const int n = std::max(2, static_cast<int>(std::ceil(std::abs(sweep) / 0.2)));
    for (int k = 1; k < n; k++)
        out.push_back(point(c + Vec{std::cos(start + sweep * k / n), std::sin(start + sweep * k / n)} * r));
    out.push_back(b.to);
    return out;
}

Smooth smoothed(const Pcb &b, const std::vector<PlacedPad> &pads, const CopperNets &nets) {
    Smooth out;
    out.tracks = b.tracks;
    if ((!b.rounded && !b.teardrops) || nets.tracks.size() != b.tracks.size())
        return out;
    Clearance room(b, pads, nets);
    // `outline` is a chain of points; copper as wide as `width` along it.
    auto fits = [&](const std::vector<Point> &chain, int width, Layer side, const std::string &net) {
        for (std::size_t i = 1; i < chain.size(); i++)
            if (chain[i - 1] != chain[i] && !room.fits_track(chain[i - 1], chain[i], width, side, net))
                return false;
        for (std::size_t i = 1; i < chain.size(); i++) // what is smoothed later keeps clear of it too
            room.add_track({chain[i - 1], chain[i], width, side}, net);
        return true;
    };

    // Where the ends of tracks meet: which tracks, and which of their ends.
    struct Meeting {
        std::vector<std::pair<std::size_t, bool>> ends; // track, and whether it is its `a`
        bool held = false;                              // by a pad or via
    };
    std::map<std::pair<Point, Layer>, Meeting> meetings;
    for (std::size_t i = 0; i < b.tracks.size(); i++) {
        const Track &t = b.tracks[i];
        if (t.a == t.b || nets.tracks[i].empty() || (b.single() && t.layer == Front))
            continue;
        meetings[{t.a, t.layer}].ends.push_back({i, true});
        meetings[{t.b, t.layer}].ends.push_back({i, false});
    }
    auto other = [&](std::pair<std::size_t, bool> e) { return e.second ? b.tracks[e.first].b : b.tracks[e.first].a; };
    auto long_of = [&](std::size_t i) { return length(b.tracks[i].a, b.tracks[i].b); };

    // Teardrops first: they matter more than bends, which use what they leave of each track.
    std::vector<std::pair<double, double>> used(b.tracks.size()); // from its `a` and from its `b`
    auto widen = [&](Point centre, double r, Layer side, const std::string &net, Meeting &m) {
        for (const Zone &z : b.zones)
            if (z.net == net && z.layer == side)
                return; // in the plane already
        for (const auto &e : m.ends) {
            const Track &t = b.tracks[e.first];
            const Point end = e.second ? t.a : t.b;
            const double half = t.width / 2.0, l = long_of(e.first);
            if (!b.teardrops || nets.tracks[e.first] != net || half > 0.7 * r || length(centre, end) > r)
                continue;
            const Vec d = towards(end, other(e)), n{-d.y, d.x}, off{double(end.x - centre.x), double(end.y - centre.y)};
            const double along = dot(off, d), aside = dot(off, n); // of the end of the track, from the centre
            if (std::abs(aside) > 0.4 * r)
                continue;
            // As long as it can be, up to most of the track; on a short track a short one. A corner at the other end
            // then keeps no room for its bend.
            double last = 0;
            for (const auto &[far, angle] : {std::pair{2.4, 1.2}, {2.0, 1.0}, {1.6, 0.8}, {1.3, 0.7}}) {
                const double tip = std::min(r * far, along + l * 0.9);
                if (tip < r * 1.25 || tip == last)
                    continue;
                last = tip;
                // Each side leaves the pad and bends into the edge of the track.
                std::vector<Point> sides[2];
                for (const int s : {0, 1}) {
                    const double k = s ? -1 : 1;
                    const Vec from = d * (r * std::cos(angle)) + n * (k * r * std::sin(angle));
                    const Vec to = d * tip + n * (aside + k * half), hold = d * (r * 1.15) + n * (aside + k * half);
                    for (int i = 0; i <= 6; i++) {
                        const double q = i / 6.0;
                        sides[s].push_back(point(vec(centre) + from * ((1 - q) * (1 - q)) + hold * (2 * q * (1 - q)) + to * (q * q)));
                    }
                }
                if (!fits(sides[0], 2, side, net) || !fits(sides[1], 2, side, net))
                    continue;
                Drop drop{{centre}, side, net};
                drop.outline.insert(drop.outline.end(), sides[0].begin(), sides[0].end());
                drop.outline.insert(drop.outline.end(), sides[1].rbegin(), sides[1].rend());
                out.drops.push_back(std::move(drop));
                (e.second ? used[e.first].first : used[e.first].second) = tip - along;
                break;
            }
        }
    };
    for (auto &[where, m] : meetings) {
        const auto &[p, side] = where;
        for (std::size_t i = 0; i < pads.size() && !m.held; i++)
            if ((side == Front ? pads[i].front : pads[i].back) && copper::point_gap(p, copper::pad_shape(pads[i])) <= 0) {
                m.held = true;
                widen(pads[i].at, std::min(pads[i].width, pads[i].height) / 2.0, side, nets.pads[i], m);
            }
        for (std::size_t i = 0; i < b.vias.size() && !m.held; i++)
            if (length(p, b.vias[i].at) <= b.vias[i].size / 2.0) {
                m.held = true;
                widen(b.vias[i].at, b.vias[i].size / 2.0, side, nets.vias[i], m);
            }
    }
    for (const auto &[where, m] : meetings) {
        const auto &[p, side] = where;
        if (m.held || m.ends.size() < 2)
            continue;
        const std::string &net = nets.tracks[m.ends[0].first];
        if (b.rounded && m.ends.size() == 2) {
            const auto &x = m.ends[0], &y = m.ends[1];
            Track &tx = out.tracks[x.first], &ty = out.tracks[y.first];
            if (tx.width != ty.width || x.first == y.first)
                continue;
            const Vec u = towards(p, other(x)), v = towards(p, other(y));
            if (dot(u, v) > 0.8) // turns back on itself
                continue;
            // Half of each track is left to the bend at its other end.
            auto left = [&](const std::pair<std::size_t, bool> &e) {
                return std::min(long_of(e.first) / 2, long_of(e.first) - (e.second ? used[e.first].second : used[e.first].first));
            };
            for (double reach = std::min({kReach, left(x), left(y)}); reach >= kLeast; reach *= 0.6) {
                const std::optional<Bend> bend = bend_at(p, u, v, reach, x.first);
                if (!bend || !fits(points_of(*bend), tx.width, side, net))
                    continue;
                (x.second ? tx.a : tx.b) = bend->from;
                (y.second ? ty.a : ty.b) = bend->to;
                out.bends.push_back(*bend);
                break;
            }
        } else if (b.teardrops && m.ends.size() > 2) { // the inner corners of a fork
            for (std::size_t i = 0; i < m.ends.size(); i++)
                for (std::size_t j = 0; j < i; j++) {
                    const Vec u = towards(p, other(m.ends[i])), v = towards(p, other(m.ends[j]));
                    const double c = dot(u, v);
                    if (c < -0.1 || c > 0.95)
                        continue;
                    const double reach = std::min({2.0 * std::max(b.tracks[m.ends[i].first].width, b.tracks[m.ends[j].first].width),
                                                   long_of(m.ends[i].first) / 2, long_of(m.ends[j].first) / 2});
                    const Point q = point(vec(p) + u * reach), r = point(vec(p) + v * reach);
                    if (fits({q, r}, 2, side, net))
                        out.drops.push_back({{p, q, r}, side, net});
                }
        }
    }
    return out;
}

} // namespace theseus
