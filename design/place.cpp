// SPDX-License-Identifier: AGPL-3.0-or-later
#include "place.h"

#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>

namespace theseus {

namespace {

constexpr int kGrid = 127; // where the origin of a part may go

struct Look { // a part turned by some quarter turns, from its origin
    std::vector<Point> pads;
    Box body; // with half the gap all round
};

struct Piece {
    std::size_t index; // in the board
    bool fixed;
    bool holes;  // through-hole pads: in the way on both sides
    bool back;
    int turn;
    Point at;
    std::array<Look, 4> looks;
    std::vector<std::pair<int, int>> pins; // net, pad of the look
    std::vector<int> nets;                 // without repeats
};

Box moved(const Box &b, Point by) { return {b.left + by.x, b.top + by.y, b.right + by.x, b.bottom + by.y}; }

double overlap(const Box &a, const Box &c) {
    const double w = std::min(a.right, c.right) - std::max(a.left, c.left), h = std::min(a.bottom, c.bottom) - std::max(a.top, c.top);
    return w > 0 && h > 0 ? w * h : 0;
}

double outside(const Box &a, const Box &region) {
    const double area = double(a.right - a.left) * (a.bottom - a.top);
    return area - overlap(a, region);
}

// A part's body with room around it for its tracks: more for parts with many pins.
Box spaced(const Box &body, std::size_t pads, int gap) {
    const int room = gap / 2 + static_cast<int>(pads) * 4;
    return {body.left - room, body.top - room, body.right + room, body.bottom + room};
}

// The width and height of a board of this shape that holds parts covering `area`, with `edge` all round.
Point board_for(double area, double aspect, int edge) {
    const double h = std::sqrt(1.8 * area / aspect), w = h * aspect;
    return {static_cast<int>(w) + 2 * edge, static_cast<int>(h) + 2 * edge};
}

class Placer {
  public:
    Placer(const Schematic &s, Pcb &b, const SymbolStore &store, int gap, bool keep) : b_(&b), keep_(keep) {
        const Netlist sheet = extract_netlist(s, store);
        std::map<std::string, int> net_ids;
        std::vector<std::size_t> capacitors;
        std::vector<std::pair<std::size_t, std::vector<std::pair<int, int>>>> chips; // and their supply pads
        for (std::size_t i = 0; i < b.parts.size(); i++) {
            const PcbPart &part = b.parts[i];
            const ModuleInfo *m = store.module(part.module);
            if (!m)
                continue;
            Piece p{i, part.locked, false, part.place.mirror, part.place.rotation, part.place.at, {}, {}, {}};
            std::vector<std::string> pad_nets;
            std::vector<bool> pad_supply; // the pad is a supply pin of the part
            for (int turn = 0; turn < 4; turn++) {
                Pcb one;
                one.parts = {part};
                one.parts[0].place.at = {0, 0};
                one.parts[0].place.rotation = turn;
                const std::vector<PlacedPad> pads = placed_pads(one, store);
                Look &l = p.looks[static_cast<std::size_t>(turn)];
                for (const PlacedPad &x : pads) {
                    l.pads.push_back(x.at);
                    p.holes |= x.pad->drill > 0;
                    if (turn == 0) {
                        std::string net;
                        if (is_supply_symbol(part.module))
                            net = supply_net(part, store);
                        else if (x.pin >= 0)
                            if (const auto it = sheet.pin_nets.find({part.ref, m->pins[static_cast<std::size_t>(x.pin)].name});
                                it != sheet.pin_nets.end())
                                net = it->second;
                        pad_nets.push_back(net);
                        const std::string type = x.pin >= 0 ? m->pins[static_cast<std::size_t>(x.pin)].type : std::string();
                        pad_supply.push_back(type == "power" || type == "ground");
                    }
                }
                l.body = spaced(body_of(one.parts[0], store), pads.size(), gap);
            }
            std::vector<std::pair<int, int>> supplies; // net, pad
            for (std::size_t k = 0; k < pad_nets.size(); k++)
                if (!pad_nets[k].empty()) {
                    const auto [it, fresh] = net_ids.try_emplace(pad_nets[k], static_cast<int>(net_ids.size()));
                    p.pins.push_back({it->second, static_cast<int>(k)});
                    if (pad_supply[k])
                        supplies.push_back({it->second, static_cast<int>(k)});
                }
            if (m->name == "capacitor" && p.pins.size() == 2 && p.pins[0].first != p.pins[1].first)
                capacitors.push_back(pieces_.size());
            else if (!supplies.empty() && p.looks[0].pads.size() > 4)
                chips.push_back({pieces_.size(), supplies});
            pieces_.push_back(std::move(p));
        }
        nets_.resize(net_ids.size());
        for (std::size_t i = 0; i < pieces_.size(); i++)
            for (const auto &[net, pad] : pieces_[i].pins)
                nets_[static_cast<std::size_t>(net)].push_back({static_cast<int>(i), pad});
        weights_.resize(nets_.size());
        for (std::size_t n = 0; n < nets_.size(); n++) {
            const double count = static_cast<double>(nets_[n].size());
            weights_[n] = count < 2 ? 0 : std::min(1.0, 4.0 / count);
        }
        // Decoupling: a capacitor between two supplies of the chips belongs right beside a chip, which the big
        // supply nets do not tell. Each such capacitor is tied to the supply pin of a chip, the biggest chips first
        // and each in turn, as if by a net of its own.
        std::stable_sort(chips.begin(), chips.end(), [&](const auto &x, const auto &y) {
            return pieces_[x.first].looks[0].pads.size() > pieces_[y.first].looks[0].pads.size();
        });
        std::size_t turn = 0;
        for (const std::size_t c : capacitors) {
            if (chips.empty())
                break;
            for (std::size_t tries = 0; tries < chips.size(); tries++) {
                const auto &[chip, supplies] = chips[(turn + tries) % chips.size()];
                const auto both = [&](const std::pair<int, int> &pin) {
                    return std::any_of(supplies.begin(), supplies.end(), [&](const auto &s) { return s.first == pin.first; });
                };
                const auto &pins = pieces_[c].pins;
                if (!both(pins[0]) || !both(pins[1]))
                    continue;
                const auto at = std::find_if(supplies.begin(), supplies.end(), [&](const auto &s) { return s.first == pins[0].first; });
                nets_.push_back({{static_cast<int>(c), pins[0].second}, {static_cast<int>(chip), at->second}});
                weights_.push_back(0.5);
                pieces_[c].nets.push_back(static_cast<int>(nets_.size()) - 1);
                pieces_[chip].nets.push_back(static_cast<int>(nets_.size()) - 1);
                turn = (turn + tries + 1) % chips.size();
                break;
            }
        }
        for (std::size_t i = 0; i < pieces_.size(); i++) {
            for (const auto &[net, pad] : pieces_[i].pins)
                if (weights_[static_cast<std::size_t>(net)] > 0)
                    pieces_[i].nets.push_back(net);
            std::sort(pieces_[i].nets.begin(), pieces_[i].nets.end());
            pieces_[i].nets.erase(std::unique(pieces_[i].nets.begin(), pieces_[i].nets.end()), pieces_[i].nets.end());
        }
        for (const Hole &h : b.holes) // in the way on both sides
            holes_.push_back(keepout_of(h));
        // Where the parts may go: the board, unless they would crowd it.
        const int edge = b.rules.edge + 50;
        double area = 0;
        for (const Box &x : holes_)
            area += double(x.right - x.left) * (x.bottom - x.top);
        for (const Piece &p : pieces_) {
            const Box &x = p.looks[0].body;
            area += double(x.right - x.left) * (x.bottom - x.top);
        }
        const Box &o = b.outline;
        region_ = {o.left + edge, o.top + edge, o.right - edge, o.bottom - edge};
        const double room = double(region_.right - region_.left) * (region_.bottom - region_.top);
        const double aspect = o.right - o.left > 0 && o.bottom - o.top > 0 ? double(o.right - o.left) / (o.bottom - o.top) : 1.25;
        needed_ = board_for(area, aspect, edge);
        const int w = needed_.x - 2 * edge, h = needed_.y - 2 * edge;
        if (region_.right <= region_.left || region_.bottom <= region_.top || room < 1.6 * area) {
            if (keep)
                throw std::runtime_error(too_small());
            region_ = {o.left + edge, o.top + edge, o.left + edge + w, o.top + edge + h};
            grown_ = true;
        }
        span_ = std::hypot(double(region_.right - region_.left), double(region_.bottom - region_.top));
        hpwl_.assign(nets_.size(), 0);
        for (std::size_t n = 0; n < nets_.size(); n++)
            hpwl_[n] = half_perimeter(static_cast<int>(n));
    }

