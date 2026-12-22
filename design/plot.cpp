// SPDX-License-Identifier: AGPL-3.0-or-later
#include "plot.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <memory>
#include <stdexcept>

#include "analog_engine.h"
#include "circuit.h"
#include "schematic.h"
#include "subcircuit.h"
#include "theseus/module.h"

namespace theseus {

namespace {

struct Failure : std::runtime_error { // for the user
    using std::runtime_error::runtime_error;
};

const std::map<std::string, std::vector<PlotSetting>> &all_settings() {
    static const std::map<std::string, std::vector<PlotSetting>> all = {
        {"ac",
         {{"source", "", "Source of the signal: a generator, such as SG1, or a pin of one, such as FG1.CH2"},
          {"output", "", "Nets to show, separated by commas: names, or pins such as U1.6"},
          {"input", "", "Net that the gain is measured against; empty: the output of the source"},
          {"from", "10", "Lowest frequency, Hz"},
          {"to", "1M", "Highest frequency, Hz"},
          {"points", "40", "Points for each tenfold of the frequency"},
          {"phase", "yes", "Show the phase too: yes or no"},
          {"title", "", "Text above the graph; empty: what it shows"}}},
        {"dc",
         {{"source", "", "Source whose voltage is swept: a generator, such as SG1"},
          {"output", "", "Nets to show, separated by commas: names, or pins such as U1.6"},
          {"from", "0", "Lowest voltage of the source, without load"},
          {"to", "5", "Highest voltage of the source, without load"},
          {"points", "101", "Number of points"},
          {"title", "", "Text above the table or graph; empty: what it shows"}}},
        {"point",
         {{"nets", "", "Nets to show, separated by commas; empty: all that have a label"},
          {"parts", "", "Parts to show, separated by commas; empty: all that take power"},
          {"title", "", "Text above the table; empty: what it shows"}}},
        {"curves",
         {{"part", "", "Diode or transistor of the sheet, such as Q1; it is measured alone"},
          {"from", "", "Lowest voltage across it (collector-emitter, drain-source, or the diode); empty: a usual one"},
          {"to", "", "Highest voltage across it; empty: a usual one"},
          {"steps", "", "Base currents, or gate voltages, separated by commas; empty: usual ones"},
          {"title", "", "Text above the graph; empty: what it shows"}}},
    };
    return all;
}

double number(const Plot &p, const std::string &name) {
    double v = 0;
    const std::string text = p.setting(name);
    if (!parse_number(text, v))
        throw Failure(name + ": '" + text + "' is no number");
    return v;
}

std::vector<std::string> split(const std::string &text) {
    std::vector<std::string> out;
    std::string item;
    for (char c : text + ",") {
        if (c == ',') {
            while (!item.empty() && item.back() == ' ')
                item.pop_back();
            if (!item.empty())
                out.push_back(item);
            item.clear();
        } else if (c != ' ' || !item.empty()) {
            item += c;
        }
    }
    return out;
}

// The circuit, built for analyses and started, but never run.
struct Bench {
    Simulator sim{{}};
    AnalogEngine *engine = nullptr;
    const Netlist &net;

