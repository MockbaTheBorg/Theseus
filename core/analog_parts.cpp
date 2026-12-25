// SPDX-License-Identifier: AGPL-3.0-or-later
#include "analog_parts.h"

#include <complex>
#include <cstring>
#include <numbers>
#include <stdexcept>
#include <utility>

#include "theseus/recorder.h"

namespace theseus {

using namespace analog;
using json = theseus::Json;

void AnalogPart::on_input(std::string_view channel, std::span<const std::uint8_t> bytes) {
    if (channel == "press" && pressed && !bytes.empty()) {
        engine_.change(index, [&] { pressed->closed = bytes[0]; });
    } else if (channel == "set") {
        const std::string text(bytes.begin(), bytes.end());
        const auto equals = text.find('=');
        if (equals == std::string::npos)
            return;
        const std::string name = text.substr(0, equals), value = text.substr(equals + 1);
        double v;
        const bool number = parse_number(value, v);
        for (const Knob &k : knobs)
            if (k.parameter == name && k.choose)
                engine_.change(index, [&] { k.choose(value); });
            else if (k.parameter == name && number && v >= k.min && v <= k.max)
                engine_.change(index, [&] { k.turn(v); });
    } else if (channel == "look" && now() > looked_) {
        engine_.account(index);
        const double seconds = static_cast<double>(now() - looked_) * 1e-12;
        if (!lamps.empty()) {
            looked_ = now();
            // Ten milliamperes count as full brightness. The eye sees much less light than that well.
            std::vector<std::uint8_t> light;
            for (Diode *lamp : lamps) {
                const double part = std::min(1.0, std::exchange(lamp->charge, 0) / seconds / 10e-3);
                light.push_back(static_cast<std::uint8_t>(part > 4e-3 ? 45 + 210 * std::sqrt(part) : 0));
            }
            emit("light", light);
        } else if (meter && meter->seconds > 0) {
            looked_ = now();
            ProbeReading r{};
            r.level = unit;
            r.value = std::exchange(meter->sum, 0) / meter->seconds * scale;
            const double square = std::exchange(meter->squares, 0) / meter->seconds * scale * scale;
            r.ripple = std::sqrt(std::max(square - r.value * r.value, 0.0));
            meter->seconds = 0;
            std::uint8_t out[sizeof r];
            std::memcpy(out, &r, sizeof r);
            emit("reading", out);
        }
    }
}

namespace {

// Reads the numbers of a device. Each may be a number, a text like "4k7", "$parameter", or a table such
// as {"by": "colour", "red": 1.8, "green": 2.1}.
class Fields {
  public:
    Fields(const ModuleInfo &m, const json &device, const Params &p) : module_(m), params_(p) {
        if (device.contains("model"))
            all_ = m.behavior.at("models").at(device["model"].get<std::string>());
        all_.update(device);
    }
    bool has(const char *key) const { return all_.contains(key); }
    const json &raw(const char *key) const { return all_.at(key); }
    double number(const json &v, const char *key) const {
        double out = 0;
        if (v.is_number())
            return v;
        if (v.is_object())
            return number(v.at(params_.str(v.at("by"))), key);
        std::string s = v;
        if (s.starts_with('$'))
            s = params_.str(s.substr(1));
        if (!parse_number(s, out))
            throw std::runtime_error(module_.name + ": '" + s + "' is not a number for " + key);
        return out;
    }
    void read(const char *key, double &target) const {
        if (all_.contains(key))
            target = number(all_[key], key);
    }
    double read_or(const char *key, double otherwise) const {
        read(key, otherwise);
        return otherwise;
    }
    // The same for a value that the user can change while the circuit runs.
    void live(const char *key, double &target, AnalogPart *part) const {
        read(key, target);
        if (part && all_.contains(key) && all_[key].is_string())
            if (const std::string s = all_[key]; s.starts_with('$'))
                part->knobs.push_back({s.substr(1), [&target](double v) { target = v; }});
    }
    // A name that the user can change while the circuit runs.
    void live_choice(const char *key, AnalogPart *part, std::function<void(const std::string &)> choose) const {
        if (part && all_.contains(key) && all_[key].is_string())
            if (const std::string s = all_[key]; s.starts_with('$'))
                part->knobs.push_back({s.substr(1), {}, -INFINITY, INFINITY, std::move(choose)});
    }
    std::string text(const char *key) const {
        const std::string s = all_.at(key);
        return s.starts_with('$') ? params_.str(s.substr(1)) : s;
    }
    bool flag(const char *key) const {
        if (!all_.contains(key))
            return false;
        if (all_[key].is_boolean())
            return all_[key];
        const std::string s = text(key);
        return s == "true" || s == "1";
    }