    double wiring() const {
        double sum = 0;
        for (std::size_t n = 0; n < nets_.size(); n++)
            sum += weights_[n] * hpwl_[n];
        return sum;
    }

    void seed(unsigned n) { random_.seed(n); }

    void run(double seconds, const std::atomic<bool> *stop) {
        std::vector<std::size_t> free;
        for (std::size_t i = 0; i < pieces_.size(); i++)
            if (!pieces_[i].fixed)
                free.push_back(i);
        if (free.empty())
            return;
        // Parts that are off the region start somewhere inside it.
        for (const std::size_t i : free) {
            Piece &p = pieces_[i];
            if (outside(body(p), region_) > 0) {
                std::uniform_int_distribution<int> x(region_.left, region_.right), y(region_.top, region_.bottom);
                place(p, {x(random_), y(random_)});
            }
        }
        for (std::size_t n = 0; n < nets_.size(); n++)
            hpwl_[n] = half_perimeter(static_cast<int>(n));
        using clock = std::chrono::steady_clock;
        const auto start = clock::now();
        // The temperature at the start: what random moves cost.
        double sum = 0;
        int samples = 0;
        for (int k = 0; k < 200; k++) {
            const double d = std::abs(try_move(free, 0.3, 1e18, 0.05));
            if (d > 0 && d < 1e15)
                sum += d, samples++;
        }
        const double hot = samples ? 2 * sum / samples : 1000, cold = hot * 1e-4;
        // A number of moves that does not depend on the speed of the computer, so that the same board comes out
        // each time; `seconds` only cuts it short.
        const long moves = 60000L * static_cast<long>(free.size());
        double fraction = 0;
        for (long k = 0; k < moves; k++) {
            fraction = double(k) / moves;
            if ((k & 255) == 0 && (std::chrono::duration<double>(clock::now() - start).count() > seconds ||
                                   (stop && stop->load(std::memory_order_relaxed))))
                break;
            const double t = hot * std::pow(cold / hot, fraction);
            const double reach = std::max(0.02, (1 - fraction) * (1 - fraction));
            try_move(free, reach, t, 0.05 + 3 * fraction * fraction); // overlaps cost more and more
        }
        fits_ = legalize(free);
    }

