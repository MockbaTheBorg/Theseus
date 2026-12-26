// SPDX-License-Identifier: AGPL-3.0-or-later
#include "analog_engine.h"

#include <algorithm>
#include <map>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace theseus {

using namespace analog;

namespace {

constexpr std::uint32_t kCheckTag = 0xffffffff;
constexpr Time kCheckEvery = 2 * kMs;

// Provisional terminals keep the number of a supply net below -1.
int rail_code(int rail) { return -2 - rail; }

struct Groups { // sets that are joined step by step
    std::vector<int> parent;
    explicit Groups(int n) : parent(static_cast<std::size_t>(n)) { std::iota(parent.begin(), parent.end(), 0); }
    int find(int i) {
        while (parent[i] != i)
            i = parent[i] = parent[parent[i]];
        return i;
    }
    void join(int a, int b) { parent[find(a)] = find(b); }
};

} // namespace

// ---------------------------------------------------------------- building

void AnalogEngine::add_net(int net) {
    if (nodes_.try_emplace(net, node_count_).second) {
        node_count_++;
        analog_of_[net] = net;
        pins_.push_back(net);
        sim_.set_solved(net);
    }
}

Terminal AnalogEngine::terminal(int net) {
    if (const int rail = supplies_.find_rail(net); rail >= 0)
        return {rail_code(rail), &kZero};
    const auto n = nodes_.find(net);
    if (n == nodes_.end())
        throw std::runtime_error("net '" + sim_.net_name(net) + "' is not analog");
    return {n->second, &kZero};
}

Terminal AnalogEngine::internal_node() { return {node_count_++, &kZero}; }

int AnalogEngine::add_input(int module, int net, const LogicFamily &f, const PinSupply &s, bool fine) {
    auto same = [](const Terminal &a, const Terminal &b) { return a.node == b.node && a.offset == b.offset; };
    std::vector<int> &list = inputs_of_[net];
    for (int i : list) {
        Watch &w = watches_[i];
        if (!fine || (w.family.threshold == f.threshold && w.family.threshold_of_supply == f.threshold_of_supply && w.family.hysteresis_of_supply == f.hysteresis_of_supply &&
                      same(w.supply.low, s.low) && same(w.supply.high, s.high))) {
            return pins_[w.pin];
        }
    }
    Watch w{Watch::Input, std::make_unique<Detector>(), -1, net, module, f, s};
    w.detector->volts = f.threshold;
    w.detector->fraction = f.threshold_of_supply;
    w.detector->hysteresis = f.hysteresis;
    w.detector->wide = f.hysteresis_of_supply;
    w.detector->fine = fine;
    w.detector->a = terminal(net);
    w.detector->low = s.low;
    w.detector->high = s.high;
    int seen = net;
    if (!list.empty()) { // a net of its own for every kind of input
        seen = sim_.add_net(sim_.net_name(net) + " (" + std::to_string(list.size() + 1) + ")");
        sim_.set_solved(seen);
        analog_of_[seen] = net;
        pins_.push_back(seen);
    }
    w.pin = static_cast<int>(std::find(pins_.begin(), pins_.end(), seen) - pins_.begin());
    list.push_back(static_cast<int>(watches_.size()));
    watches_.push_back(std::move(w));
    return seen;
}

void AnalogEngine::add_output(int module, int pin, int net, const LogicFamily &f, const PinSupply &s,
                              const std::string &type) {
    auto d = std::make_unique<Driver>(terminal(net), s.low, s.high);
    d->low_volts = f.low_volts;
    d->low_ohms = f.low_ohms;
    d->high_drop = f.high_drop;
    d->high_ohms = type == "open_collector" ? 1e12 : f.high_ohms;
    d->max_low = f.max_low;
    d->max_high = f.max_high;
    d->supply_exponent = f.supply_exponent;
    d->stands = f.stands;
    outputs_.push_back({module, pin, net, &add(module, std::move(d))});
    outputs_.back().silent = type == "out";
}

void AnalogEngine::add_compare(int out_net, const Detector &d) {
    Watch w{Watch::Compare, std::make_unique<Detector>(d), static_cast<int>(pins_.size()), -1, -1, {}, {}};
    pins_.push_back(out_net);
    watches_.push_back(std::move(w));
}

void AnalogEngine::add_control(int net, const Device &d, Contact &c) {
    controls_.push_back({static_cast<int>(pins_.size()), &d, &c});
    pins_.push_back(net);
}

