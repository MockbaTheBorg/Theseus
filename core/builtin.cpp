// Primitives and table-driven gates. SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdexcept>

#include "circuit.h"

namespace theseus {

namespace {

Level weak(Level l) { return is_valid(l) || is_settling(l) ? level(is_high(l)) : Level::Z; }

// A resistor or a closed button between two nets that both have drivers, or a button between two signals: each
// side follows the other drivers of the other side, as strongly as they drive while nothing strong drives its own
// side, so that it beats pull-ups, and weakly while something does. This is how a chip overrides what a CPU puts
// on its memory through resistors, and how a key joins two lines of a matrix.
class Joint : public Module {
  public:
    explicit Joint(bool joined) : joined_(joined) {}
    void start() override { listen(); }
    void on_change() override {
        if (!joined_) {
            drive(0, Level::Z, 0);
            drive(1, Level::Z, 0);
            return;
        }
        // A side that only took on the level that this joint drives strongly: nothing else has changed. A level
        // given weakly may come from another driver as well.
        if (const int side = changed(0) ? 0 : 1; changed(0) != changed(1) && strong_[side] && in(side) == given_[side])
            return;
        Strength s0, s1;
        const Level l0 = others(0, s0), l1 = others(1, s1);
        pass(0, l1, s1, s0);
        pass(1, l0, s0, s1);
    }

  protected:
    // Only a joint that joins has anything to follow.
    void listen() {
        sensitive(0, 2, joined_ ? Edge::Both : Edge::None);
        on_change();
    }
    bool joined_;

  private:
    // Gives pin `to` the level that the far side has, driven with `far` strength, while `near` drives it.
    void pass(int to, Level l, Strength far, Strength near) {
        strong_[to] = far != Strength::Weak && near == Strength::Weak && l != Level::Z;
        given_[to] = strong_[to] ? l : weak(l);
        drive(to, given_[to], 0, strong_[to] ? Strength::Strong : Strength::Weak);
    }
    Level given_[2] = {Level::X, Level::X};
    bool strong_[2] = {};
};

// A resistor as a digital circuit sees it: pin 0 weakly follows the net at pin 1, which is a supply
// or a signal.
class Resistor : public Module {
  public:
    explicit Resistor(const Params &) {}
    void start() override { sensitive(1); }
    void on_change() override { drive(0, weak(in(1)), 0, Strength::Weak); }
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

// A button between two signals.
class Key : public Joint {
  public:
    explicit Key(const Params &p) : Joint(p.flag("closed", false)) {}
    void on_input(std::string_view, std::span<const std::uint8_t> b) override {
        if (b.empty())
            return;
        joined_ = b[0];
        listen();
    }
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
    const bool both = p.flag("both ways", false);
    if (name == "resistor")
        return both ? std::make_unique<Joint>(true) : std::unique_ptr<Module>(std::make_unique<Resistor>(p));
    if (name == "button")
        return both ? std::make_unique<Key>(p) : std::unique_ptr<Module>(std::make_unique<Button>(p));
    throw std::runtime_error("unknown primitive '" + name + "'");
}

} // namespace theseus