    Bench(const Json &circuit, const Netlist &n, const std::filesystem::path &folder, const Library &lib) : net(n) {
        load_circuit(circuit, folder, lib, {}, sim);
        const int m = sim.find_module("Analog");
        if (m >= 0)
            engine = dynamic_cast<AnalogEngine *>(&sim.module(m));
        if (!engine)
            throw Failure("nothing on the sheet is analog");
        sim.start();
    }
    int module(const std::string &ref) const {
        const int m = sim.find_module(ref);
        if (m < 0)
            throw Failure("there is no part " + ref);
        return m;
    }
    // A net by its name, or by a pin such as U1.6.
    int find(const std::string &text) const {
        if (const int n = sim.find_net(text); n >= 0)
            return n;
        if (const auto dot = text.rfind('.'); dot != std::string::npos)
            if (const auto it = net.pin_nets.find({text.substr(0, dot), text.substr(dot + 1)}); it != net.pin_nets.end())
                if (const int n = sim.find_net(it->second); n >= 0)
                    return n;
        throw Failure("there is no net " + text);
    }
    analog::Device &source(const std::string &text) {
        if (text.empty())
            throw Failure("choose a source, such as SG1");
        const auto dot = text.find('.');
        const std::string ref = text.substr(0, dot);
        analog::Device *d = engine->source(module(ref), dot == std::string::npos ? -1 : find(text));
        if (!d)
            throw Failure(text + " is no source of a signal");
        return *d;
    }
    void rest() {
        if (!engine->rest())
            throw Failure("the circuit has no state of rest; it may oscillate");
    }
};

std::vector<double> frequencies(const Plot &p) {
    const double from = number(p, "from"), to = number(p, "to"), points = number(p, "points");
    if (!(from > 0 && to > from))
        throw Failure("the frequencies must grow from more than 0");
    if (!(points >= 1 && points <= 1000))
        throw Failure("points: from 1 to 1000 for each tenfold");
    std::vector<double> f;
    const double decades = std::log10(to / from);
    const int n = std::max(2, static_cast<int>(std::ceil(decades * points)) + 1);
    for (int i = 0; i < n; i++)
        f.push_back(from * std::pow(10, decades * i / (n - 1)));
    return f;
}

// Where y crosses `level` between two points, by the logarithm of x.
double crossing(const Trace &t, std::size_t i, double level) {
    const double a = t.y[i - 1], b = t.y[i];
    const double k = (level - a) / (b - a);
    return t.x[i - 1] * std::pow(t.x[i] / t.x[i - 1], k);
}

void measure_gain(PlotResult &r, const Trace &gain) {
    const auto top = std::max_element(gain.y.begin(), gain.y.end());
    if (top == gain.y.end() || !std::isfinite(*top))
        return;
    const std::size_t peak = static_cast<std::size_t>(top - gain.y.begin());
    const bool inside = peak > 0 && peak + 1 < gain.y.size();
    r.marks.push_back(inside ? "peak " + si_text(*top, "dB") + " at " + si_text(gain.x[peak], "Hz") : "gain " + si_text(*top, "dB"));
    const double level = *top - 3;
    std::vector<double> corners;
    for (std::size_t i = 1; i < gain.y.size(); i++)
        if ((gain.y[i - 1] - level) * (gain.y[i] - level) < 0)
            corners.push_back(crossing(gain, i, level));
    if (corners.size() == 1)
        r.marks.push_back("−3 dB at " + si_text(corners[0], "Hz"));
    else if (corners.size() == 2)
        r.marks.push_back("−3 dB at " + si_text(corners[0], "Hz") + " and " + si_text(corners[1], "Hz") +
                          ", bandwidth " + si_text(corners[1] - corners[0], "Hz"));
    if (*top > 0)
        for (std::size_t i = peak + 1; i < gain.y.size(); i++)
            if (gain.y[i - 1] >= 0 && gain.y[i] < 0) {
                r.marks.push_back("gain 1 at " + si_text(crossing(gain, i, 0), "Hz"));
                break;
            }
}

PlotResult ac(const Plot &p, Bench &b) {
    PlotResult r;
    r.x_unit = "Hz";
    r.y_unit = "dB";
    r.log_x = true;
    analog::Device &source = b.source(p.setting("source"));
    const std::vector<std::string> outputs = split(p.setting("output"));
    if (outputs.empty())
        throw Failure("choose the nets to show, such as OUT");
    std::vector<int> nets{b.engine->source_net(source)};
    if (const std::string in = p.setting("input"); !in.empty())
        nets[0] = b.find(in);
    if (nets[0] < 0)
        throw Failure("the output of " + p.setting("source") + " is not connected");
    for (const std::string &o : outputs)
        nets.push_back(b.find(o));
    const std::vector<double> f = frequencies(p);
    b.rest();
    const auto all = b.engine->response(source, nets, f);
    const bool phase = p.setting("phase") != "no";
    if (phase)
        r.right_unit = "°";
    for (std::size_t k = 0; k < outputs.size(); k++) {
        Trace gain{outputs[k], f, {}}, turn{outputs[k] + " phase", f, {}, true};
        double last = 0;
        for (std::size_t i = 0; i < f.size(); i++) {
            const std::complex<double> h = all[i][k + 1] / all[i][0];
            gain.y.push_back(std::abs(h) > 0 ? 20 * std::log10(std::abs(h)) : std::nan(""));
            double degrees = std::arg(h) * 180 / M_PI;
            if (i > 0) // without jumps of a full turn
                degrees += 360 * std::round((last - degrees) / 360);
            turn.y.push_back(last = degrees);
        }
        const std::size_t before = r.marks.size();
        measure_gain(r, gain);
        if (outputs.size() > 1) // which output each mark is of
            for (std::size_t i = before; i < r.marks.size(); i++)
                r.marks[i] = outputs[k] + ": " + r.marks[i];
        r.traces.push_back(std::move(gain));
        if (phase)
            r.traces.push_back(std::move(turn));
    }
    return r;
}

PlotResult dc(const Plot &p, Bench &b) {
    PlotResult r;
    r.x_unit = r.y_unit = "V";
    analog::Device &source = b.source(p.setting("source"));
    const std::vector<std::string> outputs = split(p.setting("output"));
    if (outputs.empty())
        throw Failure("choose the nets to show, such as OUT");
    std::vector<int> nets;
    for (const std::string &o : outputs)
        nets.push_back(b.find(o));
    const double from = number(p, "from"), to = number(p, "to"), points = number(p, "points");
    if (!(points >= 2 && points <= 10000))
        throw Failure("points: from 2 to 10000");
    const int n = static_cast<int>(points);
    for (const std::string &o : outputs)
        r.traces.push_back({o, {}, {}});
    for (int i = 0; i < n; i++) {
        const double v = from + (to - from) * i / (n - 1);
        source.hold(v);
        const bool good = b.engine->rest();
        for (std::size_t k = 0; k < nets.size(); k++) {
            r.traces[k].x.push_back(v);
            r.traces[k].y.push_back(good ? b.engine->rest_volts(nets[k]) : std::nan(""));
        }
    }
    return r;
}

PlotResult point(const Plot &p, Bench &b) {
    PlotResult r;
    b.rest();
    std::vector<std::string> nets = split(p.setting("nets"));
    if (nets.empty()) {
        for (const std::string &n : b.net.label_nets)
            if (!n.empty() && std::find(nets.begin(), nets.end(), n) == nets.end())
                nets.push_back(n);
        std::sort(nets.begin(), nets.end());
    }
    for (const std::string &n : nets)
        if (const double v = b.engine->rest_volts(b.find(n)); std::isfinite(v))
            r.rows.emplace_back(n, si_text(v, "V"));
    std::vector<std::string> parts = split(p.setting("parts"));
    const bool all = parts.empty();
    if (all)
        for (const auto &[ref, c] : b.net.circuit.at("components").items())
            if (!is_supply_symbol(c.at("module").str()))
                parts.push_back(ref);
    for (const std::string &ref : parts) {
        const AnalogEngine::Draw d = b.engine->draw(b.module(ref));
        if (all && std::abs(d.watts) < 1e-6)
            continue;
        std::string text;
        std::vector<std::pair<std::string, double>> currents; // into its pins, in the order of the netlist
        int pins = 0;
        for (const auto &[pin, name] : b.net.pin_nets)
            if (pin.first == ref) {
                pins++;
                if (const auto a = d.amperes.find(b.sim.find_net(name)); a != d.amperes.end() && std::abs(a->second) > 1e-12)
                    currents.emplace_back(pin.second, a->second);
            }
        if (pins == 2 && !currents.empty()) // what flows through it
            text = si_text(std::abs(currents[0].second), "A");
        else
            for (const auto &[pin, amperes] : currents)
                text += (text.empty() ? "" : ", ") + ("I(" + pin + ") ") + si_text(amperes, "A");
        text += (text.empty() ? "" : ", ") + si_text(d.watts, "W");
        r.rows.emplace_back(ref, text);
    }
    if (r.rows.empty())
        throw Failure("nothing to show");
    return r;
}

// The part of the sheet alone, with generators at its pins.
PlotResult curves(const Plot &p, const Netlist &net, const std::filesystem::path &folder, const Library &lib) {
    const std::string ref = p.setting("part");
    if (ref.empty())
        throw Failure("choose a part, such as Q1");
    const Json &components = net.circuit.at("components");
    if (!components.contains(ref))
        throw Failure("there is no part " + ref);
    const Json &part = components.at(ref);
    const ModuleInfo &info = lib.info(part.at("module"));
    std::string type;
    std::vector<std::string> pins;
    if (info.behavior.is_object() && info.behavior.contains("analog"))
        for (const Json &d : info.behavior.at("analog").get<Json::Array>()) {
            const std::string t = d.value("type", "");
            const bool transistor = t == "npn" || t == "pnp" || t == "nmos" || t == "pmos";
            if (transistor || (t == "diode" && type.empty())) {
                type = t;
                pins = d.at("pins").get<std::vector<std::string>>();
                if (transistor)
                    break;
            }
        }
    if (type.empty())
        throw Failure(ref + " is no diode or transistor");

    const bool diode = type == "diode", bjt = type == "npn" || type == "pnp";
    const double sign = type == "pnp" || type == "pmos" ? -1 : 1;
    // The pin across which the voltage is swept, the one that is stepped, and the common one.
    const std::string across = pins[0], driven = diode ? "" : pins[1], common = diode ? pins[1] : pins[2];
    const double base_ohms = 100e3;
    Json circuit = Json::object();
    Json &parts = circuit["components"];
    parts["DUT"] = Json::object({{"module", part.at("module")}, {"params", part.value("params", Json::object())}});
    auto generator = [&](const std::string &name, double ohms) {
        parts[name] = Json::object({{"module", "signal-generator"},
                                    {"params", Json::object({{"amplitude", "0"}, {"ohms", std::to_string(ohms)}})}});
    };
    generator("VA", diode ? 50 : 0.01);
    parts["GND"] = Json::object({{"module", "gnd"}});
    Json &nets = circuit["nets"];
    nets["A"] = Json::array({"DUT." + across, "VA.+"});
    Json ground = Json::array({"DUT." + common, "VA.-", "GND.1"});
    if (!diode) {
        generator("VB", bjt ? base_ohms : 0.01);
        nets["B"] = Json::array({"DUT." + driven, "VB.+"});
        ground.push_back("VB.-");
    }
    nets["GND"] = ground;

    PlotResult r;
    r.x_unit = "V";
    r.y_unit = "A";
    const Netlist none;
    Bench b(circuit, none, folder, lib);
    analog::Device &sweep = *b.engine->source(b.module("VA"));
    analog::Device *step = diode ? nullptr : b.engine->source(b.module("VB"));
    const int dut = b.module("DUT"), a = b.sim.find_net("A"), base = diode ? -1 : b.sim.find_net("B");

    const std::string from_text = p.setting("from"), to_text = p.setting("to");
    double from = diode ? -5 : 0, to = sign * (diode ? 5 : 10);
    if (!from_text.empty())
        from = number(p, "from");
    if (!to_text.empty())
        to = number(p, "to");
    std::vector<double> steps;
    for (const std::string &s : split(p.setting("steps"))) {
        double v = 0;
        if (!parse_number(s, v))
            throw Failure("steps: '" + s + "' is no number");
        steps.push_back(v);
    }
    if (steps.empty() && !diode)
        for (int i = 1; i <= 5; i++)
            steps.push_back(sign * (bjt ? 10e-6 * i : 1.0 + i));
    if (diode)
        steps = {0};
    const int n = 101;
    for (double s : steps) {
        Trace t{diode ? ref : (bjt ? "Ib " + si_text(s, "A") : "Vgs " + si_text(s, "V")), {}, {}};
        for (int i = 0; i < n; i++) {
            sweep.hold(from + (to - from) * i / (n - 1));
            bool good = true;
            if (step && bjt) // the base takes the current s: its voltage depends a little on the collector
                for (int k = 0; k < 4 && good; k++) {
                    good = b.engine->rest();
                    step->hold(b.engine->rest_volts(base) + s * base_ohms);
                }
            else if (step)
                step->hold(s);
            good = good && b.engine->rest();
            const AnalogEngine::Draw d = b.engine->draw(dut);
            const auto into = d.amperes.find(a);
            if (!good || into == d.amperes.end())
                continue;
            t.x.push_back(b.engine->rest_volts(a));
            t.y.push_back(into->second);
        }
        r.traces.push_back(std::move(t));
    }
    if (bjt && steps.size() > 1) { // the current gain in the middle of the sweep
        const Trace &t = r.traces[steps.size() / 2];
        if (!t.y.empty())
            r.marks.push_back("hFE " + si_text(t.y[t.y.size() / 2] / steps[steps.size() / 2], "") + " at " +
                              si_text(t.x[t.x.size() / 2], "V"));
    }
    return r;
}

std::uint64_t fnv(const std::string &s) {
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s)
        h = (h ^ c) * 1099511628211ull;
    return h;
}

} // namespace

