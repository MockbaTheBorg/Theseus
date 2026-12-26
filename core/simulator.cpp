// SPDX-License-Identifier: AGPL-3.0-or-later
#include "simulator.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace theseus {

namespace {
// Drivers overlap briefly whenever a bus changes hands. Longer fights are reported.
constexpr Time kConflictReport = 10 * kNs;
constexpr int kMaxDeltas = 10'000;
} // namespace

int Simulator::add_net(std::string name) {
    nets_.emplace_back().name = std::move(name);
    return net_count() - 1;
}

int Simulator::add_module(std::string ref, std::unique_ptr<Module> m, int pin_count, std::vector<PinRange> buses) {
    int id = module_count();
    ModuleSlot &s = modules_.emplace_back();
    s.ref = std::move(ref);
    s.impl = std::move(m);
    s.pin_count = pin_count;
    s.buses = std::move(buses);
    s.nets.assign(pin_count, -1);
    return id;
}

void Simulator::connect(int module, int pin, int net, bool listens_only) {
    ModuleSlot &s = modules_.at(module);
    int &slot = s.nets.at(pin);
    if (slot >= 0)
        throw std::runtime_error(s.ref + ": pin connected to both '" + nets_[slot].name + "' and '" +
                                 nets_.at(net).name + "'");
    slot = net;
    nets_[net].possible_drivers += !listens_only;
}

void Simulator::build_groups() {
    // Widest buses first, so that a narrow chip on a wide bus does not split it.
    std::vector<std::pair<const ModuleSlot *, PinRange>> buses;
    for (const ModuleSlot &m : modules_)
        for (PinRange r : m.buses)
            buses.push_back({&m, r});
    std::stable_sort(buses.begin(), buses.end(),
                     [](const auto &a, const auto &b) { return a.second.count > b.second.count; });

    auto place = [&](int net, bool fresh_group) {
        if (fresh_group)
            groups_.emplace_back();
        Net &n = nets_[net];
        n.group = static_cast<int>(groups_.size()) - 1;
        n.bit = static_cast<int>(groups_.back().nets.size());
        groups_.back().nets.push_back(net);
    };
    for (const auto &[m, r] : buses) {
        bool fresh = true;
        for (int p = r.first; p < r.first + r.count; p++) {
            int net = m->nets.at(p);
            if (net < 0 || nets_[net].group >= 0 || nets_[net].solved)
                continue;
            place(net, fresh || groups_.back().nets.size() == 64);
            fresh = false;
        }
    }
    for (int i = 0; i < net_count(); i++)
        if (nets_[i].group < 0)
            place(i, true);
    change_times_.assign(nets_.size() + 64, 0); // the last 64 are for open_
    Time *times = change_times_.data();
    for (Group &g : groups_) {
        g.state.now = Levels::of(Level::Z);
        g.state.changed_at = times;
        times += g.nets.size();
    }
    open_.now = Levels::of(Level::Z);
    open_.changed_at = times;

    // Pointers into connections_ are taken below, so it must not grow any more.
    std::size_t pins = 0;
    for (const ModuleSlot &m : modules_)
        pins += static_cast<std::size_t>(m.pin_count);
    connections_.reserve(pins);

    for (int id = 0; id < module_count(); id++) {
        ModuleSlot &m = modules_[id];
        m.map.resize(m.pin_count);
        m.refs.assign(m.pin_count, {&open_, 0, 1});
        m.watch.resize(m.pin_count / 64 + 1);
        for (int p = 0; p < m.pin_count; p++) {
            if (m.nets[p] < 0)
                continue;
            const Net &n = nets_[m.nets[p]];
            Group *g = &groups_[n.group];
            Connection *last = connections_.empty() ? nullptr : &connections_.back();
            if (last && last->module == &m && last->pin + last->count == p && p % 64 && last->group == g &&
                last->bit + last->count == n.bit)
                last->count++;
            else
                connections_.push_back({&m, g, p, n.bit, 1, false, false, {}, {}});
            Connection &c = connections_.back();
            m.map[p] = {&c, p - c.pin};
            m.refs[p] = {&g->state, static_cast<std::uint8_t>(n.bit), 1};
            if (n.solved && id == solver_module_)
                g->solver = &c;
        }
        for (int p = m.pin_count - 2; p >= 0; p--)
            if (m.map[p].connection && m.map[p].connection == m.map[p + 1].connection)
                m.refs[p].run = m.refs[p + 1].run + 1;
        m.impl->link = {this, m.refs.data(), m.watch.data(), &now_, options_.corner, options_.strict,
                        options_.seed * 1'000'003 + id, &m};
    }
}

void Simulator::start() {
    if (solver_module_ >= 0)
        solver_ = dynamic_cast<NetSolver *>(modules_[solver_module_].impl.get());
    build_groups();
    build_gates();
    build_waves();
    for (ModuleSlot &m : modules_)
        if (m.on)
            m.impl->start();
    started_ = true;
    for (Wave &w : waves_) {
        for (const Wave::Output &o : w.outputs)
            drive_connection(*o.connection, Levels::from(level(o.initial)), o.mask, 0, DelayMode::Inertial);
        arrange_wave(w);
    }
    queue_waves();
    for (Gate &g : gates_)
        if (!g.in_wave)
            evaluate(g);
    run_until(0);
}

// ---------------------------------------------------------------- gates

