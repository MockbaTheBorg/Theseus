// Analog devices that modules are made of. SPDX-License-Identifier: AGPL-3.0-or-later
//
// They are generic: part numbers and datasheet values belong to the modules.
#pragma once

#include <functional>
#include <map>
#include <string>

#include "analog.h"
#include "function.h"

namespace theseus::analog {

// Power in a part, averaged the way its temperature follows it.
struct Heat {
    double limit = INFINITY, average = 0;
    bool add(double watts, double dt) { // true: too hot
        average += (watts - average) * -std::expm1(-dt / 0.05);
        return average > limit * 1.02;
    }
};

class Resistor : public Device {
  public:
    Resistor(Terminal a, Terminal b, double ohms, double watts = INFINITY);
    std::vector<Terminal *> terminals() override { return {&a, &b}; }
    bool is_simple() const override { return true; }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal a, b;
    double ohms;
    Heat heat;
};

// The output of a digital chip, or any other source with an inner resistance.
class Driver : public Device {
  public:
    Driver(Terminal pin, Terminal low, Terminal high) : pin(pin), low(low), high(high) {}
    std::vector<Terminal *> terminals() override { return {&pin, &low, &high}; }
    bool is_simple() const override { return true; }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    enum State : std::uint8_t { Off, Low, High, WeakLow, WeakHigh, Between };
    Terminal pin, low, high;
    State state = Off;
    double low_volts = 0.1, low_ohms = 30; // above `low`
    double high_drop = 0, high_ohms = 50;  // below `high`
    double max_low = INFINITY, max_high = INFINITY; // amperes
    double stands = INFINITY;                       // volts
    double supply_exponent = 0;            // CMOS gets stronger with its supply voltage; ohms are for 5 V

  private:
    double amperes(const Island &, double &g) const;
    double over_ = 0; // seconds
    mutable double known_ratio_ = 1, known_exponent_ = 0, known_better_ = 1; // the last power that amperes() took
};

class Capacitor : public Device {
  public:
    Capacitor(Terminal a, Terminal b, double farads, bool polar) : a(a), b(b), farads(farads), polar(polar) {}
    std::vector<Terminal *> terminals() override { return {&a, &b}; }
    void setup(Island &i) override { i.add_reactance(q_); }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal a, b;
    double farads;
    bool polar;
    double max_volts = INFINITY;

  private:
    Reactance q_;
};

class Inductor : public Device {
  public:
    Inductor(Terminal a, Terminal b, double henries, double ohms) : a(a), b(b), henries(henries), ohms(ohms) {
        flux_.flux = true;
    }
    std::vector<Terminal *> terminals() override { return {&a, &b}; }
    void setup(Island &i) override { i.add_reactance(flux_); }
    void load(Island &) override;
    bool admittance(std::complex<double> s, std::complex<double> &y) const override;
    Terminal a, b;
    double henries, ohms;

  private:
    Reactance flux_;
    double amperes_ = 0;
    double loss_henries_ = 0, loss_ = 0; // the loss of the core, for these henries
};

// Inductance, capacitance and resistance in series, for resonances so sharp that a node between them would
// spoil them: the tiny conductance that the solver gives every node is already too much.
class Resonance : public Device {
  public:
    Resonance(Terminal a, Terminal b, double henries, double farads, double ohms, double longest)
        : a(a), b(b), henries(henries), farads(farads), ohms(ohms), longest(longest) {
        flux_.flux = true;
        flux_.tolerance = charge_.tolerance = 100; // the step is chosen here
    }
    std::vector<Terminal *> terminals() override { return {&a, &b}; }
    void setup(Island &i) override {
        i.add_reactance(flux_);
        i.add_reactance(charge_);
    }
    void load(Island &) override;
    double max_step(double) const override { return longest; }
    bool admittance(std::complex<double> s, std::complex<double> &y) const override {
        y = 1.0 / (ohms + s * henries + 1.0 / (s * farads));
        return true;
    }
    Terminal a, b;
    double henries, farads, ohms, longest;