std::string Plot::setting(const std::string &name) const {
    if (const auto it = settings.find(name); it != settings.end())
        return it->second;
    for (const PlotSetting &s : plot_settings(kind))
        if (s.name == name)
            return s.value;
    return {};
}

const std::vector<std::string> &plot_kinds() {
    static const std::vector<std::string> kinds = {"ac", "dc", "point", "curves"};
    return kinds;
}

const std::vector<PlotSetting> &plot_settings(const std::string &kind) {
    static const std::vector<PlotSetting> none;
    const auto it = all_settings().find(kind);
    return it == all_settings().end() ? none : it->second;
}

std::string circuit_key(const Netlist &net) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(fnv(net.circuit.dump())));
    return text;
}

Netlist plot_netlist(const Schematic &sheet, const std::map<std::string, Inside> &insides, const SymbolStore &store) {
    Netlist net = extract_netlist(sheet, store);
    flatten(net, insides, store);
    // The pins of an inner sheet lead nowhere: the sheet is analysed alone.
    Json::Object &parts = net.circuit["components"].items();
    std::erase_if(parts, [](const auto &c) { return is_pins(c.second.at("module").str()); });
    Json::Object &nets = net.circuit["nets"].items();
    for (auto &[name, members] : nets) {
        Json kept = Json::array();
        for (const Json &m : members.get<Json::Array>())
            if (parts.contains(m.str().substr(0, m.str().find('.'))))
                kept.push_back(m);
        members = std::move(kept);
    }
    std::erase_if(nets, [](const auto &n) { return n.second.empty(); });
    return net;
}