// Flattens the gates of all chips into one table, linked to the nets they read.
void Simulator::build_gates() {
    for (ModuleSlot &m : modules_) {
        const auto *p = dynamic_cast<const Primitive *>(m.impl.get());
        if (!p)
            continue;
        for (const Primitive::Gate &d : p->gates()) {
            const PinMap out = m.map.at(d.out);
            if (!out.connection)
                continue;
            const Corner c = options_.corner;
            // Gates with all inputs tied together are inverters or buffers too.
            const bool tied = std::all_of(d.in.begin(), d.in.end(), [&](int pin) {
                return m.nets[pin] == m.nets[d.in[0]] && (d.in.size() == 1 || m.nets[pin] >= 0);
            });
            const bool plain = tied && d.in_low.empty() && d.enable.empty() && !d.open_collector &&
                               (d.in.size() == 1 || (d.kind != Primitive::Gate::Xor && !d.in.empty()));
            const int id = static_cast<int>(gates_.size());
            gates_.push_back({d.kind, d.invert, d.open_collector, d.floating_high, false, false, Level::Z,
                              0, 0,
                              static_cast<int>(gate_inputs_.size()), out.connection,
                              Word(1) << (out.connection->bit + out.offset), d.rise.at(c), d.fall.at(c), d.on.at(c),
                              d.off.at(c), plain ? m.nets[d.in[0]] : -1, m.nets[d.out],
                              static_cast<int>(&m - modules_.data()), !m.on});
            auto reads = [&](int pin, bool active, std::uint8_t &count) {
                const PinRef &r = m.refs.at(pin);
                const Word bit = Word(1) << r.bit;
                auto same = std::find_if(gate_inputs_.end() - count, gate_inputs_.end(), [&](const Gate::Input &i) {
                    return i.net == &r.group->now && !(i.mask & bit); // the same bit twice matters to an XOR
                });
                if (same == gate_inputs_.end()) {
                    same = gate_inputs_.insert(same, {&r.group->now, 0, 0});
                    count++;
                }
                same->mask |= bit;
                same->low |= active ? 0 : bit;
                if (m.nets[pin] < 0)
                    return;
                std::vector<GateInput> &users = groups_[nets_[m.nets[pin]].group].gates;
                if (users.empty() || users.back().gate != id)
                    users.push_back({0, id});
                users.back().mask |= Word(1) << r.bit;
            };
            for (int pin : d.in)
                reads(pin, true, gates_.back().inputs);
            for (int pin : d.in_low)
                reads(pin, false, gates_.back().inputs);
            for (const auto &e : d.enable)
                reads(e.pin, e.active, gates_.back().enables);
        }
    }
}

void Simulator::evaluate(Gate &g) {
    if (g.unpowered)
        return;
    const Gate::Input *in = &gate_inputs_[g.first], *enable = in + g.inputs, *end = enable + g.enables;
    const Word floating = g.floating_high ? 0 : ~Word(0); // the undriven bits that are unknown
    Word wrong = 0, doubt = 0;
    for (const Gate::Input *i = enable; i < end; i++) {
        const Word unknown = (i->net->x | (i->net->z & floating)) & i->mask;
        doubt |= unknown;
        wrong |= ~(i->net->val ^ i->low) & i->mask & ~unknown;
    }
    const bool enabled = !wrong;
    Level out = Level::Z;
    g.held = 0;
    if (enabled) {
        // A known 0 settles an AND and a known 1 settles an OR, whatever the other inputs are.
        Word unknown = 0, settles = 0;
        bool v;
        if (g.kind == Primitive::Gate::Xor) {
            int odd = 0;
            for (const Gate::Input *i = in; i < enable; i++) {
                unknown |= (i->net->x | (i->net->z & floating)) & i->mask;
                odd += std::popcount((i->net->val ^ i->low) & i->mask);
            }
            v = odd & 1;
        } else {
            const Word flip = g.kind == Primitive::Gate::And ? ~Word(0) : 0; // look for zeros, or for ones
            for (const Gate::Input *i = in; i < enable; i++) {
                const Word u = (i->net->x | (i->net->z & floating)) & i->mask;
                unknown |= u;
                if ((settles = (i->net->val ^ i->low ^ flip) & i->mask & ~u)) { // the rest cannot change it
                    if (!g.enables) {
                        g.held = settles;
                        g.held_net = i->net;
                    }
                    break;
                }
            }
            v = flip ? !settles : settles != 0;
        }
        if ((unknown && !settles) || doubt)
            out = Level::X;
        else if (!(g.open_collector && v != g.invert))
            out = level(v != g.invert);
    }
    if (out == g.last)
        return;
    Time delay = out == Level::Low ? g.fall : g.rise;
    if (!enabled)
        delay = g.off;
    else if (g.enables && g.last == Level::Z)
        delay = std::max(delay, g.on);
    g.last = out;
    drive_connection(*g.out, Levels::from(out), g.out_mask, now_ + delay, DelayMode::Inertial);
}

// ---------------------------------------------------------------- event queue

void Simulator::Queue::spill() {
    const std::size_t n = near_.size() / 2;
    horizon_ = near_[n - 1].time;
    for (std::size_t i = 0; i < n; i++) {
        far_.push_back(near_[i]);
        std::push_heap(far_.begin(), far_.end(), later);
    }
    near_.erase(near_.begin(), near_.begin() + static_cast<std::ptrdiff_t>(n));
}

void Simulator::Queue::refill() {
    while (!far_.empty() && near_.size() < kNear / 2) {
        near_.push_back(far_.front());
        std::pop_heap(far_.begin(), far_.end(), later);
        far_.pop_back();
    }
    std::reverse(near_.begin(), near_.end());
    horizon_ = far_.empty() ? kNever : far_.front().time;
}

// ---------------------------------------------------------------- clock trees