  private:
    const ModuleInfo &module_;
    const Params &params_;
    json all_ = json::object();
};

} // namespace

void add_devices(AnalogEngine &engine, int module, const ModuleInfo &info, const Params &params,
                 const std::vector<int> &nets, AnalogPart *part, std::uint64_t seed) {
    std::map<std::string, Terminal> inner;
    auto pin_net = [&](const std::string &name) {
        const int i = info.find_pin(name);
        if (i >= 0)
            return nets.at(i);
        for (std::size_t k = 0; k < info.internal.size(); k++)
            if (info.internal[k] == name)
                return nets.at(info.pins.size() + k);
        throw std::runtime_error(info.name + ": unknown pin '" + name + "'");
    };
    auto terminal = [&](const std::string &name) -> Terminal {
        if (const int i = info.find_pin(name); i >= 0 && nets.at(i) >= 0)
            return engine.terminal(nets[i]);
        const auto [it, fresh] = inner.try_emplace(name);
        if (fresh)
            it->second = engine.internal_node();
        return it->second;
    };
    // Two parts with the same number are never quite the same. -1 to 1, always the same for this part.
    auto chance = [&] {
        seed = (seed + 0x9e3779b97f4a7c15ull) * 0xbf58476d1ce4e5b9ull;
        seed ^= seed >> 29;
        return static_cast<double>(seed >> 12) / static_cast<double>(1ull << 51) - 1;
    };

    for (const json &j : info.behavior.at("analog")) {
        const Fields f(info, j, params);
        const std::string type = f.text("type");
        std::vector<Terminal> t;
        for (const std::string name : j.at("pins"))
            t.push_back(terminal(name));
        auto need = [&](std::size_t n) {
            if (t.size() != n)
                throw std::runtime_error(info.name + ": a " + type + " needs " + std::to_string(n) + " pins");
        };
        auto diode = [&] {
            Diode::Model m;
            f.read("n", m.n);
            f.read("rs", m.rs);
            f.read("is", m.is);
            f.read("cj", m.cj);
            f.read("tt", m.tt);
            f.read("breakdown", m.breakdown);
            f.read("max_amperes", m.max_amperes);
            f.read("watts", m.watts);
            m.light = f.flag("light");
            if (f.has("volts")) { // forward voltage at `amperes`
                const double amperes = f.read_or("amperes", 10e-3);
                m.is = amperes / std::exp((f.read_or("volts", 2) - amperes * m.rs) / (m.n * kVt));
            }
            m.rs += f.read_or("series", 0); // a resistor in the same body
            return m;
        };
        if (type == "resistor") {
            need(2);
            Resistor &d = engine.add(module, std::make_unique<Resistor>(t[0], t[1], 1.0, f.read_or("watts", INFINITY)));
            f.live("ohms", d.ohms, part);
        } else if (type == "potentiometer") { // end, wiper, end
            need(3);
            const double ohms = f.read_or("ohms", 10e3);
            Resistor &low = engine.add(module, std::make_unique<Resistor>(t[0], t[1], 1.0));
            Resistor &high = engine.add(module, std::make_unique<Resistor>(t[1], t[2], 1.0));
            auto turn = [&low, &high, ohms](double position) {
                const double p = std::clamp(position / 100, 0.0, 1.0);
                low.ohms = 1 + ohms * (1 - p); // beside pin 1
                high.ohms = 1 + ohms * p;
            };
            turn(f.read_or("position", 50));
            if (part)
                part->knobs.push_back({f.raw("position").get<std::string>().substr(1), turn});
        } else if (type == "capacitor") {
            need(2);
            Capacitor &d = engine.add(module, std::make_unique<Capacitor>(t[0], t[1], 1e-7, f.flag("polar")));
            f.read("farads", d.farads);
            f.read("volts", d.max_volts);
        } else if (type == "inductor") {
            need(2);
            engine.add(module, std::make_unique<Inductor>(t[0], t[1], f.read_or("henries", 1e-3), f.read_or("ohms", 0)));
        } else if (type == "crystal") { // the usual model: a series resonance beside the capacitance of the plates
            need(2);
            const double f0 = f.read_or("hertz", 4e6), q = f.read_or("q", 50e3), load = f.read_or("load", 18e-12);
            const bool slow = f0 < 1e6; // small crystals for watches
            const double motion = slow ? 3e-15 : 20e-15, plates = slow ? 1.5e-12 : 5e-12;
            // The printed frequency is the one with the load capacitance across the crystal.
            const double w = 2 * std::numbers::pi * f0 / (1 + motion / (2 * (plates + load)));
            // The solver takes 100 steps a period, and turns a resonance a little too slowly and damps it a little.
            // Both errors are far more than a crystal forgives, but known, so they are taken off here.
            const double h = 1 / (f0 * 100), g = 2 - std::numbers::sqrt2;
            auto turn = [&](double angle) { // what one step of the solver does to a vector that rotates
                const std::complex<double> z(0, angle), half = (1. + g * z / 2.) / (1. - g * z / 2.);
                return (half / (g * (2 - g)) - (1 - g) * (1 - g) / (g * (2 - g))) / (1. - (1 - g) / (2 - g) * z);
            };
            double angle = w * h;
            for (int i = 0; i < 20; i++)
                angle += w * h - std::arg(turn(angle));
            const double wide = angle / h, damped = -2 * std::log(std::abs(turn(angle))) / (w * h);
            const double henries = 1 / (wide * wide * motion), ohms = wide * henries * std::max(1 / q - damped, 0.0);
            engine.add(module, std::make_unique<Resonance>(t[0], t[1], henries, motion, ohms, h));
            engine.add(module, std::make_unique<Capacitor>(t[0], t[1], plates, false));
        } else if (type == "diode") { // anode, cathode
            need(2);
            Diode &d = engine.add(module, std::make_unique<Diode>(t[0], t[1], diode()));
            if (part && d.m.light)
                part->lamps.push_back(&d);
        } else if (type == "coupler") { // anode, cathode, collector, emitter
            need(4);
            Optocoupler &d = engine.add(module, std::make_unique<Optocoupler>(
                                                    t[0], t[1], t[2], t[3], diode(), f.read_or("ratio", 1), f.read_or("delay", 4e-6)));
            f.read("shift", d.shift);
        } else if (type == "npn" || type == "pnp") { // collector, base, emitter
            need(3);
            Bjt::Model m;
            for (const auto &[key, target] : std::initializer_list<std::pair<const char *, double *>>{
                     {"is", &m.is}, {"bf", &m.bf}, {"br", &m.br}, {"vaf", &m.vaf}, {"ikf", &m.ikf}, {"ise", &m.ise},
                     {"ne", &m.ne}, {"cje", &m.cje}, {"cjc", &m.cjc}, {"tf", &m.tf}, {"tr", &m.tr},
                     {"breakdown", &m.breakdown}, {"max_amperes", &m.max_amperes}, {"watts", &m.watts}})
                f.read(key, *target);
            m.is *= 1 + 0.05 * chance();
            m.bf *= 1 + 0.05 * chance();
            engine.add(module, std::make_unique<Bjt>(t[0], t[1], t[2], type == "pnp", m));
        } else if (type == "nmos" || type == "pmos") { // drain, gate, source
            need(3);
            Mosfet::Model m;
            for (const auto &[key, target] : std::initializer_list<std::pair<const char *, double *>>{
                     {"vto", &m.vto}, {"kp", &m.kp}, {"lambda", &m.lambda}, {"cgs", &m.cgs}, {"cgd", &m.cgd},
                     {"is", &m.is}, {"max_amperes", &m.max_amperes}, {"watts", &m.watts}, {"max_gate", &m.max_gate}})
                f.read(key, *target);
            m.vto *= 1 + 0.02 * chance();
            engine.add(module, std::make_unique<Mosfet>(t[0], t[1], t[2], type == "pmos", m));
        } else if (type == "clamps") { // pin, negative supply, positive supply
            need(3);
            engine.add(module, std::make_unique<Clamps>(t[0], t[1], t[2]));
        } else if (type == "ujt") { // emitter, base 1, base 2
            need(3);
            Ujt::Model m;
            for (const auto &[key, target] : std::initializer_list<std::pair<const char *, double *>>{
                     {"rbb", &m.rbb}, {"eta", &m.eta}, {"is", &m.is}, {"n", &m.n}, {"rs", &m.rs},
                     {"modulation", &m.modulation}, {"transit", &m.transit}})
                f.read(key, *target);
            engine.add(module, std::make_unique<Ujt>(t[0], t[1], t[2], m));
        } else if (type == "opamp") { // plus, minus, output, positive supply, negative supply
            need(5);
            OpAmp::Model m;
            for (const auto &[key, target] : std::initializer_list<std::pair<const char *, double *>>{
                     {"gain", &m.gain}, {"bandwidth", &m.bandwidth}, {"slew", &m.slew}, {"low_swing", &m.low_swing},
                     {"high_swing", &m.high_swing}, {"ohms", &m.ohms}, {"max_amperes", &m.max_amperes},
                     {"offset", &m.offset}, {"bias", &m.bias}, {"input_ohms", &m.input_ohms}, {"supply", &m.supply},
                     {"low_input", &m.low_input}, {"high_input", &m.high_input}, {"least", &m.least}})
                f.read(key, *target);
            m.offset *= chance();
            engine.add(module, std::make_unique<OpAmp>(t[0], t[1], t[2], t[3], t[4], m));
        } else if (type == "comparator") { // the same pins; open collector
            need(5);
            Comparator::Model m;
            for (const auto &[key, target] : std::initializer_list<std::pair<const char *, double *>>{
                     {"offset", &m.offset}, {"bias", &m.bias}, {"response", &m.response},
                     {"max_amperes", &m.max_amperes}, {"ohms", &m.ohms}, {"supply", &m.supply},
                     {"high_input", &m.high_input}, {"high_ohms", &m.high_ohms}})
                f.read(key, *target);
            m.offset *= chance();
            engine.add(module, std::make_unique<Comparator>(t[0], t[1], t[2], t[3], t[4], m));
        } else if (type == "regulator") { // input, output, common
            need(3);
            Regulator::Model m;
            for (const auto &[key, target] : std::initializer_list<std::pair<const char *, double *>>{
                     {"volts", &m.volts}, {"dropout", &m.dropout}, {"ohms", &m.ohms}, {"max_amperes", &m.max_amperes},
                     {"common_amperes", &m.common_amperes}, {"inner_amperes", &m.inner_amperes},
                     {"watts", &m.watts}, {"max_input", &m.max_input}, {"efficiency", &m.efficiency}})
                f.read(key, *target);
            m.negative = f.flag("negative");
            engine.add(module, std::make_unique<Regulator>(t[0], t[1], t[2], m));
        } else if (type == "shunt") { // cathode, anode, reference
            need(3);
            Shunt::Model m;
            for (const auto &[key, target] : std::initializer_list<std::pair<const char *, double *>>{
                     {"volts", &m.volts}, {"siemens", &m.siemens}, {"delay", &m.delay}, {"saturation", &m.saturation},
                     {"bias", &m.bias}, {"max_amperes", &m.max_amperes}, {"max_volts", &m.max_volts}, {"watts", &m.watts}})
                f.read(key, *target);
            m.volts *= 1 + f.read_or("spread", 0) * chance();
            engine.add(module, std::make_unique<Shunt>(t[0], t[1], t[2], m));
        } else if (type == "current") { // flows from the first pin to the second
            need(2);
            engine.add(module, std::make_unique<CurrentSource>(t[0], t[1], f.read_or("amperes", 1e-3),
                                                               f.read_or("needs", 0.3)));
        } else if (type == "switch") {
            need(2);
            Switch &s = engine.add(module, std::make_unique<Switch>(t[0], t[1], f.read_or("ohms", 0.05)));
            f.read("off_ohms", s.off_ohms);
            f.read("max_amperes", s.max_amperes);
            s.closed = f.flag("closed");
            if (f.has("at")) { // one contact of a selector: closed while the parameter is at its number
                const auto turn = [&s, at = f.read_or("at", 1)](double position) { s.closed = std::lround(position) == at; };
                turn(f.read_or("position", 1));
                if (part)
                    part->knobs.push_back({f.raw("position").get<std::string>().substr(1), turn});
            } else if (f.has("control"))
                engine.add_control(pin_net(f.text("control")), s, s);
            else if (part)
                part->pressed = &s;
        } else if (type == "mirror") { // the pin that keeps its voltage, common
            need(2);
            auto mirror = std::make_unique<Mirror>(t[0], t[1], f.read_or("volts", 0), f.read_or("ohms", 50));
            if (f.has("follow"))
                mirror->follow = terminal(f.text("follow"));
            if (f.has("by"))
                mirror->by = terminal(f.text("by"));
            f.read("by_none", mirror->by_none);
            f.read("by_full", mirror->by_full);
            for (const json &o : j.at("outputs")) {
                const Fields copy(info, o, params);
                auto out = std::make_unique<Mirror::Out>();
                out->from = terminal(o.at("pins").at(0));
                out->to = terminal(o.at("pins").at(1));
                copy.read("ratio", out->ratio);
                copy.read("needs", out->needs);
                copy.read("drop", out->drop);
                out->contact.closed = !copy.has("control");
                mirror->outs.push_back(std::move(out));
            }
            Mirror &m = engine.add(module, std::move(mirror));
            for (std::size_t i = 0; i < m.outs.size(); i++)
                if (const json &o = j.at("outputs")[i]; o.contains("control"))
                    engine.add_control(pin_net(o["control"]), m, m.outs[i]->contact);
        } else if (type == "transfer") { // input, its common, output, its common
            need(4);
            engine.add(module, std::make_unique<Transfer>(t[0], t[1], t[2], t[3], f.read_or("gain", 1), f.read_or("volts", 0),
                                                          f.read_or("ohms", 1)));
        } else if (type == "generator") { // plus, minus
            need(2);
            auto shape = [](const std::string &s) {
                return s == "square" ? Generator::Square : s == "triangle" ? Generator::Triangle : Generator::Sine;
            };
            Generator &g = engine.add(module, std::make_unique<Generator>(t[0], t[1], shape(f.text("shape")), 1e3, 1.0,
                                                                          0.0, f.read_or("ohms", 50)));
            f.live_choice("shape", part, [&g, shape](const std::string &s) { g.shape = shape(s); });
            f.live("hertz", g.hertz, part);
            f.live("amplitude", g.amplitude, part);
            f.live("offset", g.offset, part);
            if (!(g.hertz > 0))
                throw std::runtime_error(info.name + ": the frequency must be more than 0");
        } else if (type == "function") { // plus, minus: a channel of a function generator, or its sync output
            need(2);
            FunctionOutput &g = engine.add(module, std::make_unique<FunctionOutput>(t[0], t[1]));
            g.sync = f.has("sync");
            const auto follow = [&g](const std::string &s) { g.channel = s == "ch1" ? 0 : s == "ch2" ? 1 : -1; };
            if (g.sync)
                f.live_choice("sync", part, follow);
            follow(f.text(g.sync ? "sync" : "channel"));
            for (int i = 0; i < 2; i++)
                for (const std::string name : {"output", "shape", "hertz", "amplitude", "offset", "duty", "phase", "edge", "load", "wave", "modulation"}) {
                    const std::string full = name + (i ? "_2" : "_1");
                    if (!g.functions[i].set(name, params.str(full), 0))
                        throw std::runtime_error(info.name + ": '" + params.str(full) + "' makes no sense for " + full);
                    if (part)
                        part->knobs.push_back({full, {}, -INFINITY, INFINITY, [&g, i, name, part](const std::string &s) {
                                                   g.functions[i].set(name, s, part->seconds());
                                               }});
                }
            if (part) { // the keys of its front
                part->knobs.push_back({"fire", {}, -INFINITY, INFINITY, [&g, part](const std::string &s) {
                                           g.functions[s == "2"].fire(part->seconds());
                                       }});
                part->knobs.push_back({"align", {}, -INFINITY, INFINITY, [&g, part](const std::string &) { g.align(part->seconds()); }});
            }
            engine.add_control(pin_net(f.text("trigger")), g, g);
        } else if (type == "meter") {
            need(2);
            Meter &d = engine.add(module, std::make_unique<Meter>(t[0], t[1], f.read_or("ohms", 10e6)));
            if (part) {
                part->meter = &d;
                part->unit = f.text("unit")[0];
                part->scale = part->unit == 'A' ? 1 / d.ohms : 1;
            }
        } else if (type == "compare") { // `out` is high while the first pin is above the second
            need(2);
            Detector d;
            d.a = t[0];
            d.low = d.high = t[1];
            f.read("volts", d.volts);
            d.hysteresis = f.read_or("hysteresis", 1e-3);
            engine.add_compare(pin_net(f.text("out")), d);
        } else {
            throw std::runtime_error(info.name + ": unknown analog device '" + type + "'");
        }
    }
    if (part)
        for (AnalogPart::Knob &k : part->knobs)
            if (const ParamInfo *p = info.find_param(k.parameter)) {
                parse_number(p->min, k.min);
                parse_number(p->max, k.max);
            }
}

LogicFamily logic_family(const json &families, const json &entry) {
    json all = json::object();
    const std::string name = entry.is_string() ? entry.get<std::string>() : entry.value("family", "cmos");
    if (families.contains(name))
        all = families[name];
    else if (entry.is_string())
        throw std::runtime_error("unknown logic family '" + name + "'");
    if (entry.is_object())
        all.update(entry);
    LogicFamily f;
    for (const auto &[key, target] : std::initializer_list<std::pair<const char *, double *>>{
             {"threshold", &f.threshold}, {"threshold_of_supply", &f.threshold_of_supply},
             {"low_max", &f.low_max}, {"low_max_of_supply", &f.low_max_of_supply},
             {"high_min", &f.high_min}, {"high_min_of_supply", &f.high_min_of_supply}, {"hysteresis", &f.hysteresis},
             {"hysteresis_of_supply", &f.hysteresis_of_supply},
             {"low_volts", &f.low_volts}, {"low_ohms", &f.low_ohms}, {"high_drop", &f.high_drop},
             {"high_ohms", &f.high_ohms}, {"max_low", &f.max_low}, {"max_high", &f.max_high},
             {"supply_exponent", &f.supply_exponent}, {"input_volts", &f.input_volts}, {"input_ohms", &f.input_ohms},
             {"clamps", &f.clamps}})
        *target = all.value(key, *target);
    return f;
}

} // namespace theseus