    // The board with the parts where they went; it grows around them if it had to.
    void finish() {
        for (const Piece &p : pieces_) {
            b_->parts[p.index].place.at = p.at;
            b_->parts[p.index].place.rotation = p.turn;
        }
        if (grown_) {
            // At least the region the parts had, so that they can be arranged again on the same board.
            Box all = region_;
            for (const Piece &p : pieces_) {
                const Box x = body(p);
                all.include({x.left, x.top});
                all.include({x.right, x.bottom});
            }
            const int edge = b_->rules.edge + 50;
            auto snap = [](int v, int up) { return (v + (up ? kGrid - 1 : 0)) / kGrid * kGrid; };
            b_->outline = {snap(all.left - edge, 0), snap(all.top - edge, 0), snap(all.right + edge, 1), snap(all.bottom + edge, 1)};
        }
    }
    bool grown() const { return grown_; }
    bool fits() const { return fits_; }
    std::string too_small() const {
        char text[160];
        std::snprintf(text, sizeof text, "the parts do not fit on the board with room for their tracks: make it about %.0f x %.0f mm",
                      needed_.x / 100.0, needed_.y / 100.0);
        return text;
    }

  private:
    Box body(const Piece &p) const { return moved(p.looks[static_cast<std::size_t>(p.turn)].body, p.at); }
    static Point centre(const Box &x) { return {(x.left + x.right) / 2, (x.top + x.bottom) / 2}; }
    static Point snap(Point p) {
        auto one = [](int v) { return static_cast<int>(std::lround(double(v) / kGrid)) * kGrid; };
        return {one(p.x), one(p.y)};
    }
    // Puts the middle of the body at `middle`, on the grid.
    void place(Piece &p, Point middle) {
        const Point c = centre(p.looks[static_cast<std::size_t>(p.turn)].body);
        p.at = snap({middle.x - c.x, middle.y - c.y});
    }
    bool collide(const Piece &a, const Piece &c) const { return a.holes || c.holes || a.back == c.back; }

    double half_perimeter(int n) const {
        const auto &list = nets_[static_cast<std::size_t>(n)];
        if (list.size() < 2)
            return 0;
        int x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
        for (const auto &[i, pad] : list) {
            const Piece &p = pieces_[static_cast<std::size_t>(i)];
            const Point q = p.looks[static_cast<std::size_t>(p.turn)].pads[static_cast<std::size_t>(pad)];
            x0 = std::min(x0, q.x + p.at.x), x1 = std::max(x1, q.x + p.at.x);
            y0 = std::min(y0, q.y + p.at.y), y1 = std::max(y1, q.y + p.at.y);
        }
        return double(x1 - x0) + double(y1 - y0);
    }

