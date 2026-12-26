// SPDX-License-Identifier: AGPL-3.0-or-later
#include "netlist.h"

#include <algorithm>
#include <climits>
#include <optional>
#include <stdexcept>

namespace theseus {

using json = theseus::Json;

int NetBuilder::fresh() {
    parent_.push_back(static_cast<int>(parent_.size()));
    return parent_.back();
}

int NetBuilder::at(Point p) {
    auto [it, is_new] = points_.try_emplace(p, 0);
    if (is_new)
        it->second = fresh();
    return it->second;
}

int NetBuilder::named(const std::string &n) {
    auto [it, is_new] = names_.try_emplace(n, 0);
    if (is_new)
        it->second = fresh();
    return it->second;
}

int NetBuilder::find(int i) {
    while (parent_[i] != i)
        i = parent_[i] = parent_[parent_[i]];
    return i;
}

void NetBuilder::wire(int a, int b) {
    join(a, b);
    wired_.push_back(a);
}

const ModuleInfo &NetBuilder::add(const Part &p) {
    const ModuleInfo *m = store_.module(p.module);
    if (!m)
        throw std::runtime_error(p.ref + ": unknown module '" + p.module + "'");
    if (is_supply_symbol(p.module)) { // all symbols with one name are one source
        const std::string net = supply_net(p, store_);
        const auto [it, is_new] = rails_.try_emplace(net, p);
        if (!is_new && (it->second.module != p.module || it->second.params != p.params))
            throw std::runtime_error("the symbols of supply '" + net + "' do not agree: " +
                                     (it->second.module != p.module ? "one is a ground" : "compare their voltages"));
        return *m;
    }
    const auto [it, is_new] = first_.try_emplace(p.ref, p);
    if (!is_new && it->second.module != p.module)
        throw std::runtime_error(p.ref + " is used for two different parts");
    if (is_new) {
        json c{{"module", p.module}};
        for (const auto &[k, v] : p.params)
            c["params"][k] = v;
        components_[p.ref] = std::move(c);
    }
    return *m;
}

void NetBuilder::pin(const std::string &ref, const PinInfo &info, int node) { pins_.push_back({ref, &info, node}); }

Netlist NetBuilder::finish(const std::map<std::pair<std::string, std::string>, std::string> &wishes) {
    Netlist out;
    std::set<std::pair<std::string, std::string>> seen;
    for (const Pin &p : pins_)
        seen.insert({p.ref, p.info->name});
    for (const auto &[ref, p] : first_)
        for (const PinInfo &info : store_.module(p.module)->pins)
            if ((info.type == "power" || info.type == "ground") && !seen.contains({ref, info.name})) {
                out.without_supply.push_back(ref);
                break;
            }

    // Supplies name a net first, then labels in alphabetical order, then wishes, then the first pin.
    std::map<int, std::string> net_names;
    std::set<std::string> taken;
    auto name = [&](int node, const std::string &n) {
        if (net_names.contains(node))
            return;
        std::string unique = n;
        for (int i = 2; !taken.insert(unique).second; i++)
            unique = n + "_" + std::to_string(i);
        net_names[node] = unique;
    };
    for (const auto &[rail, part] : rails_)
        name(find(names_.at(rail)), rail);
    for (const auto &[label, node] : names_)
        name(find(node), label);
    std::map<int, std::vector<const Pin *>> members;
    for (const Pin &p : pins_)
        members[find(p.node)].push_back(&p);

    // A pin with nothing attached is no net.
    std::map<int, int> touches;
    for (int w : wired_)
        touches[find(w)] += 2;
    for (const auto &[node, list] : members)
        touches[node] += static_cast<int>(list.size());

    json nets = json::object();
    for (const auto &[node, list] : members) {
        if (!net_names.contains(node)) {
            if (touches[node] < 2)
                continue;
            for (const Pin *p : list)
                if (const auto w = wishes.find({p->ref, p->info->name}); w != wishes.end())
                    name(node, w->second);
            name(node, "Net-(" + list[0]->ref + "-" + list[0]->info->name + ")");
        }
        const std::string &n = net_names.at(node);
        json &net = nets[n];
        for (const Pin *p : list) {
            net.push_back(p->ref + "." + p->info->name);
            out.pin_nets[{p->ref, p->info->name}] = n;
        }
        used_[node] = n;
    }
    // One ideal source per supply, however many symbols there are.
    for (const auto &[rail, part] : rails_) {
        const std::string ref = "#" + rail, net = net_names.at(find(names_.at(rail)));
        json c{{"module", part.module}};
        for (const auto &[k, v] : part.params)
            c["params"][k] = v;
        if (part.module == "vcc") { // the net that carries this ground may have another name
            const std::string ground = part.params.contains("ground") ? part.params.at("ground")
                                                                      : store_.module("vcc")->find_param("ground")->value;
            if (const auto it = names_.find(ground); it != names_.end())
                c["params"]["ground"] = net_names.at(find(it->second));
        }
        components_[ref] = std::move(c);
        nets[net].push_back(ref + ".1");
        used_[find(names_.at(rail))] = net;
    }
    out.circuit = {{"components", std::move(components_)}, {"nets", std::move(nets)}};
    return out;
}

std::string NetBuilder::net_of(int node) {
    const auto it = used_.find(find(node));
    return it == used_.end() ? std::string() : it->second;
}

// ---------------------------------------------------------------- comparison with the sheet

namespace {


// Parts that may be turned round, such as resistors.
bool symmetrical(const ModuleInfo &m) {
    if (m.pins.size() != 2 || !m.behavior.contains("analog") || m.behavior["analog"].size() != 1)
        return false;
    const auto &d = m.behavior["analog"][0];
    const std::string type = d.at("type");
    return type == "resistor" || type == "inductor" || type == "switch" ||
           (type == "capacitor" && !d.value("polar", false));
}


std::string plain(const std::string &ref) { return ref.starts_with("#") ? ref.substr(1) : ref; }
std::string shown(const std::string &pin) { return pin.starts_with("#") ? pin.substr(1, pin.size() - 3) : pin; }

long long distance(Point a, Point b) { return static_cast<long long>(std::abs(a.x - b.x)) + std::abs(a.y - b.y); }

} // namespace

Wiring wiring(const Schematic &s, const std::vector<Contact> &contacts, const std::vector<const Part *> &parts,
              NetBuilder &n, const SymbolStore &store) {
    Wiring w;
    const Netlist sheet = extract_netlist(s, store);
    for (const auto &[net, pins] : sheet.circuit.at("nets").items())
        for (const std::string pin : pins)
            w.wanted[pin] = net;
    for (const Part &p : s.parts)
        if (!on_boards(p, store))
            w.simulation_only.insert(p.ref);
    for (const auto &[ref, c] : sheet.circuit.at("components").items())
        if (!w.simulation_only.contains(ref))
            w.sheet_refs.insert(ref);
    w.contacts = contacts;
    for (const Part *p : parts)
        w.board_refs.insert(is_supply_symbol(p->module) ? "#" + supply_net(*p, store) : p->ref);

    // A resistor the other way round is the same circuit. Judge by what the rest of its nets says.
    std::map<std::string, std::pair<std::string, std::string>> pairs; // pins of symmetrical parts
    for (const Part *p : parts)
        if (const ModuleInfo *m = store.module(p->module); m && symmetrical(*m))
            pairs[p->ref] = {p->ref + "." + m->pins[0].name, p->ref + "." + m->pins[1].name};
    std::map<std::string, int> node_of;
    std::set<std::string> loose;
    for (const auto &[ref, pins] : pairs)
        loose.insert({pins.first, pins.second});
    for (const Contact &c : w.contacts)
        node_of[c.pin] = n.find(c.node);
    for (bool again = true; again;) {
        again = false;
        std::map<int, std::set<std::string>> votes;
        for (const auto &[pin, node] : node_of)
            if (!loose.contains(pin) && w.wanted.contains(pin))
                votes[node].insert(w.wanted.at(pin));
        for (auto it = pairs.begin(); it != pairs.end();) {
            const auto &[a, c] = it->second;
            auto fits = [&](const std::string &pin, const std::string &as) {
                const auto v = votes.find(node_of.at(pin));
                return v != votes.end() && w.wanted.contains(as) && v->second.contains(w.wanted.at(as)) ? 1 : 0;
            };
            const int straight = fits(a, a) + fits(c, c), turned = fits(a, c) + fits(c, a);
            if (straight == turned) {
                ++it;
                continue;
            }
            if (turned > straight) {
                const auto wa = w.wanted.find(a), wc = w.wanted.find(c);
                std::optional<std::string> na, nc;
                if (wa != w.wanted.end())
                    na = wa->second;
                if (wc != w.wanted.end())
                    nc = wc->second;
                for (const auto &[pin, net] : {std::pair{a, nc}, std::pair{c, na}})
                    if (net)
                        w.wanted[pin] = *net;
                    else
                        w.wanted.erase(pin);
            }
            loose.erase(a);
            loose.erase(c);
            it = pairs.erase(it);
            again = true;
        }
    }
    return w;
}

Comparison compare_contacts(const Schematic &s, NetBuilder &n, const std::vector<Contact> &contacts,
                            const std::vector<const Part *> &parts, const std::vector<std::pair<int, Point>> &extra,
                            const SymbolStore &store, const std::function<std::string(const ModuleInfo *)> &why_missing) {
    Comparison out;
    const Wiring w = wiring(s, contacts, parts, n, store);
    for (const std::string &ref : w.sheet_refs)
        if (!w.board_refs.contains(ref)) {
            out.parts.push_back(ref);
            const auto part = std::find_if(s.parts.begin(), s.parts.end(), [&](const Part &p) { return p.ref == ref; });
            const ModuleInfo *m = part == s.parts.end() ? nullptr : store.module(part->module);
            out.problems.push_back({plain(ref), why_missing(m)});
        }
    for (const std::string &ref : w.board_refs)
        if (!w.sheet_refs.contains(ref))
            out.problems.push_back({plain(ref), w.simulation_only.contains(ref) ? "is only in the simulation: delete it from the board"
                                                                               : "is on the board but not in the schematic"});

    for (const Part *p : parts)
        for (const Part &q : s.parts)
            if (!is_supply_symbol(p->module) && p->ref == q.ref && p->module != q.module) {
                out.problems.push_back({p->ref, "is a " + p->module + " on the board and a " + q.module + " in the schematic"});
                break;
            }

    // Pins that should not be together.
    std::map<int, std::map<std::string, std::string>> inside; // nets of the sheet in each net of the board, with a pin
    for (const Contact &c : w.contacts) {
        if (!w.sheet_refs.contains(c.pin.substr(0, c.pin.starts_with("#") ? c.pin.size() - 2 : c.pin.find('.'))))
            continue;
        const auto it = w.wanted.find(c.pin);
        inside[n.find(c.node)].try_emplace(it == w.wanted.end() ? "\n" + c.pin : it->second, c.pin);
    }
    for (const auto &[node, nets] : inside)
        for (auto it = nets.begin(); it != nets.end(); ++it) {
            if (it == nets.begin())
                continue;
            auto text = [](const auto &x) {
                return shown(x.second) + (x.first[0] == '\n' ? " (open in the schematic)" : " (net " + x.first + ")");
            };
            out.problems.push_back({"Wrong connection", text(*nets.begin()) + " and " + text(*it) +
                                                            " are connected on the board but not in the schematic"});
        }

    // Connections that are still to be made: the shortest lines between the pieces of every net.
    std::map<std::string, std::map<int, std::vector<std::pair<Point, std::string>>>> pieces;
    for (const Contact &c : w.contacts)
        if (const auto it = w.wanted.find(c.pin); it != w.wanted.end())
            pieces[it->second][n.find(c.node)].push_back({c.at, c.pin});
    for (const auto &[node, p] : extra)
        for (auto &[net, groups] : pieces)
            if (const auto it = groups.find(n.find(node)); it != groups.end())
                it->second.push_back({p, {}});
    for (auto &[net, groups] : pieces) {
        std::vector<std::vector<std::pair<Point, std::string>>> rest;
        for (auto &[node, points] : groups)
            rest.push_back(std::move(points));
        if (rest.size() < 2)
            continue;
        std::string list;
        for (const auto &g : rest)
            for (const auto &[at, pin] : g)
                if (!pin.empty()) {
                    list += (list.empty() ? "" : " | ") + shown(pin);
                    break;
                }
        out.problems.push_back({"Net " + net, "these are not connected to each other: " + list});
        auto joined = std::move(rest.back());
        rest.pop_back();
        while (!rest.empty()) {
            long long best = LLONG_MAX;
            std::size_t which = 0;
            Missing line{{}, {}, net};
            for (std::size_t i = 0; i < rest.size(); i++)
                for (const auto &[p, pin] : rest[i])
                    for (const auto &[q, other] : joined)
                        if (const long long d = distance(p, q); d < best) {
                            best = d;
                            which = i;
                            line.a = q;
                            line.b = p;
                        }
            out.missing.push_back(line);
            joined.insert(joined.end(), rest[which].begin(), rest[which].end());
            rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(which));
        }
    }
    return out;
}

} // namespace theseus
