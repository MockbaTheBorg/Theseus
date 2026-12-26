// Solver for analog circuits. SPDX-License-Identifier: AGPL-3.0-or-later
//
// An Island is a set of nodes joined by devices. It is solved by nodal analysis: every device adds
// the currents that leave its nodes and their derivatives, and Newton's method finds the voltages
// for which the currents of each node add up to nothing. Time moves in steps of the TR-BDF2 method,
// whose length follows from the error that it estimates.
//
// A linear island whose capacitors all hang on one node, and which has no source that changes by
// itself, needs none of that: every voltage moves along the same exponential, from where it is
// towards where it would end. One step then goes straight to the moment at which a detector switches.
//
// For plots on the sheet an island can also be solved at rest, and linearized around that state for its
// response to small signals; see Island::rest() and Island::linearize().
//
// This file knows nothing about digital simulation; see analog_engine.h for that.
#pragma once

#include <cmath>
#include <complex>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace theseus::analog {

inline constexpr double kVt = 0.025852; // thermal voltage at 300 K
extern const double kZero;

// Where a device is connected: a node, or a supply whose voltage is known, or a supply whose voltage
// is known only from such a node.
struct Terminal {
    int node = -1;                 // -1: the reference, 0 V
    const double *offset = &kZero; // added to the voltage of the node
};

class Island;

// What a device stores about a capacitor or inductor between steps.
struct Reactance {
    double q0 = 0, i0 = 0; // charge and current when the step began
    double q1 = 0, i1 = 0; // after its first stage
    double q = 0, i = 0;   // now
    double slope = 0;      // capacitance, or 1 / inductance
    double tolerance = 1;  // scales the error that is allowed
    bool flux = false;     // an inductor: q is its flux and i its voltage
};

class Device {
  public:
    virtual ~Device() = default;
    virtual std::vector<Terminal *> terminals() = 0; // internal nodes too
    // Groups of terminals between which current can flow. By default all of them.
    virtual std::vector<std::vector<Terminal *>> paths() { return {terminals()}; }
    virtual int internal_nodes() const { return 0; }
    virtual void set_internal(int first) { (void)first; } // their numbers
    virtual bool linear() const { return true; }
    // Whether it can do without its small inner capacitances when all its neighbours are simple too.
    virtual bool is_simple() const { return false; }
    // A bipolar transistor: it can do without them when its neighbours are simple or such transistors, so that
    // nothing in the island stores energy on purpose.
    virtual bool is_switch() const { return false; }
    virtual void forget_parasitics() {}
    virtual void setup(Island &) {} // register reactances
    virtual void load(Island &) = 0;
    // `dt` seconds have passed with the voltages that the island has now.
    virtual void elapse(Island &, double dt) { (void)dt; }
    // For sources that change by themselves: when the next corner comes, and how long a step may be.
    virtual double next_corner(double time) const { (void)time; return INFINITY; }
    virtual double max_step(double time) const { (void)time; return INFINITY; }

    // ---- for analyses at rest
    // A source: the voltage that it holds at rest. NaN: it is no source.
    virtual double held() const { return NAN; }
    virtual void hold(double volts) { (void)volts; }
    // The admittance from its first terminal to its second at the complex frequency s, for a device whose
    // derivatives are not those of Island::charge() alone: an inductor, whose flux depends on the step
    // differently. False: Island::linearize() finds it from load().
    virtual bool admittance(std::complex<double> s, std::complex<double> &y) const {
        (void)s, (void)y;
        return false;
    }

    const char *trouble = nullptr, *trouble_text = nullptr; // set by elapse(), read by the owner

  protected:
    void complain(const char *code, const char *text) {
        trouble = code;
        trouble_text = text;
    }
};

// Reports when a voltage crosses a level: v(a) against v(low) + volts + fraction * (v(high) - v(low)).
struct Detector {
    Terminal a, low, high;
    double volts = 0, fraction = 0;
    double hysteresis = 0.02; // to each side, in volts
    double wide = 0;          // and as a part of v(high) - v(low)
    bool fine = true;         // steps end exactly at a crossing
    bool state = false;
    int tag = 0; // for the owner
    double excess(const Island &, const std::vector<double> &x) const; // above the level that matters now
};

class Island {
  public:
    // ---- building
    int nodes = 0;
    std::vector<Device *> devices;
    std::vector<Detector *> detectors;
    void prepare();

    // ---- for devices, inside load()
    double v(const Terminal &t) const { return (t.node < 0 ? 0 : x[t.node]) + *t.offset; }
    double v(const Terminal &a, const Terminal &b) const { return v(a) - v(b); }
    void current(const Terminal &t, double i) { // leaves the node
        if (t.node >= 0)
            f_[t.node] += i;
        if (recording_) [[unlikely]]
            recording_->emplace_back(&t, i);
    }
    void slope(const Terminal &t, const Terminal &by, double g) {
        if (t.node >= 0 && by.node >= 0) {
            const int at = t.node * nodes + by.node;
            jacobian_[at] += g;
            if (!used_[at]) [[unlikely]]
                used_[at] = 1, order_.clear();
        }
    }
    void conductance(const Terminal &a, const Terminal &b, double g) {
        slope(a, a, g);
        slope(b, b, g);
        slope(a, b, -g);
        slope(b, a, -g);
    }
    // Current i from a to b, which grows by g per volt between them.
    void branch(const Terminal &a, const Terminal &b, double i, double g) {
        current(a, i);
        current(b, -i);
        conductance(a, b, g);
    }
    void add_reactance(Reactance &r) { reactances_.push_back(&r); }
    // The current into a capacitor that holds charge q, where dq/dv is c. Returns di/dv in `g`.
    double charge(Reactance &r, double q, double c, double &g) const;
    // The flux of an inductor with voltage v across it. Returns d(flux)/dv in `g`.
    double flux(Reactance &r, double v, double &g) const;
    void unsettled() { again_ = true; } // a device has limited its voltage: iterate once more
    double time = 0;                    // seconds, of the stage being solved