void AnalogEngine::add_chip(int module, const PinSupply &s, double min, double max, double amperes) {
    Watch w{Watch::Power, std::make_unique<Detector>(), -1, -1, module, {}, s};
    w.detector->a = s.high;
    w.detector->low = w.detector->high = s.low;
    w.detector->volts = min * 0.8;
    w.detector->hysteresis = min * 0.02;
    w.detector->fine = false;
    w.min_volts = min;
    w.max_volts = max;
    watches_.push_back(std::move(w));
    if (amperes > 0)
        add(module, std::make_unique<Resistor>(s.high, s.low, (min + max) / 2 / amperes));
}

void AnalogEngine::patch(Terminal &t, const std::vector<int> &reference) {
    if (t.node >= -1)
        return;
    const int rail = -2 - t.node;
    t = {reference[rail], &rail_volts_[rail]};
}

int AnalogEngine::finish() {
    for (Owned &o : devices_)
        if (const int n = o.device->internal_nodes()) {
            o.device->set_internal(node_count_);
            node_count_ += n;
        }

    // Supplies whose voltages are known from each other share an island; its potential is known only
    // if nothing conducts between it and another one. See Terminal.
    const std::size_t rails = supplies_.nets().size();
    rail_volts_.assign(rails, 0);
    const auto now = supplies_.solve(false); // chips ask for their supply before start() of this module
    for (std::size_t i = 0; i < rail_volts_.size(); i++)
        rail_volts_[i] = now[i].volts;
    const auto potentials = supplies_.solve(true);
    Groups conduct(node_count_ + static_cast<int>(rails));
    auto element = [&](const Terminal &t) {
        return t.node >= 0 ? t.node : t.node == -1 ? -1 : node_count_ + potentials[-2 - t.node].island;
    };
    for (Owned &o : devices_)
        for (const auto &path : o.device->paths()) {
            int first = -1;
            for (const Terminal *t : path)
                if (const int e = element(*t); e >= 0) {
                    if (first >= 0)
                        conduct.join(e, first);
                    first = e;
                }
        }
    std::vector<int> reference(rails, -1);
    std::unordered_map<int, int> first_of; // conducting group to the supply island that counts as 0 V
    std::unordered_map<int, int> node_of;  // other supply islands to their nodes
    auto claim = [&](std::size_t r) {
        const int island = potentials[r].island;
        first_of.try_emplace(conduct.find(node_count_ + island), island);
    };
    for (int g : supplies_.grounds())
        claim(static_cast<std::size_t>(g));
    for (std::size_t r = 0; r < rails; r++)
        claim(r);
    int extra = node_count_;
    for (std::size_t r = 0; r < rails; r++) {
        const int island = potentials[r].island;
        if (first_of.at(conduct.find(node_count_ + island)) == island)
            continue;
        if (node_of.try_emplace(island, extra).second)
            extra++;
        reference[r] = node_of.at(island);
    }
    node_count_ = extra;

    for (Owned &o : devices_)
        for (Terminal *t : o.device->terminals())
            patch(*t, reference);
    for (Watch &w : watches_)
        for (Terminal *t : {&w.detector->a, &w.detector->low, &w.detector->high, &w.supply.low, &w.supply.high})
            patch(*t, reference);

    // What has to be solved together.
    Groups together(node_count_);
    auto unite = [&](const std::vector<Terminal *> &list) {
        int first = -1;
        for (const Terminal *t : list)
            if (t->node >= 0) {
                if (first >= 0)
                    together.join(t->node, first);
                first = t->node;
            }
        return first;
    };
    for (Owned &o : devices_)
        unite(o.device->terminals());
    for (Watch &w : watches_)
        unite({&w.detector->a, &w.detector->low, &w.detector->high});
    std::unordered_map<int, int> cell_of;
    std::vector<int> local(static_cast<std::size_t>(node_count_));
    for (int n = 0; n < node_count_; n++) {
        const auto [c, fresh] = cell_of.try_emplace(together.find(n), static_cast<int>(cells_.size()));
        if (fresh)
            cells_.push_back(std::make_unique<Cell>());
        local[n] = cells_[c->second]->island.nodes++;
    }
    if (cells_.size() >= 1u << kCellBits)
        throw std::runtime_error("too many separate analog circuits");
    auto settle_in = [&](const std::vector<Terminal *> &list) { // gives them their final numbers
        int cell = -1;
        for (Terminal *t : list)
            if (t->node >= 0) {
                cell = cell_of.at(together.find(t->node));
                t->node = local[t->node];
            }
        return cell;
    };
    for (auto &[net, node] : nodes_)
        places_[net] = {cell_of.at(together.find(node)), {local[node], &kZero}};
    for (std::size_t i = 0; i < devices_.size(); i++) {
        Owned &o = devices_[i];
        o.cell = settle_in(o.device->terminals());
        if (o.cell < 0) { // between supplies only: an island without unknown nodes
            o.cell = static_cast<int>(cells_.size());
            cells_.push_back(std::make_unique<Cell>());
        }
        cells_[o.cell]->devices.push_back(static_cast<int>(i));
        cells_[o.cell]->island.devices.push_back(o.device.get());
    }
    for (std::size_t i = 0; i < watches_.size(); i++) {
        Watch &w = watches_[i];
        // The supplies of digital inputs are known voltages or belong to the same island.
        w.supply = {w.detector->low, w.detector->high};
        w.cell = settle_in({&w.detector->a, &w.detector->low, &w.detector->high});
        w.supply = w.kind == Watch::Power ? PinSupply{w.detector->low, w.detector->a}
                                          : PinSupply{w.detector->low, w.detector->high};
        w.detector->tag = static_cast<int>(i);
        if (w.cell < 0) {
            w.cell = static_cast<int>(cells_.size());
            cells_.push_back(std::make_unique<Cell>());
        }
        cells_[w.cell]->watches.push_back(static_cast<int>(i));
        cells_[w.cell]->island.detectors.push_back(w.detector.get());
    }
    for (std::size_t i = 0; i < outputs_.size(); i++) {
        Output &o = outputs_[i];
        o.cell = places_.at(o.net).cell;
        cells_[o.cell]->outputs.push_back(static_cast<int>(i));
    }
    for (Control &c : controls_)
        for (const Owned &o : devices_)
            if (o.device.get() == c.device)
                c.cell = o.cell;
    for (auto &c : cells_) {
        // Without amplifying parts, the tiny capacitances inside of diodes change nothing that could be
        // seen, and without them there is no need for steps. Bipolar transistors that switch among resistors
        // and diodes, with no capacitor or coil to time them, are the same at the speed of the logic around them.
        const bool simple = std::all_of(c->island.devices.begin(), c->island.devices.end(), [](const Device *d) {
            return d->is_simple() || d->is_switch();
        });
        if (simple)
            for (Device *d : c->island.devices)
                d->forget_parasitics();
        c->island.prepare();
    }
    return static_cast<int>(pins_.size());
}