  private:
    Reactance flux_, charge_;
};

// The small capacitances inside of parts shape edges only, so they need less accuracy.
struct Parasitic : Reactance {
    Parasitic() { tolerance = 5; }
};

// Shockley's equation, with the limits that keep Newton's method away from huge exponents.
struct Junction {
    double is = 1e-14, n = 1;
    double last = 0; // voltage used in the previous round
    double limit(Island &, double v);
    double known_is = 0, known_n = 0, critical = 0; // the critical voltage of limit(), for these is and n
    static double exp(double x, double &slope, double most = 80); // a straight line above `most`
};

// What the input of a digital chip does to its net: a few picofarads, and the current of a TTL input,
// which flows out of it below `volts`.
class InputLoad : public Device {
  public:
    InputLoad(Terminal pin, Terminal low, double volts, double ohms) : pin(pin), low(low), volts(volts), ohms(ohms) {}
    std::vector<Terminal *> terminals() override { return {&pin, &low}; }
    bool linear() const override { return ohms <= 0; }
    bool is_simple() const override { return true; }
    void forget_parasitics() override { quiet_ = true; }
    void setup(Island &i) override {
        if (!quiet_)
            i.add_reactance(q_);
    }
    void load(Island &) override;
    Terminal pin, low;
    double volts, ohms; // 0: no current

  private:
    Parasitic q_;
    bool quiet_ = false;
};

// The protection diodes of a CMOS input to both supply pins.
class Clamps : public Device {
  public:
    Clamps(Terminal pin, Terminal low, Terminal high) : pin(pin), low(low), high(high) {}
    std::vector<Terminal *> terminals() override { return {&pin, &low, &high}; }
    bool linear() const override { return false; }
    bool is_simple() const override { return true; }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal pin, low, high;

  private:
    double over_ = 0; // seconds
};

class Diode : public Device {
  public:
    struct Model {
        double is = 2.5e-9, n = 1.75, rs = 0.6, cj = 4e-12, tt = 6e-9;
        double breakdown = 0;  // volts, 0: none
        double max_amperes = INFINITY, watts = INFINITY;
        bool light = false;
    };
    Diode(Terminal anode, Terminal cathode, const Model &m);
    std::vector<Terminal *> terminals() override { return {&a, &k, &inner}; }
    int internal_nodes() const override { return 1; }
    void set_internal(int n) override { inner = {n, &kZero}; }
    bool linear() const override { return false; }
    bool is_simple() const override { return true; }
    void forget_parasitics() override { quiet_ = true; }
    void setup(Island &i) override {
        if (!quiet_)
            i.add_reactance(q_);
    }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal a, k, inner;
    Model m;
    double amperes = 0;
    double charge = 0; // that has flowed since somebody last set this to 0, forward only

  private:
    Junction j_;
    Parasitic q_;
    Heat heat_, current_;
    bool quiet_ = false;
};

class Bjt : public Device {
  public:
    struct Model {
        double is = 1e-14, bf = 200, br = 4, vaf = 100, ikf = 0.1, ise = 0, ne = 1.5;
        double cje = 8e-12, cjc = 4e-12, tf = 4e-10, tr = 5e-8, breakdown = 6;
        double max_amperes = INFINITY, watts = INFINITY;
    };
    Bjt(Terminal c, Terminal b, Terminal e, bool pnp, const Model &m)
        : c(c), b(b), e(e), sign(pnp ? -1 : 1), m(m) { heat_.limit = m.watts; current_.limit = m.max_amperes; }
    std::vector<Terminal *> terminals() override { return {&c, &b, &e}; }
    bool linear() const override { return false; }
    bool is_switch() const override { return true; }
    void forget_parasitics() override { quiet_ = true; }
    void setup(Island &i) override {
        if (quiet_)
            return;
        i.add_reactance(qbe_);
        i.add_reactance(qbc_);
    }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal c, b, e;
    double sign;
    Model m;
    double ic = 0, ib = 0;

  private:
    Junction be_, bc_, zener_{1e-4, 2};
    double most_is_ = 0, most_ = 0; // ube / kVt beyond which it is a resistance, for this is
    Parasitic qbe_, qbc_;
    Heat heat_, current_;
    bool quiet_ = false;
};

class Mosfet : public Device {
  public:
    struct Model {
        double vto = 2, kp = 0.1, lambda = 0.01, cgs = 40e-12, cgd = 8e-12, is = 1e-13;
        double max_amperes = INFINITY, watts = INFINITY, max_gate = INFINITY;
    };
    Mosfet(Terminal d, Terminal g, Terminal s, bool p, const Model &m) : d(d), g(g), s(s), sign(p ? -1 : 1), m(m) {
        body_.is = m.is;
        heat_.limit = m.watts;
        current_.limit = m.max_amperes;
    }
    std::vector<Terminal *> terminals() override { return {&d, &g, &s}; }
    bool linear() const override { return false; }
    void setup(Island &i) override {
        i.add_reactance(qgs_);
        i.add_reactance(qgd_);
    }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal d, g, s;
    double sign;
    Model m;
    double id = 0;

