// SPDX-License-Identifier: AGPL-3.0-or-later
#include "make_room.h"

#include <cmath>
#include <mutex>
#include <random>
#include <thread>

#include "tidy.h"

namespace theseus {

namespace {

constexpr int kStep = 127; // how far apart the places for a part are
constexpr int kGap = 50;   // between two parts, unless they were closer already

struct Score {
    std::size_t left;
    double length;
    bool operator<(const Score &x) const { return left != x.left ? left < x.left : length < x.length - 1; }
};

bool overlap(const Box &a, const Box &b, int gap) {
    return a.left < b.right + gap && b.left < a.right + gap && a.top < b.bottom + gap && b.top < a.bottom + gap;
}

// What the moves need to know about the parts, which does not change with their places.
struct Mover {
    const SymbolStore &store;
    std::vector<bool> holes; // of each part: its pads go through the board
    std::vector<bool> chip;  // turned half round only, so that rows of pins stay side by side

    Mover(const Pcb &b, const SymbolStore &s) : store(s), holes(b.parts.size()), chip(b.parts.size()) {
        std::vector<int> pads(b.parts.size());
        for (const PlacedPad &p : placed_pads(b, s)) {
            const auto i = static_cast<std::size_t>(p.part);
            holes[i] = holes[i] || p.pad->drill;
            chip[i] = ++pads[i] > 4;
        }
    }

    bool fits(const Pcb &b, const std::vector<std::size_t> &moved) const {
        std::vector<Box> bodies;
        for (const PcbPart &x : b.parts)
            bodies.push_back(body_of(x, store));
        const int edge = b.rules.edge;
        const Box in{b.outline.left + edge, b.outline.top + edge, b.outline.right - edge, b.outline.bottom - edge};
        for (const std::size_t i : moved) {
            if (!in.contains({bodies[i].left, bodies[i].top}) || !in.contains({bodies[i].right, bodies[i].bottom}))
                return false;
            for (const Hole &h : b.holes)
                if (overlap(bodies[i], keepout_of(h), kGap))
                    return false;
            for (std::size_t j = 0; j < bodies.size(); j++)
                if (j != i && (holes[i] || holes[j] || b.parts[i].place.mirror == b.parts[j].place.mirror) &&
                    overlap(bodies[i], bodies[j], kGap))
                    return false;
        }
        return true;
    }

    // Another placement: near a connection that found no way, or anywhere when all did, either one part moves or
    // turns, or all parts on one side of that place move away together, which opens a channel for tracks.
    bool change(Pcb &b, const std::vector<Missing> &failed, std::mt19937 &random) const {
        auto pick = [&](int n) { return std::uniform_int_distribution<int>(0, n - 1)(random); };
        std::vector<Box> bodies;
        std::vector<double> weight;
        for (const PcbPart &x : b.parts) {
            const Box &body = bodies.emplace_back(body_of(x, store));
            double w = x.locked ? 0 : 1;
            for (const Missing &m : failed)
                if (!x.locked && (body.contains(m.a) || body.contains(m.b)))
                    w += 3;
            weight.push_back(w);
        }
        if (std::all_of(weight.begin(), weight.end(), [](double w) { return w == 0; }))
            return false;
        std::discrete_distribution<std::size_t> part(weight.begin(), weight.end());
        for (int tries = 0; tries < 200; tries++) {
            Pcb trial = b;
            std::vector<std::size_t> moved;
            const std::size_t i = part(random);
            const int far = kStep * (1 + pick(4));
            const Point way = std::array<Point, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}[static_cast<std::size_t>(pick(4))];
            if (pick(3) == 0) {
                Point at{(bodies[i].left + bodies[i].right) / 2, (bodies[i].top + bodies[i].bottom) / 2};
                if (!failed.empty()) {
                    const Missing &m = failed[static_cast<std::size_t>(pick(static_cast<int>(failed.size())))];
                    at = {(m.a.x + m.b.x) / 2, (m.a.y + m.b.y) / 2};
                }
                for (std::size_t j = 0; j < b.parts.size(); j++) {
                    const Point c{(bodies[j].left + bodies[j].right) / 2, (bodies[j].top + bodies[j].bottom) / 2};
                    if (!b.parts[j].locked && (c.x - at.x) * way.x + (c.y - at.y) * way.y >= 0) {
                        trial.parts[j].place.at = trial.parts[j].place.at + Point{way.x * far, way.y * far};
                        moved.push_back(j);
                    }
                }
            } else {
                Placement &p = trial.parts[i].place;
                if (pick(4) == 0) { // turned about its middle
                    p.rotation = (p.rotation + (chip[i] ? 2 : 1 + 2 * pick(2))) & 3;
                    const Box now = body_of(trial.parts[i], store);
                    auto snap = [](int v) { return static_cast<int>(std::lround(v / 2.0 / kStep)) * kStep; };
                    p.at = p.at + Point{snap(bodies[i].left + bodies[i].right - now.left - now.right),
                                        snap(bodies[i].top + bodies[i].bottom - now.top - now.bottom)};
                } else {
                    p.at = p.at + Point{way.x * far, way.y * far};
                    if (pick(3) == 0)
                        p.at = p.at + Point{way.y * kStep * (pick(5) - 2), way.x * kStep * (pick(5) - 2)};
                }
                moved.push_back(i);
            }
            if (!moved.empty() && fits(trial, moved)) {
                b = std::move(trial);
                return true;
            }
        }
        return false;
    }
};

} // namespace