// ---------------------------------------------------------------- analyses

bool AnalogEngine::rest() {
    if (!started_)
        throw std::logic_error("rest() before start()");
    bool good = true;
    for (auto &c : cells_)
        if (c->island.nodes > 0)
            good &= c->island.rest();
    return good;
}

Device *AnalogEngine::source(int module, int net) {
    const auto place = places_.find(net);
    for (Owned &o : devices_)
        if (o.module == module && !std::isnan(o.device->held())) {
            if (net < 0)
                return o.device.get();
            const Terminal *plus = o.device->terminals()[0];
            if (place != places_.end() && o.cell == place->second.cell && plus->node == place->second.terminal.node)
                return o.device.get();
        }
    return nullptr;
}

int AnalogEngine::source_net(const Device &source) const {
    for (const Owned &o : devices_)
        if (o.device.get() == &source) {
            const Terminal *plus = o.device->terminals()[0];
            for (const auto &[net, p] : places_)
                if (p.cell == o.cell && p.terminal.node == plus->node && plus->node >= 0)
                    return net;
        }
    return -1;
}

double AnalogEngine::rest_volts(int net) const {
    if (const int rail = supplies_.find_rail(net); rail >= 0)
        return rail_volts_.empty() ? 0 : rail_volts_[rail];
    const auto a = analog_of_.find(net);
    if (a == analog_of_.end())
        return std::nan("");
    const Place &p = places_.at(a->second);
    return p.cell < 0 ? *p.terminal.offset : cells_[p.cell]->island.v(p.terminal);
}