  private:
    double vgs_ = 0, vds_ = 0;
    Junction body_;
    Parasitic qgs_, qgd_;
    Heat heat_, current_;
};

// Unijunction transistor: the emitter current fills the bar below the emitter with carriers, which
// lowers its resistance.
class Ujt : public Device {
  public:
    struct Model {
        double rbb = 7000, eta = 0.65;            // interbase resistance and standoff ratio
        double is = 1e-12, n = 1.6, rs = 35;      // emitter junction
        double modulation = 1.2, transit = 1e-6; // siemens per ampere, seconds
        double max_amperes = INFINITY;
    };
    Ujt(Terminal e, Terminal b1, Terminal b2, const Model &m) : e(e), b1(b1), b2(b2), m(m) {
        j_.is = m.is;
        j_.n = m.n;
    }
    std::vector<Terminal *> terminals() override { return {&e, &b1, &b2, &bar, &inner, &carriers}; }
    int internal_nodes() const override { return 3; }
    void set_internal(int n) override {
        bar = {n, &kZero};
        inner = {n + 1, &kZero};
        carriers = {n + 2, &kZero};
    }
    bool linear() const override { return false; }
    void setup(Island &i) override {
        i.add_reactance(q_);
        i.add_reactance(cj_);
    }
    void load(Island &) override;
    Terminal e, b1, b2, bar, inner, carriers;
    Model m;

  private:
    Junction j_;
    Reactance q_;
    Parasitic cj_;
};

// One dominant pole, limited slew rate, output current and output voltage.
class OpAmp : public Device {
  public:
    struct Model {
        double gain = 2e5, bandwidth = 1e6, slew = 0.5e6;
        double low_swing = 1.5, high_swing = 1.5; // the output stays this far from the supplies
        double ohms = 75, max_amperes = 25e-3;
        double offset = 0, bias = 80e-9, input_ohms = 2e6, supply = 1.7e-3;
        double low_input = 2, high_input = 2; // inputs must stay this far inside the supplies
        double least = 2;                     // volts of supply that it needs
    };
    OpAmp(Terminal plus, Terminal minus, Terminal out, Terminal high, Terminal low, const Model &m)
        : plus(plus), minus(minus), out(out), high(high), low(low), m(m) {}
    std::vector<Terminal *> terminals() override { return {&plus, &minus, &out, &high, &low, &stage}; }
    int internal_nodes() const override { return 1; }
    void set_internal(int n) override { stage = {n, &kZero}; }
    bool linear() const override { return false; }
    void setup(Island &i) override { i.add_reactance(q_); }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal plus, minus, out, high, low, stage;
    Model m;

  private:
    Reactance q_;
    double outside_ = 0; // how long the inputs have been out of range
};

// Sinks current while `minus` is above `plus`. A push-pull output also delivers current while it is not.
class Comparator : public Device {
  public:
    struct Model {
        double offset = 0, bias = 25e-9, response = 1.3e-6;
        double max_amperes = 16e-3, ohms = 60; // of the output when it is on
        double supply = 0.2e-3;
        double high_input = 1.5; // the inputs may reach the lower supply but not the upper one
        double high_ohms = 0;    // of a push-pull output, 0: open collector
    };
    Comparator(Terminal plus, Terminal minus, Terminal out, Terminal high, Terminal low, const Model &m)
        : plus(plus), minus(minus), out(out), high(high), low(low), m(m) {}
    std::vector<Terminal *> terminals() override { return {&plus, &minus, &out, &high, &low, &stage}; }
    int internal_nodes() const override { return 1; }
    void set_internal(int n) override { stage = {n, &kZero}; }
    bool linear() const override { return false; }
    void setup(Island &i) override { i.add_reactance(q_); }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal plus, minus, out, high, low, stage;
    Model m;

  private:
    Reactance q_;
    double outside_ = 0;
};

// For currents that saturate above and end at zero: the way down is taken in small steps, because
// beyond zero no slope leads back.
struct Slow {
    double last = 0;
    double limit(Island &, double v);
};

// Series regulator between `in` and `out`, which keeps `volts` between `out` and `common`.
class Regulator : public Device {
  public:
    struct Model {
        double volts = 5, dropout = 1.7, ohms = 0.02, max_amperes = 1.5;
        double common_amperes = 5e-3; // that leave through `common`
        bool negative = false;
        double watts = INFINITY, max_input = 35;
        double inner_amperes = 5e-4; // that its own voltage divider takes from the output
        double efficiency = 0; // of a converter, which takes less current than it gives. 0: a series regulator
        bool limits = false;   // limiting the current is its job, as in a bench supply, and no fault
    };
    Regulator(Terminal in, Terminal out, Terminal common, const Model &m) : in(in), out(out), common(common), m(m) {
        heat_.limit = m.watts;
    }
    std::vector<Terminal *> terminals() override { return {&in, &out, &common, &stage}; }
    int internal_nodes() const override { return 1; }
    void set_internal(int n) override { stage = {n, &kZero}; }
    bool linear() const override { return false; }
    void setup(Island &i) override { i.add_reactance(q_), i.add_reactance(q_out_); }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal in, out, common, stage;
    Model m;
    double amperes = 0;
    double coulombs = 0, volt_seconds = 0, seconds = 0; // summed up, for meters