    // Overlap with the others and with the outside, for the parts in `moving`, each pair once.
    double crowding(const std::vector<std::size_t> &moving) const {
        double sum = 0;
        for (std::size_t m = 0; m < moving.size(); m++) {
            const Piece &p = pieces_[moving[m]];
            const Box a = body(p);
            sum += outside(a, region_);
            for (const Box &h : holes_)
                sum += overlap(a, h);
            for (std::size_t k = 0; k < pieces_.size(); k++) {
                if (k == moving[m])
                    continue;
                const auto later = std::find(moving.begin(), moving.end(), k);
                if (later != moving.end() && later < moving.begin() + static_cast<std::ptrdiff_t>(m))
                    continue; // counted already
                if (collide(p, pieces_[k]))
                    sum += overlap(a, body(pieces_[k]));
            }
        }
        return sum;
    }

    // One random move: a shift, a swap of two parts or a quarter turn. Kept by the Metropolis rule. Returns the
    // change of cost, whether kept or not.
    double try_move(const std::vector<std::size_t> &free, double reach, double t, double penalty) {
        std::uniform_int_distribution<std::size_t> pick(0, free.size() - 1);
        std::uniform_real_distribution<double> unit(0, 1);
        const double kind = unit(random_);
        std::vector<std::size_t> moving{free[pick(random_)]};
        if (kind < 0.15 && free.size() > 1) {
            std::size_t other = free[pick(random_)];
            if (other == moving[0])
                return 0;
            moving.push_back(other);
        }
        std::vector<int> nets;
        for (const std::size_t i : moving)
            nets.insert(nets.end(), pieces_[i].nets.begin(), pieces_[i].nets.end());
        std::sort(nets.begin(), nets.end());
        nets.erase(std::unique(nets.begin(), nets.end()), nets.end());
        double before = penalty * crowding(moving);
        for (const int n : nets)
            before += weights_[static_cast<std::size_t>(n)] * hpwl_[static_cast<std::size_t>(n)];
        std::vector<std::pair<Point, int>> saved;
        for (const std::size_t i : moving)
            saved.push_back({pieces_[i].at, pieces_[i].turn});
        if (moving.size() == 2) {
            Piece &a = pieces_[moving[0]], &c = pieces_[moving[1]];
            const Point ma = centre(body(a)), mc = centre(body(c));
            place(a, mc);
            place(c, ma);
        } else if (kind < 0.25) {
            Piece &p = pieces_[moving[0]];
            const Point m = centre(body(p));
            // Chips only turn round, so that they stay side by side, as tracks on two sides like it; small parts
            // turn by quarters.
            const bool chip = p.looks[0].pads.size() > 4;
            p.turn = (p.turn + (chip ? 2 : unit(random_) < 0.5 ? 1 : 3)) & 3;
            place(p, m);
        } else {
            Piece &p = pieces_[moving[0]];
            const double r = reach * span_ / 2 + kGrid;
            std::uniform_real_distribution<double> d(-r, r);
            p.at = snap({p.at.x + static_cast<int>(d(random_)), p.at.y + static_cast<int>(d(random_))});
        }
        std::vector<double> old;
        double after = penalty * crowding(moving);
        for (const int n : nets) {
            old.push_back(hpwl_[static_cast<std::size_t>(n)]);
            hpwl_[static_cast<std::size_t>(n)] = half_perimeter(n);
            after += weights_[static_cast<std::size_t>(n)] * hpwl_[static_cast<std::size_t>(n)];
        }
        const double delta = after - before;
        if (delta <= 0 || unit(random_) < std::exp(-delta / t))
            return delta;
        for (std::size_t k = 0; k < moving.size(); k++)
            pieces_[moving[k]].at = saved[k].first, pieces_[moving[k]].turn = saved[k].second;
        for (std::size_t k = 0; k < nets.size(); k++)
            hpwl_[static_cast<std::size_t>(nets[k])] = old[k];
        return delta;
    }