    // ---- running. Voltages `x` belong to the end of the step that was computed last.
    std::vector<double> x;
    bool is_static() const { return reactances_.empty() && !moves_; }
    // The sources have jumped: finds the voltages right after it. Time does not move.
    bool restart();
    // Computes a step from the last committed state, of at most `limit` seconds, and returns its length.
    // It ends early where a detector crosses its level.
    double step(double limit);
    // The same without choosing the length, for going back inside a step that is not committed yet.
    void step_exactly(double h);
    void commit(); // the step has happened
    bool at_corner() const { return corner_; } // a source jumps there: restart() after commit()
    void pass(double time); // for a static circuit: nothing happened until then
    double committed_time() const { return t0_; }
    void set_time(double t) { t0_ = time = t; }
    // At a moment inside the step.
    double at(const Terminal &t, double fraction) const;
    std::vector<Detector *> crossed; // by the step, or by restart()

    std::uint64_t iterations = 0, steps = 0, rejected = 0, failures = 0;

    // ---- analyses. Afterwards the island cannot run on.
    bool at_rest = false; // sources give the voltages that they hold, see Device::held()
    // The voltages at which nothing changes any more: capacitors open, inductors closed, sources held.
    // Starts from the voltages that it has, so that a sweep follows its curve.
    bool rest();
    // The small-signal model around the voltages that it has, for a source that is one of its devices.
    void linearize(Device &source);
    // The change of each node for 1 V more at the source, at a frequency.
    std::vector<std::complex<double>> respond(double hertz) const;
    // The current that each terminal of a device takes from its node now, for the voltages that it has.
    std::vector<std::pair<const Terminal *, double>> currents(Device &);

  private:
    enum Phase { Static, Start, First, Second };
    // `most` limits how far a voltage moves in one round, for circuits that are hard to solve.
    bool newton(int limit, double gmin, double most = INFINITY);
    bool solve(); // newton() with fallbacks
    bool attempt(double h);
    void endure(double h); // gets over a step that has no solution
    void stand_still();
    void jump_reactances();
    bool factor();
    template <int N> bool factor(); // of N nodes, or of any number for 0
    void substitute(std::vector<double> &b) const;
    template <int N> void substitute(std::vector<double> &b) const;
    void find_crossings();
    // The exponential of an island with one state. False when the island is not such a one.
    bool exponential(double limit, double corner, double &h);
    void follow(double h); // moves along the exponential that exponential() found

    std::vector<double> jacobian_, f_, lu_;
    std::vector<std::pair<const Terminal *, double>> *recording_ = nullptr;
    struct Linear { // around a state: the Jacobian is g + alpha * c; the rest are devices with an admittance
        std::vector<double> g, c, b;
        std::vector<Device *> own;
    } linear_model_;
    std::vector<int> pivot_;
    std::vector<double> column_max_; // of jacobian_, for factor()

    // Larger circuits have mostly zeros in their matrix. Then the nodes are eliminated in an order that keeps it
    // so, and only the places that can be something else are touched.
    void plan();
    bool factor_sparse(); // false: a pivot is too small for this order
    void substitute_sparse(std::vector<double> &) const;
    std::vector<std::uint8_t> used_;              // by place in jacobian_
    std::vector<int> order_;                      // empty: there is no plan for what is used now
    std::vector<int> places_;                     // of jacobian_ that are used
    std::vector<std::pair<int, int>> copies_;     // from jacobian_ to lu_
    std::vector<int> filled_;                     // places of lu_ that are used
    std::vector<int> after_, first_after_;        // the later nodes that each node touches
    mutable std::vector<double> sorted_;
    bool sparse_ = false; // what lu_ holds
    std::vector<double> x0_, x1_, best_;
    double shortest_ = 1e-12; // step; it grows while no solution is found
    int crawling_ = 0;        // how often only tiny steps had a solution lately
    std::vector<double> trend_; // change of x during a step as long as the last one, for guesses
    double last_h_ = 1;
    std::vector<Reactance *> reactances_;
    Phase phase_ = Static;
    double alpha_ = 0, h_ = 0, t0_ = 0, wanted_ = 1e-6, growth_ = 4;
    double factored_for_ = -1; // alpha_ of lu_, when every device is linear
    bool linear_ = false, moves_ = false, again_ = false, corner_ = false;
    bool single_ = false;          // linear, and its capacitors all hang on one node
    bool exact_ = false;           // the step follows the exponential
    double tau_ = 0;               // its time constant
    double tau_guess_ = 1e-6;      // the last one
    std::vector<double> x_end_;    // the voltages where it ends
    std::vector<double> q_end_;    // and the charges
};

} // namespace theseus::analog