void Simulator::build_waves() {
    std::vector<std::vector<int>> buffers(nets_.size()); // plain buffers and inverters, by input net
    for (std::size_t i = 0; i < gates_.size(); i++)
        if (gates_[i].in_net >= 0)
            buffers[gates_[i].in_net].push_back(static_cast<int>(i));

    struct Node {
        int net;
        Time rise, fall;
        bool initial; // level before the clock starts
    };
    for (const ModuleSlot &m : modules_) {
        const auto *p = dynamic_cast<const Primitive *>(m.impl.get());
        if (!p || !m.on)
            continue;
        for (const Primitive::Clock &c : p->clocks()) {
            const PinMap pin = m.map.at(c.pin);
            if (!pin.connection)
                continue;
            Wave w;
            w.period = c.period;
            const Time period = static_cast<Time>(c.period), high = static_cast<Time>(c.high);
            w.first_edge = period - high;
            auto wrap = [&](Time t) { return (t % period + period) % period; };
            auto add = [&](Connection *to, Word mask, const Node &n) {
                w.outputs.push_back({to, mask, wrap(n.rise), wrap(n.fall), n.initial,
                                     nets_[n.net].possible_drivers == 1, false});
            };
            std::vector<Node> todo{{m.nets[c.pin], period - high, period, false}};
            add(pin.connection, Word(1) << (pin.connection->bit + pin.offset), todo[0]);
            while (!todo.empty()) {
                const Node n = todo.back();
                todo.pop_back();
                if (nets_[n.net].possible_drivers != 1) // something else may change the level here
                    continue;
                const Time up = wrap(n.fall - n.rise); // the high time
                for (int id : buffers[n.net]) {
                    Gate &g = gates_[id];
                    // A pulse shorter than the delay is swallowed. Leave that to the event engine.
                    if (g.in_wave || g.unpowered || std::max(g.rise, g.fall) >= std::min(up, period - up))
                        continue;
                    const Node out{g.out_net, (g.invert ? n.fall : n.rise) + g.rise,
                                   (g.invert ? n.rise : n.fall) + g.fall, n.initial != g.invert};
                    g.in_wave = true;
                    add(g.out, g.out_mask, out);
                    todo.push_back(out);
                }
            }
            waves_.push_back(std::move(w));
        }
    }
}

// Decides which outputs need real edges, and continues from now_.
void Simulator::arrange_wave(Wave &w) {
    w.edges.clear();
    for (Wave::Output &o : w.outputs) {
        Group &g = *o.connection->group;
        const bool feeds_gate = std::any_of(g.gates.begin(), g.gates.end(),
                                            [&](const GateInput &i) { return !gates_[i.gate].in_wave; });
        o.lazy = o.exclusive && g.listeners.empty() && !feeds_gate && g.nets.size() == 1 && !on_net;
        g.lazy = o.lazy;
        if (o.lazy)
            continue;
        w.edges.push_back({o.rise, o.connection, o.mask, true});
        w.edges.push_back({o.fall, o.connection, o.mask, false});
    }
    std::stable_sort(w.edges.begin(), w.edges.end(),
                     [](const Wave::Edge &a, const Wave::Edge &b) { return a.offset < b.offset; });
    w.quiet = w.direct = false; // until its next edge
    w.listen = !on_net;
    w.next = 0;
    w.cycle = std::floor(static_cast<double>(now_) / w.period);
    w.start = static_cast<Time>(w.cycle * w.period);
    while (w.next < w.edges.size() && w.start + w.edges[w.next].offset < std::max(now_ + (now_ > 0), w.first_edge))
        w.next++;
    if (w.next == w.edges.size() && !w.edges.empty()) {
        w.start = static_cast<Time>(++w.cycle * w.period);
        w.next = 0;
    }
}

void Simulator::queue_waves() {
    wave_queue_.clear();
    for (std::size_t i = 0; i < waves_.size(); i++)
        if (const Wave &w = waves_[i]; !w.edges.empty())
            wave_queue_.push_back({wake_time(w), static_cast<int>(i)});
    std::make_heap(wave_queue_.begin(), wave_queue_.end(), std::greater<>());
    quiet_ = std::any_of(waves_.begin(), waves_.end(), [](const Wave &w) { return w.quiet; });
    tuned_ = std::any_of(waves_.begin(), waves_.end(), [](const Wave &w) { return w.quiet || w.direct; });
}

Time Simulator::next_loud_edge(const Wave &w) const {
    for (std::size_t i = w.next; i < w.edges.size(); i++)
        if (!w.edges[i].quiet)
            return w.start + w.edges[i].offset;
    const Time start = static_cast<Time>((w.cycle + 1) * w.period);
    for (const Wave::Edge &e : w.edges) // one of them is never quiet
        if (!e.quiet)
            return start + e.offset;
    return kNever;
}

// Most CPUs wait for one of the two edges of their clock. The other one then costs no visit: its level is
// brought up to date before anything else happens after it, so nobody can see the difference.
[[gnu::noinline, gnu::cold]] void Simulator::find_quiet_edges(Wave &w) {
    w.listen = false;
    std::size_t quiet = 0;
    w.direct = true;
    for (Wave::Edge &e : w.edges) {
        const Connection &c = *e.connection;
        Group &g = *c.group;
        const bool gated = std::any_of(g.gates.begin(), g.gates.end(),
                                       [&](const GateInput &i) { return !gates_[i.gate].in_wave; });
        const bool plain = c.drives && g.nets.size() == 1 && g.drivers.size() == 1 && !g.solver && !gated;
        w.direct &= plain && (&e == w.edges.data() || (&e)[-1].offset != e.offset);
        e.quiet = plain &&
                  std::none_of(g.listeners.begin(), g.listeners.end(), [&](const Listener &l) {
                      const PinWatch &p = *l.watch;
                      return (p.any | (e.high ? p.rise : p.fall)) >> l.left & 1;
                  });
        quiet += e.quiet;
    }
    if (quiet == w.edges.size()) // everybody sleeps
        w.edges[0].quiet = false, quiet--;
    w.quiet = quiet > 0;
    quiet_ |= w.quiet;
    tuned_ |= w.quiet || w.direct;
    if (w.quiet) // a module that wants more from here on has to say so again: see attach()
        for (const Wave::Edge &e : w.edges)
            for (const Listener &l : e.connection->group->listeners)
                l.watch->attached &= ~(Word(1) << l.left);
}

[[gnu::noinline]] void Simulator::apply_quiet_edges() {
    for (Wave &w : waves_)
        while (w.quiet && w.edges[w.next].quiet && w.next_time() <= now_) {
            const Wave::Edge &e = w.edges[w.next];
            Group &g = *e.connection->group;
            e.connection->drive.blend({e.high ? e.mask : 0, 0, 0, 0}, e.mask);
            g.state.now = e.connection->drive;
            g.state.last_change = g.state.changed_at[0] = w.next_time();
            events_++;
            w.step();
        }
}