std::vector<std::vector<std::complex<double>>> AnalogEngine::response(Device &source, const std::vector<int> &nets,
                                                                      const std::vector<double> &hertz) {
    int cell = -1;
    for (const Owned &o : devices_)
        if (o.device.get() == &source)
            cell = o.cell;
    if (cell < 0)
        throw std::logic_error("response() of a device that is not here");
    analog::Island &island = cells_[cell]->island;
    island.linearize(source);
    std::vector<int> nodes; // of the island, or -1: the net does not move
    for (int net : nets) {
        const auto a = analog_of_.find(net);
        if (a == analog_of_.end() && supplies_.find_rail(net) < 0)
            throw std::runtime_error("net '" + sim_.net_name(net) + "' is not analog");
        const Place *p = a == analog_of_.end() ? nullptr : &places_.at(a->second);
        nodes.push_back(p && p->cell == cell ? p->terminal.node : -1);
    }
    std::vector<std::vector<std::complex<double>>> all;
    for (double f : hertz) {
        const std::vector<std::complex<double>> x = island.respond(f);
        auto &row = all.emplace_back();
        for (int n : nodes)
            row.push_back(n < 0 ? 0.0 : x[n]);
    }
    return all;
}

AnalogEngine::Draw AnalogEngine::draw(int module) {
    std::map<std::pair<int, int>, int> net_at; // (cell, node) to net
    for (const auto &[net, p] : places_)
        net_at[{p.cell, p.terminal.node}] = net;
    Draw d;
    for (Owned &o : devices_) {
        if (o.module != module || o.cell < 0)
            continue;
        analog::Island &island = cells_[o.cell]->island;
        for (const auto &[t, amperes] : island.currents(*o.device)) {
            d.watts += island.v(*t) * amperes;
            if (t->node >= 0)
                if (const auto n = net_at.find({o.cell, t->node}); n != net_at.end())
                    d.amperes[n->second] += amperes;
        }
    }
    return d;
}

// ---------------------------------------------------------------- running

void AnalogEngine::start() {
    started_ = true;
    const auto now = supplies_.solve(false);
    for (std::size_t i = 0; i < rail_volts_.size(); i++)
        rail_volts_[i] = now[i].volts;
    for (const Control &c : controls_)
        sensitive(c.pin);
    for (Watch &w : watches_)
        if (w.pin >= 0)
            publish(w);
    for (auto &c : cells_) {
        settle(*c);
        plan(*c);
    }
    if (!cells_.empty())
        schedule(kCheckEvery, kCheckTag);
}

void AnalogEngine::publish(Watch &w) {
    if (w.kind == Watch::Power) {
        sim_.request_power(w.module, w.detector->state);
        return;
    }
    Level l = level(w.detector->state);
    if (w.kind == Watch::Input)
        for (int i : cells_[w.cell]->outputs)
            if (outputs_[i].net == w.net && outputs_[i].unknown)
                l = Level::X;
    drive(w.pin, l, 0);
}

void AnalogEngine::apply_crossings(Cell &c) {
    for (Detector *d : c.island.crossed) {
        d->state = !d->state;
        publish(watches_[d->tag]);
    }
    c.island.crossed.clear();
}

void AnalogEngine::commit(Cell &c) {
    c.island.commit();
    c.island.set_time(seconds(c.to));
    c.from = c.to;
    c.planned = false;
    apply_crossings(c);
    collect(c);
    tell(c);
    if (c.island.at_corner()) {
        c.island.restart();
        apply_crossings(c);
        tell(c);
    }
}

void AnalogEngine::collect(Cell &c) {
    for (int i : c.devices)
        if (Device &d = *devices_[i].device; d.trouble) {
            if (devices_[i].module >= 0)
                sim_.warn(sim_.module(devices_[i].module), d.trouble, d.trouble_text, 0, 0);
            d.trouble = nullptr;
        }
    if (c.island.failures != c.failures) {
        c.failures = c.island.failures;
        sim_.warn(*this, "no-solution", "the analog solver found no exact solution; results may be wrong", 0, 0);
    }
}

void AnalogEngine::advance(Cell &c) {
    const Time t = now();
    if (c.planned) {
        if (c.to > t) {
            if (c.from < t)
                c.island.step_exactly(seconds(t - c.from));
            c.to = t;
        }
        c.planned = false;
        c.generation = (c.generation + 1) % kGenerations;
        if (c.from < t)
            commit(c);
    } else if (c.from < t) {
        tell(c); // the last moment before a jump
        c.island.pass(seconds(t));
        c.from = c.to = t;
        collect(c);
    }
}

void AnalogEngine::settle(Cell &c) {
    c.from = c.to = now();
    c.island.set_time(seconds(now()));
    c.island.restart();
    apply_crossings(c);
    tell(c);
}

