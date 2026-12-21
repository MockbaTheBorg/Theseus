// The analog solver against formulas and datasheet behaviour. SPDX-License-Identifier: AGPL-3.0-or-later
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>

#include "analog_devices.h"

using namespace theseus::analog;

namespace {

int failures = 0;

void near(int line, const char *what, double got, double want, double part) {
    const bool good = std::abs(got - want) <= std::abs(want) * part + 1e-12;
    failures += !good;
    if (!good || std::getenv("SHOW"))
        std::printf("%s line %d: %s = %g, expected %g\n", good ? "   " : "BAD", line, what, got, want);
}
#define NEAR(x, want, part) near(__LINE__, #x, x, want, part)
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("BAD line %d: %s\n", __LINE__, #x)))

// Builds one island by node names and runs it.
struct Bench {
    std::map<std::string, int> names;
    std::map<std::string, double> rails;
    std::vector<std::unique_ptr<Device>> owned;
    std::vector<std::unique_ptr<Detector>> detectors;
    Island island;
    bool started = false;
    std::function<void(double)> watch; // after every step, with its length

    void rail(const std::string &n, double volts) { rails[n] = volts; }
    Terminal operator[](const std::string &n) {
        if (n == "0")
            return {};
        if (auto r = rails.find(n); r != rails.end())
            return {-1, &r->second};
        return {names.try_emplace(n, int(names.size())).first->second, &kZero};
    }
    template <class T, class... A> T &add(A &&...a) {
        auto d = std::make_unique<T>(std::forward<A>(a)...);
        T &r = *d;
        owned.push_back(std::move(d));
        return r;
    }
    Detector &detect(const std::string &n, double volts, double hysteresis = 1e-3) {
        Detector &d = *detectors.emplace_back(std::make_unique<Detector>());
        d.a = (*this)[n];
        d.volts = volts;
        d.hysteresis = hysteresis;
        return d;
    }
    void settle() {
        for (int i = 0; i < 10; i++) {
            island.restart();
            if (island.crossed.empty())
                return;
            for (Detector *d : island.crossed)
                d->state = !d->state;
        }
    }
    void run(double until) {
        if (!started) {
            started = true;
            int n = int(names.size());
            for (auto &d : owned) {
                if (d->internal_nodes())
                    d->set_internal(n);
                n += d->internal_nodes();
                island.devices.push_back(d.get());
            }
            for (auto &d : detectors)
                island.detectors.push_back(d.get());
            island.nodes = n;
            island.prepare();
            settle();
        }
        if (island.is_static()) {
            island.pass(until);
            return;
        }
        while (island.committed_time() < until - 1e-12) {
            const double h = island.step(until - island.committed_time());
            for (Detector *d : island.crossed)
                d->state = !d->state;
            island.commit();
            if (island.at_corner())
                island.restart();
            if (watch)
                watch(h);
        }
    }
    double v(const std::string &n) { return started ? island.v((*this)[n]) : 0; }
};

struct Wave { // lowest, highest, frequency by crossings of a level
    Bench &b;
    std::string node;
    double level, low = 1e9, high = -1e9, sum = 0, time = 0, first = -1, last = -1, before;
    int rises = 0;
    Wave(Bench &b, std::string n, double level) : b(b), node(n), level(level), before(b.v(n)) {
        b.watch = [this](double h) { step(h); };
    }
    ~Wave() { b.watch = nullptr; }
    void step(double h) {
        const double now = b.v(node), t = b.island.committed_time();
        low = std::min(low, now);
        high = std::max(high, now);
        sum += (before + now) / 2 * h;
        time += h;
        if (before < level && now >= level) {
            const double at = t - h * (now - level) / (now - before);
            if (!rises++)
                first = at;
            last = at;
        }
        before = now;
    }
    double hertz() const { return rises < 2 ? 0 : (rises - 1) / (last - first); }
    double mean() const { return sum / time; }
};

void dividers() {
    Bench b;
    b.rail("V", 12);
    b.add<Resistor>(b["V"], b["M"], 10e3);
    b.add<Resistor>(b["M"], b["0"], 10e3);
    b.add<Resistor>(b["M"], b["L"], 4.7e3);
    b.add<Resistor>(b["L"], b["0"], 4.7e3);
    b.run(1);
    NEAR(b.v("M"), 12 * (10 / (1 + 10 / 9.4)) / (10 + 10 / (1 + 10 / 9.4)), 1e-6);
    NEAR(b.v("L"), b.v("M") / 2, 1e-6);
}

void rc_and_lc() {
    Bench b;
    b.rail("V", 5);
    b.add<Resistor>(b["V"], b["C"], 10e3);
    b.add<Capacitor>(b["C"], b["0"], 1e-6, false);
    b.detect("C", 2.5, 0);
    double crossed = 0;
    b.watch = [&](double) {
        if (!crossed && b.detectors[0]->state)
            crossed = b.island.committed_time();
    };
    b.run(5e-3);
    NEAR(b.v("C"), 5 * (1 - std::exp(-0.5)), 1e-6);
    b.run(50e-3);
    NEAR(b.v("C"), 5 * (1 - std::exp(-5)), 1e-6);
    // One capacitor in a linear circuit follows its exponential, and steps straight to the crossing.
    NEAR(crossed, 10e-3 * std::log(2), 1e-6);
    CHECK(b.island.steps < 20);

    // A ringing tank loses its energy in the resistor, not in the solver.
    Bench t;
    t.rail("V", 1);
    t.add<Resistor>(t["V"], t["N"], 1e6);
    t.add<Capacitor>(t["N"], t["0"], 1e-6, false);
    t.add<Inductor>(t["N"], t["0"], 10e-3, 0.0);
    Bench s; // series RLC after a step of 1 V: overshoot exp(-pi z / sqrt(1 - z^2))
    s.rail("V", 1);
    s.add<Inductor>(s["V"], s["N"], 10e-3, 20.0);
    s.add<Capacitor>(s["N"], s["0"], 1e-6, false);
    Wave w(s, "N", 1);
    s.run(1);
    const double z = 10 * std::sqrt(1e-6 / 10e-3);
    NEAR(w.high, 1 + std::exp(-M_PI * z / std::sqrt(1 - z * z)), 3e-3);
    NEAR(s.v("N"), 1, 1e-3);
    t.run(1e-3);
}

void filter() {
    // 1 kHz through a low-pass of 1 kHz: 0.7071 of the amplitude.
    Bench b;
    b.add<Generator>(b["G"], b["0"], Generator::Sine, 1000.0, 1.0, 0.5, 1e-3);
    b.add<Resistor>(b["G"], b["C"], 1591.549);
    b.add<Capacitor>(b["C"], b["0"], 100e-9, false);
    b.run(5e-3);
    {
        Wave w(b, "C", 0.5);
        b.run(25e-3);
        NEAR(w.high - 0.5, 0.70711, 5e-3);
        NEAR(w.mean(), 0.5, 5e-3);
        NEAR(w.hertz(), 1000, 1e-3);
    }
    // A square wave into the same filter: the capacitor swings by V tanh(T / 4 RC).
    Bench q;
    q.add<Generator>(q["G"], q["0"], Generator::Square, 1000.0, 1.0, 0.0, 1e-3);
    q.add<Resistor>(q["G"], q["C"], 1591.549);
    q.add<Capacitor>(q["C"], q["0"], 100e-9, false);
    q.run(10e-3);
    Wave w(q, "C", 0);
    q.run(20e-3);
    NEAR(w.high, std::tanh(M_PI / 2), 3e-3);
    NEAR(w.low, -std::tanh(M_PI / 2), 3e-3);
}

void diodes() {
    Bench b;
    b.rail("V", 5);
    Diode::Model silicon;
    b.add<Resistor>(b["V"], b["A"], 4.3e3);
    b.add<Diode>(b["A"], b["0"], silicon);
    Diode::Model zener{1e-14, 1, 1, 50e-12, 5e-9, 3.3};
    b.add<Resistor>(b["V"], b["Z"], 340.0);
    b.add<Diode>(b["0"], b["Z"], zener);
    b.run(10e-3);
    NEAR(b.v("A"), 0.59, 0.05); // 1 mA
    NEAR(b.v("Z"), 3.3, 0.02);

    // Mains-like rectifier with a smoothing capacitor: the ripple is I / (f C).
    Bench r;
    r.add<Generator>(r["G"], r["0"], Generator::Sine, 50.0, 10.0, 0.0, 0.5);
    Diode::Model power{7e-9, 1.8, 0.03, 15e-12, 4e-6};
    r.add<Diode>(r["G"], r["O"], power);
    r.add<Capacitor>(r["O"], r["0"], 1000e-6, true);
    r.add<Resistor>(r["O"], r["0"], 100.0);
    r.run(0.2);
    Wave w(r, "O", 8.5);
    r.run(0.4);
    NEAR(w.high, 9.1, 0.04);
    CHECK(w.high - w.low > 1.2 && w.high - w.low < 1.85);
    NEAR(w.hertz(), 50, 0.01);
}

const Bjt::Model k2n3904{6.7e-15, 416, 0.74, 74, 0.067, 6.7e-15, 1.26, 4.5e-12, 3.6e-12, 3e-10, 2.4e-7, 6};

void transistors() {
    Bench b; // common emitter with the usual divider
    b.rail("V", 12);
    b.add<Resistor>(b["V"], b["B"], 82e3);
    b.add<Resistor>(b["B"], b["0"], 18e3);
    b.add<Resistor>(b["V"], b["C"], 4.7e3);
    b.add<Resistor>(b["E"], b["0"], 1e3);
    auto &q = b.add<Bjt>(b["C"], b["B"], b["E"], false, k2n3904);
    b.run(1e-3);
    NEAR(b.v("B") - b.v("E"), 0.65, 0.05);
    NEAR(b.v("E"), 1.4, 0.05);
    NEAR(b.v("C"), 12 - 4.7e3 * q.ic, 1e-3);
    CHECK(q.ic / q.ib > 100 && q.ic / q.ib < 300);

    Bench s; // saturated switches, NPN below and PNP above
    s.rail("V", 5);
    s.add<Resistor>(s["V"], s["B"], 4.3e3);
    s.add<Resistor>(s["V"], s["C"], 470.0);
    s.add<Bjt>(s["C"], s["B"], s["0"], false, k2n3904);
    s.add<Resistor>(s["BP"], s["0"], 4.3e3);
    s.add<Resistor>(s["CP"], s["0"], 470.0);
    s.add<Bjt>(s["CP"], s["BP"], s["V"], true, Bjt::Model{1.4e-15, 180, 5, 19, 0.08});
    s.run(1e-3);
    CHECK(s.v("C") > 0.03 && s.v("C") < 0.25);
    CHECK(s.v("CP") > 4.7 && s.v("CP") < 4.97);

    Bench m; // logic-level MOSFET with a lamp
    m.rail("V", 12);
    m.rail("ON", 5);
    m.add<Resistor>(m["V"], m["D"], 120.0);
    m.add<Mosfet>(m["D"], m["ON"], m["0"], false, Mosfet::Model{2.0, 0.15});
    m.add<Resistor>(m["V"], m["D2"], 120.0);
    m.add<Mosfet>(m["D2"], m["0"], m["0"], false, Mosfet::Model{2.0, 0.15});
    m.run(1e-3);
    CHECK(m.v("D") > 0.1 && m.v("D") < 0.35);
    NEAR(m.v("D2"), 12, 1e-4);
}

void oscillators() {
    {
        Bench b; // astable multivibrator: T = 2 ln 2 R C, a little less because of the base voltage
        b.rail("V", 5);
        Bjt::Model other = k2n3904;
        other.is *= 1.02;
        for (const char *side : {"1", "2"}) {
            const std::string i = side, j = i == "1" ? "2" : "1";
            b.add<Resistor>(b["V"], b["C" + i], 1e3);
            b.add<Resistor>(b["V"], b["B" + i], 47e3);
            b.add<Capacitor>(b["C" + i], b["B" + j], 10e-9, false);
            b.add<Bjt>(b["C" + i], b["B" + i], b["0"], false, i == "1" ? k2n3904 : other);
        }
        b.run(10e-3);
        Wave w(b, "C1", 2.5);
        b.run(40e-3);
        // Exactly: T/2 = RC ln((2 V - Vbe - Vsat) / (V - Vbe)).
        const double half = 47e3 * 10e-9 * std::log((10 - 0.68 - 0.1) / (5 - 0.6));
        NEAR(w.hertz(), 1 / (2 * half), 0.03);
        CHECK(w.high > 4.8 && w.low < 0.2);
    }
    {
        Bench b; // relaxation oscillator with a 2N2646
        b.rail("V", 12);
        b.add<Resistor>(b["V"], b["E"], 47e3);
        b.add<Capacitor>(b["E"], b["0"], 100e-9, false);
        b.add<Resistor>(b["V"], b["B2"], 330.0);
        b.add<Resistor>(b["B1"], b["0"], 47.0);
        b.add<Ujt>(b["E"], b["B1"], b["B2"], Ujt::Model{});
        b.run(20e-3);
        Wave w(b, "E", 5);
        double pulse = 0;
        auto step = b.watch;
        b.watch = [&](double h) {
            step(h);
            pulse = std::max(pulse, b.v("B1"));
        };
        b.run(120e-3);
        std::printf("ujt: %g Hz, %g to %g V, pulse %g V\n", w.hertz(), w.low, w.high, pulse);
        NEAR(w.high, 0.65 * 11.5 + 0.5, 0.05);
        CHECK(w.low > 0.8 && w.low < 3.5 && pulse > 1.5 && pulse < 7);
        NEAR(w.hertz(), 1 / (47e3 * 100e-9 * std::log((12 - w.low) / (12 - w.high))), 0.03);
    }
    {
        Bench b; // Colpitts at 1 MHz or so
        b.rail("V", 9);
        b.add<Resistor>(b["V"], b["B"], 47e3);
        b.add<Resistor>(b["B"], b["0"], 10e3);
        b.add<Capacitor>(b["B"], b["0"], 100e-9, false);
        b.add<Inductor>(b["V"], b["C"], 47e-6, 1.0);
        b.add<Capacitor>(b["C"], b["E"], 470e-12, false);
        b.add<Capacitor>(b["E"], b["0"], 2.2e-9, false);
        b.add<Resistor>(b["E"], b["0"], 1e3);
        b.add<Bjt>(b["C"], b["B"], b["E"], false, k2n3904);
        b.run(2e-3);
        Wave w(b, "C", 9);
        b.run(2.1e-3);
        const double c = 1 / (1 / 470e-12 + 1 / 2.2e-9);
        std::printf("colpitts: %g Hz, %g to %g V\n", w.hertz(), w.low, w.high);
        NEAR(w.hertz(), 1 / (2 * M_PI * std::sqrt(47e-6 * c)), 0.05);
        CHECK(w.high - w.low > 2);
    }
}

void amplifiers() {
    const OpAmp::Model m741;
    Bench b;
    b.rail("+", 15);
    b.rail("-", -15);
    b.rail("IN", 0.5);
    b.add<Resistor>(b["IN"], b["N"], 10e3); // inverting, x -10
    b.add<Resistor>(b["N"], b["O"], 100e3);
    b.add<OpAmp>(b["0"], b["N"], b["O"], b["+"], b["-"], m741);
    b.add<OpAmp>(b["IN"], b["F"], b["F"], b["+"], b["-"], m741); // follower
    b.add<OpAmp>(b["IN"], b["0"], b["S"], b["+"], b["-"], m741); // saturated
    b.run(1e-3);
    NEAR(b.v("O"), -5, 3e-3);
    NEAR(b.v("F"), 0.5, 1e-3);
    NEAR(b.v("S"), 13.5, 0.02);

    Bench s; // slew rate: 20 V step of a follower takes 40 us at 0.5 V/us
    s.rail("+", 15);
    s.rail("-", -15);
    s.add<Generator>(s["G"], s["0"], Generator::Square, 1000.0, 10.0, 0.0, 10.0);
    s.add<OpAmp>(s["G"], s["O"], s["O"], s["+"], s["-"], m741);
    s.run(1e-3);
    s.run(1e-3 + 20e-6);
    CHECK(std::abs(s.v("O")) < 0.3); // half way

    Bench w; // Wien bridge with diodes that hold the amplitude, 1 kHz
    w.rail("+", 12);
    w.rail("-", -12);
    OpAmp::Model real = m741;
    real.offset = 1e-3;
    w.add<OpAmp>(w["P"], w["N"], w["O"], w["+"], w["-"], real);
    w.add<Resistor>(w["O"], w["X"], 15.915e3);
    w.add<Capacitor>(w["X"], w["P"], 10e-9, false);
    w.add<Resistor>(w["P"], w["0"], 15.915e3);
    w.add<Capacitor>(w["P"], w["0"], 10e-9, false);
    w.add<Resistor>(w["N"], w["0"], 10e3);
    w.add<Resistor>(w["N"], w["Y"], 18e3);
    w.add<Resistor>(w["Y"], w["O"], 4.7e3);
    w.add<Diode>(w["Y"], w["O"], Diode::Model{});
    w.add<Diode>(w["O"], w["Y"], Diode::Model{});
    w.run(0.1);
    Wave sine(w, "O", 0);
    w.run(0.15);
    std::printf("wien: %g Hz, %g to %g V\n", sine.hertz(), sine.low, sine.high);
    NEAR(sine.hertz(), 1000, 0.02);
    CHECK(sine.high > 1 && sine.high < 9.5);

    Bench c; // LM339 relaxation oscillator
    c.rail("V", 5);
    c.add<Comparator>(c["P"], c["N"], c["O"], c["V"], c["0"], Comparator::Model{});
    c.add<Resistor>(c["V"], c["O"], 4.7e3);
    c.add<Resistor>(c["V"], c["P"], 100e3);
    c.add<Resistor>(c["P"], c["0"], 100e3);
    c.add<Resistor>(c["P"], c["O"], 100e3);
    c.add<Resistor>(c["N"], c["O"], 100e3);
    c.add<Capacitor>(c["N"], c["0"], 10e-9, false);
    c.run(10e-3);
    Wave o(c, "N", 2.5);
    c.run(60e-3);
    std::printf("339: %g Hz, %g to %g V\n", o.hertz(), o.low, o.high);
    NEAR(o.low, 5.0 / 3, 0.05);
    NEAR(o.high, 10.0 / 3, 0.05);
    NEAR(o.hertz(), 1 / (2 * 100e3 * 10e-9 * std::log(2)), 0.06);
}

void regulators() {
    Bench b;
    b.rail("V", 12);
    b.add<Regulator>(b["V"], b["O"], b["0"], Regulator::Model{});
    b.add<Resistor>(b["O"], b["0"], 10.0);
    Regulator::Model lm317{1.25, 2, 0.01, 1.5, 50e-6, false, INFINITY, 40, 5e-6};
    b.add<Regulator>(b["V"], b["A"], b["J"], lm317);
    b.add<Resistor>(b["A"], b["J"], 240.0);
    b.add<Resistor>(b["J"], b["0"], 720.0);
    b.add<Capacitor>(b["A"], b["0"], 1e-6, false);
    b.run(10e-3);
    NEAR(b.v("O"), 5, 5e-3);
    NEAR(b.v("A"), 1.25 * (1 + 720.0 / 240) + 50e-6 * 720, 5e-3);

    Bench d; // 6 V in: drops out. Shorted: the current is limited
    d.rail("V", 6);
    auto &low = d.add<Regulator>(d["V"], d["O"], d["0"], Regulator::Model{});
    d.add<Resistor>(d["O"], d["0"], 10.0);
    auto &shorted = d.add<Regulator>(d["V"], d["S"], d["0"], Regulator::Model{});
    d.add<Resistor>(d["S"], d["0"], 0.1);
    d.run(10e-3);
    CHECK(d.v("O") > 3.8 && d.v("O") < 4.4 && low.trouble);
    NEAR(shorted.amperes, 1.5, 0.05);
}

void speed() {
    Bench b;
    b.rail("V", 5);
    Bjt::Model other = k2n3904;
    other.is *= 1.02;
    for (const char *side : {"1", "2"}) {
        const std::string i = side, j = i == "1" ? "2" : "1";
        b.add<Resistor>(b["V"], b["C" + i], 1e3);
        b.add<Resistor>(b["V"], b["B" + i], 47e3);
        b.add<Capacitor>(b["C" + i], b["B" + j], 10e-9, false);
        b.add<Bjt>(b["C" + i], b["B" + i], b["0"], false, i == "1" ? k2n3904 : other);
    }
    const auto t0 = std::chrono::steady_clock::now();
    b.run(1);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("astable of 1.4 kHz: %.2fx real time, %.0f steps per period, %.1f rounds per step, %.1f%% rejected, "
                "%llu failures\n",
                1 / wall, double(b.island.steps) / 1437, double(b.island.iterations) / double(b.island.steps),
                100.0 * double(b.island.rejected) / double(b.island.steps),
                static_cast<unsigned long long>(b.island.failures));
    CHECK(b.island.failures == 0);
}

} // namespace

int main() {
    dividers();
    rc_and_lc();
    filter();
    diodes();
    transistors();
    oscillators();
    amplifiers();
    regulators();
    speed();
    std::printf("%s\n", failures ? "FAILED" : "analog ok");
    return failures != 0;
}