// Gives a group new levels and marks the modules that want to know.
inline void Simulator::publish(Group &g, const Levels &r, Word changed) {
    const Levels old = g.state.now;
    g.state.now = r;
    g.state.last_change = now_;
    for (Word m = changed; m; m &= m - 1)
        g.state.changed_at[std::countr_zero(m)] = now_;
    if (on_net)
        for (Word m = changed; m; m &= m - 1)
            on_net(g.nets[std::countr_zero(m)], r.at(std::countr_zero(m)));

    for (const GateInput &i : g.gates)
        if (Gate &gate = gates_[i.gate]; (changed & i.mask) && !gate.dirty && !gate.in_wave &&
                                          (!gate.held || (gate.held_net == &g.state.now && changed & gate.held))) {
            gate.dirty = true;
            dirty_gates_.push_back(i.gate);
        }
    if (g.listeners.empty())
        return;

    const Word valid = changed & ~r.invalid();
    const Word rise = valid & r.val & ~old.val, fall = valid & ~r.val & old.val & ~(old.z | old.x);
    for (const Listener &l : g.listeners) {
        PinWatch &w = *l.watch;
        auto pins = [&](Word v) { return (v & l.mask) >> l.right << l.left; };
        const Word here = pins(changed);
        if (!(here & (w.any | w.rise | w.fall)))
            continue;
        Word hit = (here & w.any) | (pins(rise) & w.rise) | (pins(fall) & w.fall);
        if (!hit)
            continue;
        w.changed |= hit;
        if (!l.module->dirty) {
            l.module->dirty = true;
            dirty_modules_.push_back(l.module);
        }
    }
}

void Simulator::run_waves() {
    while (wave_time() == now_) {
        Wave &w = waves_[wave_queue_.front().second];
        if (w.listen) [[unlikely]]
            find_quiet_edges(w);
        while (w.next_time() == now_) {
            const Wave::Edge &e = w.edges[w.next];
            Connection &c = *e.connection;
            Group &g = *c.group;
            const Levels l{e.high ? e.mask : 0, 0, 0, 0};
            if (c.drives && g.nets.size() == 1 && g.drivers.size() == 1 && !g.solver) { // the usual clock net
                const Word changed = c.drive.differs(l) & e.mask;
                c.drive.blend(l, e.mask);
                if (changed)
                    publish(g, c.drive, changed);
            } else {
                set_drive(c, l, e.mask);
            }
            events_++;
            w.step();
        }
        const Time next = wake_time(w);
        if (wave_queue_.size() == 1) {
            wave_queue_.front().first = next;
        } else {
            std::pop_heap(wave_queue_.begin(), wave_queue_.end(), std::greater<>());
            wave_queue_.back().first = next;
            std::push_heap(wave_queue_.begin(), wave_queue_.end(), std::greater<>());
        }
    }
}

bool Simulator::wave_level(const Wave &w, const Wave::Output &o) const {
    if (now_ < w.first_edge)
        return o.initial;
    const Time period = static_cast<Time>(w.period);
    const Time phase = now_ - static_cast<Time>(std::floor(static_cast<double>(now_) / w.period) * w.period);
    return (phase - o.rise + period) % period < (phase - o.fall + period) % period;
}

// After a chip was switched on or off, other gates may belong to the clock trees.
void Simulator::rebuild_waves() {
    update_lazy();
    std::vector<int> left;
    for (std::size_t i = 0; i < gates_.size(); i++)
        if (Gate &g = gates_[i]; std::exchange(g.in_wave, false)) {
            g.last = g.out->drive.val & g.out_mask ? Level::High : Level::Low;
            left.push_back(static_cast<int>(i));
        }
    for (const Wave &w : waves_)
        for (const Wave::Output &o : w.outputs)
            o.connection->group->lazy = false;
    waves_.clear();
    build_waves();
    for (Wave &w : waves_) {
        arrange_wave(w);
        for (const Wave::Output &o : w.outputs) {
            cancel_pending(*o.connection, o.mask);
            if (!o.lazy)
                drive_connection(*o.connection, Levels::from(level(wave_level(w, o))), o.mask, now_,
                                 DelayMode::Inertial);
        }
    }
    update_lazy();
    queue_waves();
    for (int i : left)
        if (!gates_[i].in_wave)
            evaluate(gates_[i]);
}

void Simulator::cancel_pending(Connection &c, Word mask) {
    for (std::uint32_t i : c.pending)
        changes_[i].mask &= ~mask;
}

void Simulator::Queue::forget(int module) {
    auto its = [&](const Event &e) { return e.module == module; };
    std::erase_if(near_, its);
    std::erase_if(far_, its);
    std::make_heap(far_.begin(), far_.end(), later);
    if (near_.empty() && !far_.empty())
        refill();
}

void Simulator::set_power(int module, bool on) {
    ModuleSlot &m = modules_.at(module);
    if (m.on == on)
        return;
    m.on = on;
    version_++;
    if (!started_)
        return;
    const auto *primitive = dynamic_cast<const Primitive *>(m.impl.get());
    bool gates = primitive && !primitive->clocks().empty();
    for (Gate &g : gates_) {
        if (g.module != module)
            continue;
        gates = true;
        g.unpowered = !on;
    }
    if (gates)
        rebuild_waves();

    if (!on) {
        detach(*m.impl, 0, m.pin_count);
        for (PinWatch &w : m.watch)
            w = {};
        queue_.forget(module);
        for (Connection &c : connections_) {
            if (c.module != &m || !c.drives)
                continue;
            cancel_pending(c, ~Word(0));
            drive_connection(c, Levels::from(Level::Z), low_bits(c.count) << c.bit, now_, DelayMode::Inertial);
        }
        for (Gate &g : gates_)
            if (g.module == module)
                g.last = Level::Z;
        return;
    }
    if (gates) {
        for (Gate &g : gates_)
            if (g.module == module && !g.in_wave)
                evaluate(g);
        return;
    }
    if (m.remake) {
        std::unique_ptr<Module> fresh = m.remake();
        const std::vector<MemoryView> from = m.impl->memories(), to = fresh->memories();
        for (std::size_t i = 0; i < from.size() && i < to.size(); i++)
            if (from[i].nonvolatile && from[i].bytes.size() == to[i].bytes.size())
                std::copy(from[i].bytes.begin(), from[i].bytes.end(), to[i].bytes.begin());
        fresh->link = m.impl->link;
        m.impl = std::move(fresh);
    }
    m.impl->start();
    // Levels that are already there count as changes, but not as edges.
    for (PinWatch &w : m.watch)
        w.changed = w.any;
    m.impl->on_change();
    for (PinWatch &w : m.watch)
        w.changed = 0;
}