void AnalogEngine::plan(Cell &c) {
    if (c.island.is_static())
        return;
    const double h = c.island.step(1);
    const Time length = std::max<Time>(1, std::llround(h * 1e12));
    c.from = now();
    c.to = c.from + length;
    c.planned = true;
    c.generation = (c.generation + 1) % kGenerations;
    std::uint32_t index = 0;
    while (cells_[index].get() != &c)
        index++;
    schedule(length, c.generation << kCellBits | index);
}

void AnalogEngine::queue(int cell) {
    Cell &c = *cells_[cell];
    if (!std::exchange(c.queued, true))
        schedule(0, kGenerations << kCellBits | static_cast<std::uint32_t>(cell));
}

void AnalogEngine::on_event(std::uint32_t tag) {
    if (tag == kCheckTag) {
        check_levels();
        for (auto &c : cells_) // circuits at rest take no steps in which they could report trouble
            if (c->island.is_static())
                advance(*c);
        schedule(kCheckEvery, kCheckTag);
        return;
    }
    Cell &c = *cells_[tag & ((1u << kCellBits) - 1)];
    const std::uint32_t generation = tag >> kCellBits;
    if (generation == kGenerations) { // the digital side has changed something
        c.queued = false;
        advance(c);
        read_outputs(c);
        settle(c);
        plan(c);
    } else if (c.planned && generation == c.generation) {
        commit(c);
        plan(c);
    }
}

void AnalogEngine::drivers_changed(int net) {
    if (!started_)
        return;
    const int real = analog_of_.at(net);
    const Place &p = places_.at(real);
    for (int i : cells_[p.cell]->outputs) {
        const Output &o = outputs_[i];
        if (o.net != real)
            continue;
        if (state(o) != o.driver->state) {
            queue(p.cell);
            return;
        }
    }
}

Driver::State AnalogEngine::state(const Output &o) const {
    const auto [l, strength] = sim_.pin_drive(o.module, o.pin);
    const bool weak = strength == Strength::Weak;
    if (l == Level::X || (l == Level::Z && o.silent))
        return Driver::Between;
    return l == Level::Z  ? Driver::Off
           : is_high(l) ? (weak ? Driver::WeakHigh : Driver::High)
                        : (weak ? Driver::WeakLow : Driver::Low);
}

void AnalogEngine::read_outputs(Cell &c) {
    for (int i : c.outputs) {
        Output &o = outputs_[i];
        const Level l = sim_.pin_drive(o.module, o.pin).first;
        o.silent &= l == Level::Z;
        o.driver->state = state(o);
        if (std::exchange(o.unknown, l == Level::X) != o.unknown)
            for (int w : inputs_of_[o.net])
                publish(watches_[w]);
    }
    for (const Control &k : controls_)
        if (k.cell >= 0 && cells_[k.cell].get() == &c)
            k.contact->closed = is_high(in(k.pin));
}

void AnalogEngine::on_change() {
    for (const Control &c : controls_)
        if (changed(c.pin))
            queue(c.cell);
}

void AnalogEngine::change(int module, const std::function<void()> &action) {
    std::vector<Cell *> mine;
    for (const Owned &o : devices_)
        if (o.module == module)
            if (Cell *c = cells_[o.cell].get(); std::find(mine.begin(), mine.end(), c) == mine.end())
                mine.push_back(c);
    for (Cell *c : mine)
        advance(*c);
    action();
    for (Cell *c : mine) {
        settle(*c);
        plan(*c);
    }
}

void AnalogEngine::account(int module) {
    for (const Owned &o : devices_)
        if (Cell &c = *cells_[o.cell]; o.module == module && !c.planned && c.from < now())
            advance(c);
}

void AnalogEngine::supplies_changed() {
    if (!started_)
        return;
    for (auto &c : cells_)
        advance(*c);
    const auto now = supplies_.solve(false);
    for (std::size_t i = 0; i < rail_volts_.size(); i++)
        rail_volts_[i] = now[i].volts;
    for (auto &c : cells_) {
        settle(*c);
        plan(*c);
    }
}

// ---------------------------------------------------------------- looking

double AnalogEngine::volts_now(int cell, const Terminal &t) const {
    if (cell < 0)
        return *t.offset;
    const Cell &c = *cells_[cell];
    const double part = c.planned ? static_cast<double>(now() - c.from) / static_cast<double>(c.to - c.from) : 0;
    return c.island.at(t, part);
}