PlotResult compute_plot(const Plot &p, const Netlist &net, const std::filesystem::path &folder, const Library &lib) {
    PlotResult r;
    try {
        if (p.kind == "curves") {
            r = curves(p, net, folder, lib);
        } else {
            Bench b(net.circuit, net, folder, lib);
            if (p.kind == "ac")
                r = ac(p, b);
            else if (p.kind == "dc")
                r = dc(p, b);
            else if (p.kind == "point")
                r = point(p, b);
            else
                throw Failure("there is no kind of plot '" + p.kind + "'");
        }
    } catch (const std::exception &e) {
        r = {};
        r.error = e.what();
    }
    r.made_from = circuit_key(net);
    return r;
}

Json plot_json(const Plot &p) {
    const PlotResult &r = p.result;
    Json result = Json::object();
    auto put = [&](const char *key, const std::string &v) {
        if (!v.empty())
            result[key] = v;
    };
    put("made_from", r.made_from);
    put("error", r.error);
    put("x_unit", r.x_unit);
    put("y_unit", r.y_unit);
    put("right_unit", r.right_unit);
    if (r.log_x)
        result["log_x"] = true;
    auto numbers = [](const std::vector<double> &list) {
        Json a = Json::array();
        for (double v : list) {
            char text[32];
            std::snprintf(text, sizeof text, "%.5g", v);
            a.push_back(std::isfinite(v) ? Json(std::stod(text)) : Json());
        }
        return a;
    };
    for (const Trace &t : r.traces) {
        Json o = Json::object({{"name", t.name}, {"x", numbers(t.x)}, {"y", numbers(t.y)}});
        if (t.right)
            o["right"] = true;
        result["traces"].push_back(std::move(o));
    }
    for (const auto &[name, value] : r.rows)
        result["rows"].push_back(Json::array({name, value}));
    if (!r.marks.empty())
        result["marks"] = r.marks;
    Json o = Json::object({{"kind", p.kind}, {"at", Json::array({p.at.x, p.at.y})}, {"size", Json::array({p.width, p.height})}});
    if (!p.settings.empty())
        o["settings"] = p.settings;
    if (!r.made_from.empty())
        o["result"] = std::move(result);
    return o;
}