// Gives nets that nobody listens to the level they have now.
void Simulator::update_lazy() {
    for (const Wave &w : waves_)
        for (const Wave::Output &o : w.outputs) {
            if (!o.lazy)
                continue;
            const Time period = static_cast<Time>(w.period);
            Time phase = now_ - static_cast<Time>(std::floor(static_cast<double>(now_) / w.period) * w.period);
            Time since_rise = (phase - o.rise + period) % period, since_fall = (phase - o.fall + period) % period;
            const bool high = wave_level(w, o);
            NetGroup &g = o.connection->group->state;
            g.now = Levels::of(level(high));
            o.connection->drive.blend(g.now, o.mask); // so that the next edge counts as a change
            g.last_change = g.changed_at[0] = std::max<Time>(now_ - std::min(since_rise, since_fall), 0);
        }
}

void Simulator::input(int module, std::string_view channel, std::span<const std::uint8_t> bytes) {
    version_++; // a switch may select another memory
    if (ModuleSlot &m = modules_.at(module); m.on)
        m.impl->on_input(channel, bytes);
}

int Simulator::find_module(std::string_view ref) const {
    for (int i = 0; i < module_count(); i++)
        if (modules_[i].ref == ref)
            return i;
    return -1;
}

int Simulator::find_net(std::string_view name) const {
    for (int i = 0; i < net_count(); i++)
        if (nets_[i].name == name)
            return i;
    return -1;
}

// ---------------------------------------------------------------- Host

void Simulator::drive(Module &m, int first, int count, const Levels &l, Strength strength, Time delay,
                      DelayMode mode) {
    const PinMap *map = slot_of(m).map.data() + first;
    const Time at = delay > 0 ? now_ + delay : now_;
    for (int done = 0; done < count;) {
        PinMap p = map[done];
        if (!p.connection) {
            done++;
            continue;
        }
        Connection &c = *p.connection;
        int n = std::min(c.count - p.offset, count - done), bit = c.bit + p.offset;
        Word mask = low_bits(n) << bit;
        Levels d{l.val >> done << bit, l.settle >> done << bit, l.z >> done << bit, l.x >> done << bit};
        if (strength != Strength::Strong) {
            Word on = ~d.z;
            d.settle |= on;
            (strength == Strength::Weak ? d.z : d.x) |= on;
        }
        drive_connection(c, d, mask, at, mode);
        done += n;
    }
}

[[gnu::noinline, gnu::cold]] void Simulator::add_driver(Connection &c) {
    if (tuned_)
        hear_all(*c.group);
    c.drives = true;
    c.group->drivers.push_back(&c);
}

inline void Simulator::set_drive(Connection &c, const Levels &d, Word mask) {
    Group &g = *c.group;
    if (!c.drives) [[unlikely]]
        add_driver(c);
    c.drive.blend(d, mask);
    if (!g.dirty)
        dirty_groups_.push_back(&g);
    g.dirty |= mask;
}

// Cancels what the new change overrides. Returns the bits that still need a change.
Simulator::Word Simulator::reschedule(Connection &c, const Levels &d, Word mask, Time at, DelayMode mode) {
    // What each bit will be once everything scheduled before `at` has happened.
    Drive expected = c.drive;
    for (std::uint32_t i : c.pending) {
        Change &p = changes_[i];
        if (p.time > at || (p.time == at && mode == DelayMode::Transport))
            p.mask &= ~mask;
        expected.blend(p.drive, p.mask);
    }
    Word diff = expected.differs(d) & mask;
    if (mode == DelayMode::Inertial && diff) {
        for (std::uint32_t i : c.pending)
            changes_[i].mask &= ~diff;
        diff &= c.drive.differs(d);
    }
    return diff;
}

inline void Simulator::drive_connection(Connection &c, const Levels &d, Word mask, Time at, DelayMode mode) {
    Word diff = c.pending.empty() ? c.drive.differs(d) & mask : reschedule(c, d, mask, at, mode);
    if (!diff)
        return;
    std::uint32_t i;
    if (free_changes_.empty()) {
        i = static_cast<std::uint32_t>(changes_.size());
        changes_.emplace_back();
    } else {
        i = free_changes_.back();
        free_changes_.pop_back();
    }
    changes_[i] = {at, &c, diff, d};
    c.pending.push_back(i);
    queue_.push(at, -1, i);
}

void Simulator::schedule(Module &m, Time delay, std::uint32_t tag) {
    queue_.push(now_ + std::max<Time>(delay, 0), index_of(m), tag);
}

// A module may wait for other edges of this clock from now on.
[[gnu::cold]] void Simulator::hear_all(const Group &g) {
    bool found = false;
    for (Wave &w : waves_)
        if ((w.quiet || w.direct) &&
            std::any_of(w.edges.begin(), w.edges.end(),
                                   [&](const Wave::Edge &e) { return e.connection->group == &g; })) {
            for (Wave::Edge &e : w.edges)
                e.quiet = false;
            w.quiet = w.direct = false;
            w.listen = found = true;
        }
    if (found)
        queue_waves();
}

