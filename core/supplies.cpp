// SPDX-License-Identifier: AGPL-3.0-or-later
#include <cstdio>
#include "supplies.h"

#include <cstring>
#include <utility>

#include "analog_engine.h"
#include "theseus/recorder.h"

#include <algorithm>
#include <cmath>
#include <regex>

namespace theseus {

int SupplyNetwork::find_rail(int net) const {
    const auto it = std::find(nets_.begin(), nets_.end(), net);
    return net < 0 || it == nets_.end() ? -1 : static_cast<int>(it - nets_.begin());
}

int SupplyNetwork::rail(int net) {
    if (const int r = find_rail(net); r >= 0)
        return r;
    nets_.push_back(net);
    return static_cast<int>(nets_.size()) - 1;
}

std::vector<SupplyNetwork::Potential> SupplyNetwork::solve(bool all_on, bool *fight) const {
    std::vector<Potential> out(nets_.size());
    for (std::size_t i = 0; i < out.size(); i++)
        out[i].island = static_cast<int>(i);
    // Joins two islands, moving one of them to the right voltage.
    auto join = [&](const Source &s, double volts) {
        const Potential a = out[s.plus], b = out[s.minus];
        if (a.island == b.island)
            return std::abs(a.volts - b.volts - volts) < 1e-3;
        for (Potential &p : out)
            if (p.island == a.island)
                p = {b.island, p.volts - a.volts + b.volts + volts};
        return true;
    };
    for (const Source &s : sources)
        if ((s.on || all_on) && !join(s, s.volts) && fight)
            *fight = true;
    // A source that is off gives 0 V, unless another one feeds the same nets.
    for (const Source &s : sources)
        if (!s.on && !all_on)
            join(s, 0);

    // Voltages count from a ground symbol, or else from the negative end of the first source.
    std::vector<double> zero(out.size(), 0);
    std::vector<bool> known(out.size(), false);
    auto reference = [&](int rail) {
        if (const int i = out[rail].island; !known[i]) {
            known[i] = true;
            zero[i] = out[rail].volts;
        }
    };
    for (int g : grounds_)
        reference(g);
    for (const Source &s : sources)
        reference(s.minus);
    for (Potential &p : out)
        p.volts -= zero[p.island];
    return out;
}

std::vector<SupplyNetwork::Finding> SupplyNetwork::settle() {
    std::vector<Finding> found;
    bool fight = false;
    now_ = solve(false, &fight);
    if (fight)
        found.push_back({-1, "supply-fight", "two supplies with different voltages are connected in parallel"});
    for (std::size_t i = 0; i < chips.size(); i++) {
        Chip &c = chips[i];
        const int id = static_cast<int>(i);
        c.on = true;
        for (const Feed &f : c.feeds) {
            if (c.ground < 0 || f.pin_rail < 0) {
                found.push_back({id, "no-supply", "is off: a supply pin is not connected to any supply"});
                c.on = false;
                break;
            }
            const Potential plus = now_[f.pin_rail], minus = now_[c.ground];
            double volts = plus.volts - minus.volts;
            Feed limits = f;
            if (f.max < 0) { // a negative supply, such as VBB of NMOS chips: the same checks, mirrored
                volts = -volts;
                limits.min = -f.max, limits.max = -f.min;
            }
            if (plus.island != minus.island) {
                found.push_back({id, "no-supply", "is off: its supply and its ground belong to isolated circuits"});
                c.on = false;
                break;
            }
            if (volts < -0.5)
                found.push_back({id, "reversed", "is off: its supply is connected the wrong way round"});
            else if (volts > limits.max * 1.001)
                found.push_back({id, "overvoltage", "gets more supply voltage than the datasheet allows. A real one "
                                                    "may be destroyed"});
            else if (volts >= limits.min * 0.8 && volts < limits.min * 0.999)
                found.push_back({id, "undervoltage", "gets less supply voltage than the datasheet asks for"});
            else if (volts >= 0.5 && volts < limits.min * 0.8) { // a supply that is switched off says nothing
                char why[160];
                std::snprintf(why, sizeof why, "is off: its supply of %.3g V is far below the %.3g V that the datasheet asks for",
                              volts, limits.min);
                found.push_back({id, "undervoltage", why});
            }
            c.on &= volts >= limits.min * 0.8; // below that it is not expected to do anything useful
        }
    }
    return found;
}

void SupplyNetwork::drive_rails() {
    for (std::size_t i = 0; i < nets_.size(); i++)
        drive(static_cast<int>(i), level(is_high(now_[i].volts)), 0, Strength::Supply);
}

void SupplyNetwork::update() {
    for (const Finding &f : settle())
        sim_.warn(f.chip < 0 ? *this : sim_.module(chips[f.chip].module), f.code, f.message, 0, 0);
    drive_rails();
    for (const Chip &c : chips)
        sim_.set_power(c.module, c.on);
    if (on_update)
        on_update();
}

void SourceBlock::on_input(std::string_view channel, std::span<const std::uint8_t> bytes) {
    if (channel == "look" && engine_) {
        engine_->account(self_);
        SupplyReading r{};
        for (const Limited &l : limited_) {
            analog::Regulator &g = *l.regulator;
            if (l.output < 0 || l.output > 2)
                continue;
            const double s = std::exchange(g.seconds, 0);
            const double amperes = s > 0 ? std::exchange(g.coulombs, 0) / s : g.amperes;
            const double volts = s > 0 ? std::exchange(g.volt_seconds, 0) / s : g.m.volts;
            r.volts[l.output] = volts;
            r.amperes[l.output] = amperes;
            r.limited[l.output] = amperes > 0.97 * g.m.max_amperes && volts < 0.99 * g.m.volts ? 2 : 1;
        }
        std::uint8_t out[sizeof r];
        std::memcpy(out, &r, sizeof r);
        emit("outputs", out);
        return;
    }
    if (channel != "set")
        return;
    const std::string text(bytes.begin(), bytes.end());
    const auto equals = text.find('=');
    if (equals == std::string::npos)
        return;
    const std::string name = text.substr(0, equals);
    const std::string value = text.substr(equals + 1);
    double volts = 0;
    for (const Limited &l : limited_)
        if (l.limit == name && parse_number(value, volts) && volts > 0)
            engine_->change(self_, [&] { l.regulator->m.max_amperes = volts; });
    for (const Knob &k : knobs_) {
        if (k.parameter != name)
            continue;
        SupplyNetwork::Source &s = network_.sources[k.source];
        if (k.is_switch) {
            s.on = value == "true" || value == "1";
            for (const Limited &l : limited_)
                if (l.output == k.output)
                    engine_->change(self_, [&] { l.discharge->closed = !s.on; });
        } else if (parse_number(value, volts) && volts >= k.min && volts <= k.max) {
            s.volts = volts + (k.output >= 0 ? kHeadroom : 0);
            for (const Limited &l : limited_)
                if (l.output == k.output)
                    engine_->change(self_, [&] { l.regulator->m.volts = volts; });
        }
        network_.update();
    }
}

double volts_of_name(const std::string &net) {
    static const std::regex pattern(R"(([+-]?\d+)(?:\.(\d+))?V(\d*).*)", std::regex::icase);
    std::smatch m;
    if (!std::regex_match(net, m, pattern))
        return 5;
    const std::string decimals = m[2].matched ? m[2].str() : m[3].str();
    return std::stod(m[1].str() + "." + (decimals.empty() ? "0" : decimals));
}

} // namespace theseus