  private:
    Reactance q_, q_out_;
    Heat heat_;
    double low_ = 0; // how long the output has been too low
    Slow left_, input_; // the voltage left over, and between input and common
    double taken_ = 1;  // the part of the output current that comes out of the input
};

// Carries current from `cathode` to `anode` as soon as `reference` is more than `volts` above `anode`.
class Shunt : public Device {
  public:
    struct Model {
        double volts = 2.495, siemens = 5, delay = 180e-6; // together they give the unity-gain frequency
        double saturation = 1.8, bias = 2e-6, max_amperes = 0.1, max_volts = 36, watts = INFINITY;
    };
    Shunt(Terminal cathode, Terminal anode, Terminal reference, const Model &m)
        : k(cathode), a(anode), r(reference), m(m) { heat_.limit = m.watts; }
    std::vector<Terminal *> terminals() override { return {&k, &a, &r, &stage}; }
    int internal_nodes() const override { return 1; }
    void set_internal(int n) override { stage = {n, &kZero}; }
    bool linear() const override { return false; }
    void setup(Island &i) override { i.add_reactance(q_); }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Terminal k, a, r, stage;
    Model m;
    double amperes = 0;

  private:
    Reactance q_;
    Heat heat_;
    double over_ = 0;
};

// Lets the same current flow from `a` to `b` as long as there is some voltage for it.
class CurrentSource : public Device {
  public:
    CurrentSource(Terminal a, Terminal b, double amperes, double needs) : a(a), b(b), amperes(amperes), needs(needs) {}
    std::vector<Terminal *> terminals() override { return {&a, &b}; }
    bool linear() const override { return false; }
    void load(Island &) override;
    Terminal a, b;
    double amperes, needs;

  private:
    Slow v_;
};

struct Contact { // what a digital pin opens and closes
    bool closed = false;
};

class Switch : public Device, public Contact {
  public:
    Switch(Terminal a, Terminal b, double on, double off = 1e10) : a(a), b(b), on_ohms(on), off_ohms(off) {}
    std::vector<Terminal *> terminals() override { return {&a, &b}; }
    bool is_simple() const override { return true; }
    void load(Island &i) override {
        const double g = 1 / std::max(closed ? on_ohms : off_ohms, 1e-3);
        i.branch(a, b, g * i.v(a, b), g);
    }
    void elapse(Island &i, double dt) override {
        // A capacitor that is emptied is not meant, so it has to last.
        const bool much = closed && std::abs(i.v(a, b)) > kMostAmperes * std::max(on_ohms, 1e-3);
        lasted_ = much ? lasted_ + dt : 0;
        if (lasted_ > 1e-3)
            complain("short-circuit", "more than 10 A flows through the closed contact, which is a short circuit");
        over_ = closed && std::abs(i.v(a, b)) > max_amperes * std::max(on_ohms, 1e-3) ? over_ + dt : 0;
        if (over_ > 1e-3)
            complain("overcurrent", "has to carry more current than it is made for");
    }
    static constexpr double kMostAmperes = 10;
    Terminal a, b;
    double on_ohms, off_ohms, max_amperes = INFINITY;