Plot plot_from_json(const Json &o) {
    Plot p;
    p.kind = o.at("kind").str();
    p.at = {o.at("at").at(0).get<int>(), o.at("at").at(1).get<int>()};
    if (o.contains("size"))
        p.width = o.at("size").at(0).get<int>(), p.height = o.at("size").at(1).get<int>();
    p.settings = o.value("settings", std::map<std::string, std::string>());
    if (!o.contains("result"))
        return p;
    const Json &j = o.at("result");
    PlotResult &r = p.result;
    r.made_from = j.value("made_from", "");
    r.error = j.value("error", "");
    r.x_unit = j.value("x_unit", "");
    r.y_unit = j.value("y_unit", "");
    r.right_unit = j.value("right_unit", "");
    r.log_x = j.value("log_x", false);
    auto numbers = [](const Json &a) {
        std::vector<double> v;
        for (const Json &x : a.get<Json::Array>())
            v.push_back(x.is_null() ? std::nan("") : x.get<double>());
        return v;
    };
    if (j.contains("traces"))
        for (const Json &t : j.at("traces").get<Json::Array>())
            r.traces.push_back({t.at("name").str(), numbers(t.at("x")), numbers(t.at("y")), t.value("right", false)});
    if (j.contains("rows"))
        for (const Json &row : j.at("rows").get<Json::Array>())
            r.rows.emplace_back(row.at(0).str(), row.at(1).str());
    r.marks = j.value("marks", std::vector<std::string>());
    return p;
}

std::string si_text(double value, const std::string &unit) {
    if (!std::isfinite(value))
        return "–";
    static const std::pair<double, const char *> kPrefixes[] = {{1e9, "G"}, {1e6, "M"}, {1e3, "k"}, {1, ""},
                                                                {1e-3, "m"}, {1e-6, "µ"}, {1e-9, "n"}, {1e-12, "p"}};
    double scale = 1;
    const char *prefix = "";
    const bool plain = unit == "dB" || unit == "°" || unit.empty();
    if (!plain && value != 0) {
        scale = 1e-12, prefix = "p"; // for anything smaller too
        for (const auto &[s, p] : kPrefixes)
            if (std::abs(value) >= s * 0.9995) {
                scale = s, prefix = p;
                break;
            }
    }
    const double v = value / scale;
    char text[32];
    const double a = std::abs(v);
    std::snprintf(text, sizeof text, a >= 99.95 ? "%.0f" : a >= 9.995 ? "%.1f" : "%.2f", v);
    std::string out = text;
    if (out.starts_with('-'))
        out = std::stod(out) == 0 ? out.substr(1) : "−" + out.substr(1);
    if (!unit.empty() || *prefix)
        out += std::string(" ") + prefix + unit;
    return out;
}

} // namespace theseus