void Simulator::attach(Module &m, int first, int count) {
    ModuleSlot &s = slot_of(m);
    for (int p = first; p < first + count; p++) {
        s.watch[p >> 6].attached |= Word(1) << (p & 63);
        Connection *c = s.map[p].connection;
        if (!c)
            continue;
        if (quiet_)
            hear_all(*c->group);
        if (c->listens)
            continue;
        c->listens = true;
        Group &g = *c->group;
        g.listeners.push_back({&s.watch[c->pin >> 6], &s, low_bits(c->count) << c->bit, c->bit, c->pin & 63});
        if (g.lazy) { // its clock edges are needed from now on
            update_lazy();
            for (Wave &w : waves_)
                arrange_wave(w);
            queue_waves();
        }
    }
}

void Simulator::detach(Module &m, int first, int count) {
    ModuleSlot &s = slot_of(m);
    bool clocks = false;
    for (int p = first; p < first + count; p++) {
        s.watch[p >> 6].attached &= ~(Word(1) << (p & 63));
        Connection *c = s.map[p].connection;
        if (!c || !c->listens)
            continue;
        c->listens = false;
        std::erase_if(c->group->listeners, [&](const Listener &l) {
            return l.watch == &s.watch[c->pin >> 6] && l.mask == low_bits(c->count) << c->bit;
        });
        clocks |= std::any_of(waves_.begin(), waves_.end(), [&](const Wave &w) {
            return std::any_of(w.outputs.begin(), w.outputs.end(),
                               [&](const Wave::Output &o) { return o.connection->group == c->group; });
        });
    }
    if (clocks) {
        update_lazy();
        for (Wave &w : waves_)
            arrange_wave(w);
        queue_waves();
    }
}

void Simulator::warn(Module &m, const char *code, const char *message, Time measured, Time required) {
    ModuleSlot &s = slot_of(m);
    for (ModuleWarning &w : s.warnings)
        if (w.code == code) {
            w.w.count++;
            if (w.w.measured - w.w.required > measured - required) {
                w.w.measured = measured;
                w.w.required = required;
            }
            return;
        }
    s.warnings.push_back({code, {s.ref, code, message, now_, measured, required, 1}});
}

void Simulator::emit(Module &m, std::string_view channel, std::span<const std::uint8_t> bytes) {
    if (on_emit)
        on_emit(index_of(m), channel, bytes);
}

std::pair<Level, Strength> Simulator::pin_drive(int module, int pin) const {
    const PinMap p = modules_[module].map[pin];
    if (!p.connection || !p.connection->drives)
        return {Level::Z, Strength::Strong};
    const Drive &d = p.connection->drive;
    const int bit = p.connection->bit + p.offset;
    const bool settle = d.settle >> bit & 1, z = d.z >> bit & 1, x = d.x >> bit & 1;
    if (settle && (z || x))
        return {level(d.val >> bit & 1), z ? Strength::Weak : Strength::Supply};
    return {d.at(bit), Strength::Strong};
}

Level Simulator::others(Module &m, int pin, Strength &strength) {
    strength = Strength::Weak;
    ModuleSlot &s = slot_of(m);
    const PinMap p = s.map[pin];
    if (!p.connection)
        return Level::Z;
    const Group &g = *p.connection->group;
    const int bit = p.connection->bit + p.offset;
    if (s.rivals.size() <= static_cast<std::size_t>(pin))
        s.rivals.resize(static_cast<std::size_t>(s.pin_count));
    auto &rivals = s.rivals[static_cast<std::size_t>(pin)];
    if (rivals.seen != g.drivers.size()) { // drivers only come
        rivals.seen = g.drivers.size();
        rivals.list.clear();
        for (const Connection *c : g.drivers)
            if (bit >= c->bit && bit < c->bit + c->count && c->module != &s)
                rivals.list.push_back(c);
    }
    bool high[3] = {}, low[3] = {}, x = false, settle = false; // supply, strong, weak
    for (const Connection *c : rivals.list) {
        if (c->drive.z >> bit & 1 && !(c->drive.settle >> bit & 1))
            continue; // not driving
        const Levels &l = c->drive;
        const bool st = l.settle >> bit & 1;
        const int k = st && (l.z >> bit & 1) ? 2 : st && (l.x >> bit & 1) ? 0 : 1;
        if (k == 1 && l.x >> bit & 1)
            x = true;
        else
            (l.val >> bit & 1 ? high : low)[k] = true;
        settle |= k == 1 && st;
    }
    for (int k = 0; k < 3; k++) {
        if (!(high[k] || low[k] || (k == 1 && x)))
            continue;
        strength = k == 0 ? Strength::Supply : k == 1 ? Strength::Strong : Strength::Weak;
        if ((k == 1 && x) || (high[k] && low[k]))
            return Level::X;
        return k == 1 && settle ? settling(high[k]) : level(high[k]);
    }
    return Level::Z;
}

double Simulator::net_voltage(int i) const {
    if (solver_)
        return solver_->voltage(i, net_level(i));
    const Level l = net_level(i);
    return is_high(l) ? 5 : is_low(l) ? 0 : std::nan("");
}

double Simulator::voltage(Module &m, int pin) {
    const int net = slot_of(m).nets[pin];
    return net < 0 ? std::nan("") : net_voltage(net);
}

bool Simulator::is_analog(Module &m, int pin) {
    const int net = slot_of(m).nets[pin];
    return net >= 0 && nets_[net].solved;
}

void Simulator::watch_voltage(Module &m, int pin, bool on) {
    if (const int net = slot_of(m).nets[pin]; net >= 0 && solver_)
        solver_->watch_voltage(m, net, on);
}