double AnalogEngine::voltage(int net, Level l) {
    if (const int rail = supplies_.find_rail(net); rail >= 0)
        return rail_volts_.empty() ? 0 : rail_volts_[rail];
    if (const auto a = analog_of_.find(net); a != analog_of_.end()) {
        const Place &p = places_.at(a->second);
        return volts_now(p.cell, p.terminal);
    }
    if (l == Level::Z || l == Level::X)
        return std::nan("");
    const auto d = digital_.find(net);
    // Nothing but a resistor makes the net high, or an open collector would be all there is.
    if (d == digital_.end() || (is_high(l) && d->second.high < 0)) {
        if (const auto p = pulls_.find(net); p != pulls_.end())
            for (int from : p->second) {
                const int rail = supplies_.find_rail(from);
                if (rail < 0 && from != net && !analog_of_.contains(from))
                    return voltage(from, l);
                if (const double v = voltage(from, l); SupplyNetwork::is_high(v) == is_high(l))
                    return v;
            }
        return is_high(l) ? 5 : 0;
    }
    const auto &[family, low, high] = d->second;
    if (is_high(l))
        return (high < 0 ? 5 : voltage(high, Level::High)) - family.high_drop;
    return (low < 0 ? 0 : voltage(low, Level::Low)) + family.low_volts;
}

void AnalogEngine::watch_voltage(Module &m, int net, bool on) {
    const auto a = analog_of_.find(net);
    if (a == analog_of_.end())
        return;
    auto &list = cells_[places_.at(a->second).cell]->watchers;
    const auto it = std::find_if(list.begin(), list.end(), [&](const auto &w) { return w.first == &m; });
    if (on) {
        if (it == list.end())
            list.push_back({&m, 1});
        else
            it->second++;
    } else if (it != list.end() && --it->second == 0) {
        list.erase(it);
    }
}

void AnalogEngine::tell(Cell &c) {
    for (std::size_t i = 0; i < c.watchers.size(); i++) // they may leave while they are told
        c.watchers[i].first->on_voltage();
}

// Voltages that are neither low nor high, or beyond the supply of the chip that reads them.
void AnalogEngine::check_levels() {
    for (auto &c : cells_)
        if (!c->planned)
            advance(*c); // parts get warm although nothing changes
    for (Watch &w : watches_) {
        if (w.kind == Watch::Compare)
            continue;
        const double low = volts_now(w.cell, w.supply.low), high = volts_now(w.cell, w.supply.high) - low;
        if (w.kind == Watch::Power) {
            if (high > w.max_volts * 1.02)
                sim_.warn(sim_.module(w.module), "overvoltage",
                          "gets more supply voltage than the datasheet allows. A real one may be destroyed", 0, 0);
            const bool steady = std::abs(high - w.last) < 0.01; // not while it is switched on or off
            w.last = high;
            w.odd = steady && high > w.min_volts * 0.8 && high < w.min_volts * 0.98 ? w.odd + 1 : 0;
            if (w.odd >= 3)
                sim_.warn(sim_.module(w.module), "undervoltage", "gets less supply voltage than it needs", 0, 0);
            continue;
        }
        if (!w.detector->fine) // nobody reads it as a level
            continue;
        const double v = volts_now(w.cell, w.detector->a) - low;
        const LogicFamily &f = w.family;
        const bool schmitt = f.hysteresis >= 0.2 || f.hysteresis_of_supply >= 0.08; // any voltage will do
        const bool between = !schmitt && v > f.low_max + f.low_max_of_supply * high && v < f.high_min + f.high_min_of_supply * high;
        const bool outside = v > high + 0.6 || v < -0.6;
        const bool steady = std::abs(v - w.last) < 0.03;
        w.last = v;
        w.odd = (between || outside) && steady && high > 1 ? w.odd + 1 : 0;
        if (w.odd < 2)
            continue;
        if (outside)
            sim_.warn(sim_.module(w.module), "input-voltage", "a logic input gets a voltage outside its supply", 0, 0);
        else
            sim_.warn(sim_.module(w.module), "weak-level", "a logic input gets a voltage that is neither low nor high", 0, 0);
    }
}

AnalogEngine::Statistics AnalogEngine::statistics() const {
    Statistics s;
    for (const auto &c : cells_) {
        s.islands++;
        s.nodes += c->island.nodes;
        s.steps += c->island.steps;
        s.rejected += c->island.rejected;
        s.rounds += c->island.iterations;
        s.failures += c->island.failures;
    }
    return s;
}

} // namespace theseus