    // Parts that still overlap go to the nearest free place, looking outwards in steps of the grid.
    bool legalize(const std::vector<std::size_t> &free) {
        std::vector<bool> settled(pieces_.size(), false);
        for (std::size_t i = 0; i < pieces_.size(); i++)
            settled[i] = pieces_[i].fixed;
        auto clear = [&](std::size_t i) {
            const Box a = body(pieces_[i]);
            if (outside(a, region_) > 0)
                return false;
            for (const Box &h : holes_)
                if (overlap(a, h) > 0)
                    return false;
            for (std::size_t k = 0; k < pieces_.size(); k++)
                if (k != i && settled[k] && collide(pieces_[i], pieces_[k]) && overlap(a, body(pieces_[k])) > 0)
                    return false;
            return true;
        };
        // The biggest first: small parts find room more easily.
        std::vector<std::size_t> order = free;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) {
            const Box a = pieces_[x].looks[0].body, c = pieces_[y].looks[0].body;
            return double(a.right - a.left) * (a.bottom - a.top) > double(c.right - c.left) * (c.bottom - c.top);
        });
        for (const std::size_t i : order) {
            Piece &p = pieces_[i];
            const Point home = p.at;
            bool found = clear(i);
            for (int ring = 1; !found && ring < 400; ring++)
                for (int k = -ring; k <= ring && !found; k++)
                    for (const Point d : {Point{k, -ring}, Point{k, ring}, Point{-ring, k}, Point{ring, k}}) {
                        p.at = {home.x + d.x * kGrid, home.y + d.y * kGrid};
                        if (clear(i)) {
                            found = true;
                            break;
                        }
                    }
            if (!found) { // the region is full: below it, where the board will grow
                p.at = home;
                if (keep_)
                    return false;
                region_.bottom += pieces_[i].looks[0].body.bottom - pieces_[i].looks[0].body.top;
                grown_ = true;
                for (int ring = 1; ring < 800 && !clear(i); ring++)
                    p.at = {home.x, home.y + ring * kGrid};
            }
            settled[i] = true;
        }
        for (std::size_t n = 0; n < nets_.size(); n++)
            hpwl_[n] = half_perimeter(static_cast<int>(n));
        return true;
    }

    Pcb *b_;
    std::vector<Piece> pieces_;
    std::vector<Box> holes_; // what the heads of the screws cover
    std::vector<std::vector<std::pair<int, int>>> nets_; // piece, pad
    std::vector<double> weights_, hpwl_;
    Box region_;
    double span_ = 1;
    bool grown_ = false, keep_ = true, fits_ = true;
    Point needed_; // the width and height of a board that would hold the parts with room for tracks
    std::mt19937 random_{1};
};

} // namespace

Point room_for_parts(const Pcb &b, const SymbolStore &store, int gap) {
    double area = 0;
    for (const PcbPart &part : b.parts) {
        if (!store.module(part.module))
            continue;
        Pcb one;
        one.parts = {part};
        one.parts[0].place.at = {0, 0};
        one.parts[0].place.rotation = 0;
        const Box x = spaced(body_of(one.parts[0], store), placed_pads(one, store).size(), gap);
        area += double(x.right - x.left) * (x.bottom - x.top);
    }
    const Box &o = b.outline;
    const double aspect = o.right > o.left && o.bottom > o.top ? double(o.right - o.left) / (o.bottom - o.top) : 1.25;
    return board_for(area, aspect, b.rules.edge + 50);
}

Arranged arrange_parts(const Schematic &s, Pcb &b, const SymbolStore &store, double seconds, int gap,
                       const std::atomic<bool> *stop, bool keep_size) {
    Arranged out;
    if (b.parts.empty())
        return out;
    // Several starts, each with its own luck and on its own thread; the shortest wins. How short the nets are
    // foretells well how the router will do.
    constexpr int kStarts = 8;
    const Placer start = [&] {
        if (b.single()) // all tracks share one side: three times the room, if the board has it
            try {
                return Placer(s, b, store, 3 * gap, keep_size);
            } catch (const std::runtime_error &) {
            }
        return Placer(s, b, store, gap, keep_size);
    }();
    out.before = start.wiring() / 100;
    std::vector<Placer> tries(kStarts, start);
    std::vector<std::thread> threads;
    for (int k = 0; k < kStarts; k++)
        threads.emplace_back([&, k] {
            tries[static_cast<std::size_t>(k)].seed(static_cast<unsigned>(k + 1));
            tries[static_cast<std::size_t>(k)].run(seconds, stop);
        });
    for (std::thread &t : threads)
        t.join();
    std::optional<Placer> best;
    for (Placer &p : tries)
        if (p.fits() && (!best || p.wiring() < best->wiring()))
            best = std::move(p);
    if (!best) // no start found room for every part; the board stays as it was
        throw std::runtime_error(start.too_small());
    out.after = best->wiring() / 100;
    best->finish();
    b.tracks.clear();
    b.vias.clear();
    out.grown = best->grown();
    return out;
}

} // namespace theseus