StoredByte Simulator::stored_byte(Module &m, int first, bool writing) {
    const std::vector<int> &nets = slot_of(m).nets;
    ModuleSlot *memory = nullptr;
    auto candidate = [&](ModuleSlot *s, int bit, int pin) { // each data pin must find the same chip, pins in order
        const bool fits = s->data.size() == 8 && s->data[bit] == pin && (!memory || memory == s);
        memory = s;
        return fits;
    };
    for (int i = 0; i < 8; i++) {
        const int net = nets.at(first + i);
        if (net < 0)
            return {};
        const Group &g = groups_[nets_[net].group];
        const int bit = nets_[net].bit;
        if (g.solver)
            return {};
        int found = 0;
        if (writing) {
            for (const Connection &c : connections_) {
                if (c.group != &g || bit < c.bit || bit >= c.bit + c.count || c.module->data.empty())
                    continue;
                // A memory waits for changes of its address only while it is selected.
                const int a = c.module->address[0];
                if (!(c.module->watch[a >> 6].any >> (a & 63) & 1))
                    continue;
                if (found++ || !candidate(c.module, i, c.pin + bit - c.bit))
                    return {};
            }
        } else {
            for (const Connection *c : g.drivers)
                if (!(c->drive.z >> bit & 1) && (found++ || !candidate(c->module, i, c->pin + bit - c->bit)))
                    return {};
        }
        if (!found)
            return {};
    }
    std::size_t at = 0;
    for (std::size_t i = 0; i < memory->address.size(); i++) {
        const int net = memory->nets[memory->address[i]];
        const Level l = net < 0 ? Level::X : net_level(net);
        if (!is_valid(l))
            return {};
        at |= std::size_t(l == Level::High) << i;
    }
    // A chip that keeps its contents without power answers with its state while it stores.
    const std::vector<MemoryView> views = memory->impl->memories();
    if (views.size() != 1 || views[0].nonvolatile || views[0].bytes.size() != std::size_t(1) << memory->address.size())
        return {};
    return {&views[0].bytes[at], &version_};
}

std::vector<Warning> Simulator::warnings() const {
    std::vector<Warning> out;
    for (const ModuleSlot &m : modules_)
        for (const ModuleWarning &w : m.warnings)
            out.push_back(w.w);
    for (const Net &n : nets_) {
        Time open = n.conflict_since >= 0 ? now_ - n.conflict_since : 0;
        bool fighting = open >= kConflictReport;
        if (n.conflicts || fighting)
            out.push_back({n.name, "bus-conflict", "two outputs drive this net to opposite levels",
                           n.conflicts ? n.conflict_first : n.conflict_since, std::max(n.conflict_worst, open), 0,
                           n.conflicts + fighting});
    }
    return out;
}

// ---------------------------------------------------------------- engine

void Simulator::track_conflicts(Group &g, Word fighting) {
    for (Word m = fighting ^ g.conflict; m; m &= m - 1) {
        int bit = std::countr_zero(m);
        Net &n = nets_[g.nets[bit]];
        if (fighting >> bit & 1) {
            n.conflict_since = now_;
            continue;
        }
        Time length = now_ - n.conflict_since;
        if (length >= kConflictReport) {
            if (n.conflicts++ == 0)
                n.conflict_first = n.conflict_since;
            n.conflict_worst = std::max(n.conflict_worst, length);
        }
        n.conflict_since = -1;
    }
    g.conflict = fighting;
}

// Bits with several active drivers, or with drivers that are not of normal strength.
Levels Simulator::resolve_shared(Group &g, Word &conflict) const {
    struct {
        Word high = 0, low = 0, x = 0, settle = 0;
    } t[3]; // supply, strong, weak
    for (const Connection *c : g.drivers) {
        const Levels &l = c->drive;
        const Word weak = l.z & l.settle, supply = l.x & l.settle, strong = ~(l.z | supply);
        t[0].high |= supply & l.val;
        t[0].low |= supply & ~l.val;
        t[1].high |= strong & l.val & ~l.x;
        t[1].low |= strong & ~l.val;
        t[1].x |= strong & l.x;
        t[1].settle |= strong & l.settle;
        t[2].high |= weak & l.val;
        t[2].low |= weak & ~l.val;
    }
    Levels r;
    Word open = ~Word(0);
    for (int k = 0; k < 3; k++) {
        Word fight = t[k].high & t[k].low, here = open & (t[k].high | t[k].low | t[k].x);
        if (k < 2)
            conflict |= here & fight & ~t[k].x;
        r.x |= here & (t[k].x | fight);
        r.val |= here & (t[k].high | t[k].x);
        r.settle |= here & t[k].settle & ~t[k].x & ~fight;
        open &= ~here;
    }
    r.z = open;
    r.val |= open;
    return r;
}

// Kept apart, so that it does not slow the digital nets down.
[[gnu::noinline, gnu::cold]] void Simulator::resolve_solved(Group &g) {
    solver_->drivers_changed(g.nets[0]);
    if (g.solver->drives && g.solver->drive.differs(g.state.now) & 1)
        publish(g, g.solver->drive, 1);
}

[[gnu::noinline, gnu::cold]] void Simulator::switch_supplies() {
    while (!power_requests_.empty())
        for (const auto &[module, on] : std::exchange(power_requests_, {}))
            set_power(module, on);
}

inline void Simulator::resolve(Group &g) {
    const Word dirty = g.dirty;
    g.dirty = 0;
    if (g.solver) [[unlikely]]
        return resolve_solved(g);

    // Undriven bits have val and z set, so this combines bits that have at most one driver.
    Drive r = g.drivers[0]->drive;
    Word shared = r.settle & (r.z | r.x);
    if (g.drivers.size() > 1) {
        Word driven = ~r.z;
        for (std::size_t i = 1; i < g.drivers.size(); i++) {
            const Levels &l = g.drivers[i]->drive;
            shared |= (driven & ~l.z) | (l.settle & (l.z | l.x));
            driven |= ~l.z;
            r.val &= l.val;
            r.z &= l.z;
            r.settle |= l.settle;
            r.x |= l.x;
        }
    }
    Word conflict = g.conflict & ~dirty;
    if (shared) {
        if (shared & dirty) {
            Word all = 0;
            static_cast<Levels &>(r) = resolve_shared(g, all);
            conflict |= all & dirty;
        }
        r.blend(g.state.now, ~dirty); // a supply on a spare bit does not concern the others
    }
    if (conflict != g.conflict)
        track_conflicts(g, conflict);

    const Word changed = r.differs(g.state.now) & dirty;
    if (!changed)
        return;
    publish(g, r, changed);
}

