// Primitives and table-driven gates. SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdexcept>

#include "circuit.h"

namespace theseus {

namespace {

// A resistor as a digital circuit sees it: pin 0 weakly follows the net at pin 1, which is a supply
// or a signal.
class Resistor : public Module {
  public:
    explicit Resistor(const Params &) {}
    void start() override { sensitive(1); }
    void on_change() override {
        const Level l = in(1);
        drive(0, is_valid(l) ? l : is_settling(l) ? level(is_high(l)) : Level::Z, 0, Strength::Weak);
    }
};

// A button between pin 0 and a supply at pin 1. Input channel "press": 1 closes, 0 opens.
class Button : public Module {
  public:
    explicit Button(const Params &p) : closed_(p.flag("closed", false)) {}
    void start() override {
        sensitive(1);
        on_change();
    }
    void on_change() override {
        if (closed_)
            drive(0, in(1), 0);
    }
    void on_input(std::string_view, std::span<const std::uint8_t> b) override {
        if (b.empty())
            return;
        closed_ = b[0];
        drive(0, closed_ ? in(1) : Level::Z, 0);
    }

  private:
    bool closed_;
};

class Clock : public Module, public Primitive {
  public:
    explicit Clock(const Params &p) {
        double hz = p.num("frequency", 1e6), duty = p.num("duty", 0.5);
        if (!(hz > 0 && hz <= 1e11) || !(duty > 0 && duty < 1))
            throw std::runtime_error("clock: frequency or duty out of range");
        clock_.period = static_cast<double>(kSec) / hz;
        clock_.high = clock_.period * duty;
    }
    void start() override {}
    std::vector<Primitive::Clock> clocks() const override { return {clock_}; }

  private:
    Primitive::Clock clock_{};
};

// Combinational chips described by a list of gates in module.json.
class Gates : public Module, public Primitive {
  public:
    explicit Gates(const ModuleInfo &m) {
        auto pin = [&](const theseus::Json &name) {
            int i = m.find_pin(name);
            if (i < 0)
                throw std::runtime_error(m.name + ": gate uses unknown pin '" + name.get<std::string>() + "'");
            return i;
        };
        auto delay = [&](const char *key) {
            const auto &d = m.behavior.at(key);
            return Delay{d.at(0), d.at(1), d.at(2)};
        };
        Gate common{};
        common.rise = delay("tplh");
        common.fall = delay("tphl");
        if (m.behavior.contains("ten")) {
            common.on = delay("ten");
            common.off = delay("tdis");
        }
        common.floating_high = m.behavior.value("floating", "x") == std::string("high");
        for (const auto &g : m.behavior.at("gates")) {
            Gate o = common;
            std::string op = g.at("op");
            o.invert = op == "not" || op == "nand" || op == "nor" || op == "xnor";
            if (op == "and" || op == "nand")
                o.kind = Gate::And;
            else if (op == "or" || op == "nor")
                o.kind = Gate::Or;
            else if (op == "xor" || op == "xnor" || op == "buf" || op == "not")
                o.kind = Gate::Xor;
            else
                throw std::runtime_error(m.name + ": unknown gate '" + op + "'");
            for (const std::string i : g.at("in"))
                i.starts_with('!') ? o.in_low.push_back(pin(i.substr(1))) : o.in.push_back(pin(i));
            const std::size_t inputs = o.in.size() + o.in_low.size();
            if (!inputs || inputs > 64 || ((op == "buf" || op == "not") && (o.in.size() != 1 || inputs != 1)))
                throw std::runtime_error(m.name + ": wrong number of inputs for '" + op + "'");
            o.out = pin(g.at("out"));
            for (const auto &e : g.value("enable", theseus::Json::array()))
                o.enable.push_back({pin(e.at(0)), e.at(1).get<int>() != 0});
            if (o.enable.size() > 64)
                throw std::runtime_error(m.name + ": too many enables");
            o.open_collector = g.value("open_collector", false);
            gates_.push_back(std::move(o));
        }
    }
    void start() override {}
    std::vector<Gate> gates() const override { return gates_; }

  private:
    std::vector<Gate> gates_;
};

} // namespace

std::unique_ptr<Module> make_gates(const ModuleInfo &m) { return std::make_unique<Gates>(m); }

std::unique_ptr<Module> make_primitive(const std::string &name, const Params &p) {
    if (name == "clock" || name == "crystal")
        return std::make_unique<Clock>(p);
    if (name == "resistor")
        return std::make_unique<Resistor>(p);
    if (name == "button")
        return std::make_unique<Button>(p);
    throw std::runtime_error("unknown primitive '" + name + "'");
}

} // namespace theseus