RoomMade make_room(const Schematic &s, Pcb &b, const SymbolStore &store, const RouteControl &given,
                   const std::function<void(const RoomProgress &)> &progress) {
    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    auto after = [&](double seconds) {
        return start + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(seconds));
    };
    b.tracks.clear();
    b.vias.clear();
    const Pcb was = b;
    const Mover mover(b, store);
    struct Best {
        Pcb board;
        Routed routed;
        Score score;
    };
    auto lay = [&](Pcb board, clock::time_point until, unsigned order) {
        RouteControl c;
        c.stop = given.stop;
        c.deadline = until;
        Routed r = route_quickly(s, board, store, c, order);
        const Score score{r.failed.size(), copper_length(board)};
        return Best{std::move(board), std::move(r), score};
    };
    // Two thirds of the time go to trying placements, each routed quickly; the rest to routing the best with care.
    const auto explore = after(given.seconds * 2 / 3);
    Best best = lay(b, after(given.seconds / 4), 0);
    const Score first = best.score;
    const double each = std::max(1.0, 2 * std::chrono::duration<double>(clock::now() - start).count());
    RoomProgress told;
    std::mutex lock;
    auto tell = [&] { // with the lock
        told.left = static_cast<int>(best.score.left);
        told.length = best.score.length / 100;
        if (progress)
            progress(told);
    };
    tell();
    auto work = [&](unsigned seed) {
        std::mt19937 random(seed);
        while (clock::now() < explore && !given.stopped()) {
            Pcb trial;
            std::vector<Missing> failed;
            {
                const std::lock_guard hold(lock);
                trial = best.board;
                failed = best.routed.failed;
            }
            trial.tracks.clear();
            trial.vias.clear();
            for (int moves = 1 + static_cast<int>(random() % 3); moves > 0; moves--)
                if (!mover.change(trial, failed, random))
                    return;
            const auto until = std::min(explore, clock::now() + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(each)));
            Best found = lay(std::move(trial), until, random() % 4);
            const std::lock_guard hold(lock);
            told.tries++;
            if (found.score < best.score) {
                best = std::move(found);
                told.better++;
            }
            tell();
        }
    };
    std::vector<std::thread> pool;
    for (unsigned k = 1; k < std::clamp(std::thread::hardware_concurrency(), 1u, 16u); k++)
        pool.emplace_back(work, k);
    work(1000);
    for (std::thread &t : pool)
        t.join();
    told.finishing = true;
    tell();
    if (!given.stopped()) {
        RouteControl c;
        c.stop = given.stop;
        c.seconds = std::max(1.0, given.seconds - std::chrono::duration<double>(clock::now() - start).count());
        Pcb careful = best.board;
        careful.tracks.clear();
        careful.vias.clear();
        Routed r = autoroute(s, careful, store, c);
        if (const Score score{r.failed.size(), copper_length(careful)}; score < best.score)
            best = {std::move(careful), std::move(r), score};
    }
    RoomMade out;
    out.routed = std::move(best.routed);
    out.left_before = first.left;
    out.before = first.length;
    out.after = best.score.length;
    b = std::move(best.board);
    for (std::size_t i = 0; i < b.parts.size(); i++)
        out.moved += b.parts[i].place.at != was.parts[i].place.at || b.parts[i].place.rotation != was.parts[i].place.rotation;
    return out;
}

} // namespace theseus