inline void Simulator::take_pending(Connection &c, std::uint32_t change) {
    if (c.pending.size() == 1)
        c.pending.clear();
    else
        c.pending.erase(std::find(c.pending.begin(), c.pending.end(), change));
}

inline void Simulator::evaluate_dirty() {
    if (dirty_gates_.empty())
        return;
    for (int i : dirty_gates_) {
        gates_[i].dirty = false;
        evaluate(gates_[i]);
    }
    dirty_gates_.clear();
}

inline void Simulator::call_changed() {
    if (dirty_modules_.empty())
        return;
    for (ModuleSlot *m : dirty_modules_) {
        m->impl->on_change();
        m->dirty = false;
        for (PinWatch &w : m->watch)
            w.changed = 0;
    }
    dirty_modules_.clear();
}

// Applies everything due at now_, then lets the affected modules react, once each.
void Simulator::settle() {
    if (quiet_)
        apply_quiet_edges();
    while (queue_.next() == now_) {
        Event e = queue_.pop();
        events_++;
        if (e.module >= 0) {
            due_.push_back(e);
            continue;
        }
        const Change &p = changes_[e.data];
        Connection &c = *p.connection;
        take_pending(c, e.data);
        if (p.mask)
            set_drive(c, p.drive, p.mask);
        free_changes_.push_back(e.data);
    }
    if (wave_time() == now_)
        run_waves();
    for (Group *g : dirty_groups_)
        resolve(*g);
    dirty_groups_.clear();

    evaluate_dirty();
    if (!due_.empty()) {
        for (const Event &e : due_)
            modules_[e.module].impl->on_event(e.data);
        due_.clear();
    }
    call_changed();
}

// Most of the time a single thing happens at an instant: an edge of the only clock, or one output of one chip
// that changes. As long as that is so, this does them one after the other, each as settle() would, without
// looking at the rest of the circuit.
void Simulator::run_short(Time end) {
    for (;;) {
        const Time clock = wave_time(), event = queue_.next();
        if (clock < event) {
            if (clock > end)
                return;
            if (const std::size_t n = wave_queue_.size(); n > 1) { // another clock at the same instant
                const Time other = n > 2 ? std::min(wave_queue_[1].first, wave_queue_[2].first) : wave_queue_[1].first;
                if (other == clock)
                    return;
            }
            Wave &w = waves_[wave_queue_.front().second];
            if (!w.direct)
                return;
            now_ = clock;
            if (quiet_)
                apply_quiet_edges();
            clock_edge(w);
        } else {
            if (event == clock || event > end || event == now_ || !queue_.alone())
                return;
            now_ = event;
            if (quiet_)
                apply_quiet_edges();
            const Event e = queue_.pop();
            events_++;
            if (e.module >= 0) {
                modules_[e.module].impl->on_event(e.data);
            } else {
                const Change &p = changes_[e.data];
                Connection &c = *p.connection;
                take_pending(c, e.data);
                free_changes_.push_back(e.data);
                if (!p.mask)
                    continue;
                if (!c.drives) [[unlikely]]
                    add_driver(c);
                c.drive.blend(p.drive, p.mask);
                c.group->dirty = p.mask;
                resolve(*c.group);
                evaluate_dirty();
                call_changed();
            }
        }
        if (stop_ || interrupted_.load(std::memory_order_relaxed) || !power_requests_.empty())
            return;
    }
}

// The next edge of a clock that nothing but modules listens to.
inline void Simulator::clock_edge(Wave &w) {
    const Wave::Edge &e = w.edges[w.next];
    Group &g = *e.connection->group;
    const bool high = e.high, changes = (g.state.now.val & 1) != high || g.state.now.invalid() & 1;
    e.connection->drive.blend({high ? e.mask : 0, 0, 0, 0}, e.mask);
    g.state.now = e.connection->drive;
    events_++;
    w.step();
    if (wave_queue_.size() == 1) {
        wave_queue_.front().first = wake_time(w);
    } else { // the next edge of the clocks
        std::pop_heap(wave_queue_.begin(), wave_queue_.end(), std::greater<>());
        wave_queue_.back().first = wake_time(w);
        std::push_heap(wave_queue_.begin(), wave_queue_.end(), std::greater<>());
    }
    if (!changes)
        return;
    g.state.last_change = g.state.changed_at[0] = now_;
    if (g.listeners.size() == 1) { // the usual case: a CPU and its clock
        const Listener l = g.listeners[0];
        const PinWatch &p = *l.watch;
        if (const Word hit = (p.any | (high ? p.rise : p.fall)) & Word(1) << l.left) {
            l.watch->changed = hit;
            l.module->impl->on_change();
            l.watch->changed = 0;
        }
        return;
    }
    for (const Listener &l : g.listeners) {
        PinWatch &p = *l.watch;
        const Word hit = (p.any | (high ? p.rise : p.fall)) & Word(1) << l.left;
        if (!hit)
            continue;
        p.changed |= hit;
        if (!l.module->dirty) {
            l.module->dirty = true;
            dirty_modules_.push_back(l.module);
        }
    }
    call_changed();
}

void Simulator::run_until(Time end) {
    stop_ = false;
    int deltas = 0;
    while (!stop_ && !interrupted_.load(std::memory_order_relaxed)) {
        const Time before = now_;
        run_short(end);
        if (now_ != before)
            deltas = 0;
        if (!power_requests_.empty()) [[unlikely]]
            switch_supplies();
        if (stop_ || interrupted_.load(std::memory_order_relaxed))
            continue;
        Time t = std::min(queue_.next(), wave_time());
        if (t > end || t == kNever)
            break;
        deltas = t == now_ ? deltas + 1 : 0;
        if (deltas > kMaxDeltas)
            throw std::runtime_error("circuit oscillates without any delay at " + std::to_string(t) + " ps");
        now_ = t;
        settle();
        if (!power_requests_.empty()) [[unlikely]]
            switch_supplies();
    }
    if (!stop_ && !interrupted_ && now_ < end)
        now_ = end;
    if (quiet_)
        apply_quiet_edges();
    update_lazy();
}

} // namespace theseus