  private:
    double lasted_ = 0, over_ = 0;
};

// Keeps `ref` some volts above `common`, and repeats the current that this takes at its outputs. The voltage may
// follow another one, less a drop.
class Mirror : public Device {
  public:
    struct Out {
        Terminal from, to; // the copy flows from one to the other
        double ratio = 1, needs = 0.2, drop = 0;
        Contact contact;
        Slow across;
    };
    Mirror(Terminal ref, Terminal common, double volts, double ohms)
        : ref(ref), common(common), follow(common), by(common), volts(volts), ohms(ohms) {}
    std::vector<Terminal *> terminals() override;
    std::vector<std::vector<Terminal *>> paths() override;
    bool linear() const override { return false; }
    void load(Island &) override;
    Terminal ref, common;
    Terminal follow; // volts above this one, which may be `common` itself
    Terminal by;     // a voltage that makes the copies smaller: full above `by_full`, none below `by_none`
    double volts, ohms, by_none = 0, by_full = 0;
    std::vector<std::unique_ptr<Out>> outs;
};

// Repeats a voltage at another place, without any connection between the two.
class Transfer : public Device {
  public:
    Transfer(Terminal a, Terminal b, Terminal plus, Terminal minus, double gain, double volts, double ohms)
        : a(a), b(b), plus(plus), minus(minus), gain(gain), volts(volts), ohms(ohms) {}
    std::vector<Terminal *> terminals() override { return {&a, &b, &plus, &minus}; }
    std::vector<std::vector<Terminal *>> paths() override { return {{&a, &b}, {&plus, &minus}}; }
    void load(Island &i) override {
        const double g = 1 / ohms, by = g * gain;
        i.branch(plus, minus, g * (i.v(plus, minus) - gain * i.v(a, b) - volts), g);
        i.slope(plus, a, -by);
        i.slope(plus, b, by);
        i.slope(minus, a, by);
        i.slope(minus, b, -by);
    }
    Terminal a, b, plus, minus;
    double gain, volts, ohms;
};

// Light passes from a diode to a transistor.
class Optocoupler : public Device {
  public:
    Optocoupler(Terminal anode, Terminal cathode, Terminal c, Terminal e, const Diode::Model &m, double ratio, double delay)
        : lamp(anode, cathode, m), c(c), e(e), ratio(ratio), delay(delay) {}
    std::vector<Terminal *> terminals() override { return {&lamp.a, &lamp.k, &lamp.inner, &c, &e, &light}; }
    std::vector<std::vector<Terminal *>> paths() override { return {{&lamp.a, &lamp.k, &lamp.inner}, {&c, &e}}; }
    int internal_nodes() const override { return 2; }
    void set_internal(int n) override {
        lamp.set_internal(n);
        light = {n + 1, &kZero};
    }
    bool linear() const override { return false; }
    void setup(Island &i) override {
        lamp.setup(i);
        i.add_reactance(q_);
    }
    void load(Island &) override;
    void elapse(Island &, double dt) override;
    Diode lamp;
    Terminal c, e, light;
    double ratio, delay;
    double shift = 0; // volts by which the output may go below zero. A photodiode gives current even then

  private:
    Reactance q_;
};

class Generator : public Device {
  public:
    enum Shape { Sine, Square, Triangle };
    Generator(Terminal plus, Terminal minus, Shape shape, double hertz, double amplitude, double offset, double ohms)
        : plus(plus), minus(minus), shape(shape), hertz(hertz), amplitude(amplitude), offset(offset), ohms(ohms) {}
    std::vector<Terminal *> terminals() override { return {&plus, &minus}; }
    bool is_simple() const override { return true; }
    void load(Island &) override;
    double next_corner(double time) const override;
    double max_step(double) const override { return shape == Square ? 0.5 / hertz : 1 / (hertz * 60); }
    double held() const override { return std::isnan(held_) ? offset : held_; }
    void hold(double volts) override { held_ = volts; }
    double volts(double time) const;
    Terminal plus, minus;
    Shape shape;
    double hertz, amplitude, offset, ohms;

  private:
    double held_ = NAN;
};

// An output of a function generator, or its sync output. Each has the whole function, because it may be in a
// circuit of its own. The contact is the trigger input.
class FunctionOutput : public Device, public Contact {
  public:
    FunctionOutput(Terminal plus, Terminal minus) : plus(plus), minus(minus) {}
    std::vector<Terminal *> terminals() override { return {&plus, &minus}; }
    bool is_simple() const override { return true; }
    void load(Island &) override;
    double next_corner(double time) const override;
    double max_step(double time) const override;
    void align(double time) {
        for (Function &f : functions)
            f.align(time);
    }
    double held() const override;
    void hold(double volts) override { held_ = volts; }
    Terminal plus, minus;
    Function functions[2]; // of both channels
    int channel = 0;       // -1: none
    bool sync = false;

  private:
    double held_ = NAN;
};

// Measures the voltage between two points, or the current through itself.
class Meter : public Device {
  public:
    Meter(Terminal a, Terminal b, double ohms) : a(a), b(b), ohms(ohms) {}
    std::vector<Terminal *> terminals() override { return {&a, &b}; }
    bool is_simple() const override { return true; }
    void load(Island &i) override { i.branch(a, b, i.v(a, b) / ohms, 1 / ohms); }
    void elapse(Island &, double dt) override;
    Terminal a, b;
    double ohms;
    double sum = 0, squares = 0, seconds = 0, now = 0; // of the voltage, until somebody resets them
};

} // namespace theseus::analog
