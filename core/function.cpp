// SPDX-License-Identifier: AGPL-3.0-or-later
#include "function.h"

#include <algorithm>
#include <array>
#include <sstream>

#include "theseus/module.h"

namespace theseus {

namespace {

constexpr double kTau = 2 * M_PI;
constexpr double kMostVolts = 10; // to each side, without a load
const char *const kShapes[] = {"sine", "square", "ramp", "pulse", "noise", "prbs", "dc", "arb"};
const char *const kModes[] = {"none", "am", "fm", "pm", "pwm", "fsk", "sweep", "burst"};
const char *const kBys[] = {"sine", "square", "triangle", "ramp"};
const char *const kTriggers[] = {"internal", "external", "manual", "gate"};

template <typename E, std::size_t N> bool choose(E &target, const char *const (&names)[N], const std::string &value) {
    for (std::size_t i = 0; i < N; i++)
        if (value == names[i]) {
            target = static_cast<E>(i);
            return true;
        }
    return false;
}

double whole(double v) { return std::floor(v); }
double part(double v) { return v - std::floor(v); }

// The integral of a modulating wave over its phase. All have the mean 0, so it repeats too.
double by_integral(FunctionSettings::By by, double p) {
    p = part(p);
    switch (by) {
    case FunctionSettings::BySquare:
        return p < 0.5 ? p : 1 - p;
    case FunctionSettings::ByTriangle:
        return p < 0.25 ? 2 * p * p : p < 0.75 ? 2 * p - 2 * p * p - 0.25 : 2 * p * p - 4 * p + 2;
    case FunctionSettings::ByRamp:
        return p * p - p;
    default:
        return (1 - std::cos(kTau * p)) / kTau;
    }
}

double by_value(FunctionSettings::By by, double p) {
    p = part(p);
    switch (by) {
    case FunctionSettings::BySquare:
        return p < 0.5 ? 1 : -1;
    case FunctionSettings::ByTriangle:
        return p < 0.25 ? 4 * p : p < 0.75 ? 2 - 4 * p : 4 * p - 4;
    case FunctionSettings::ByRamp:
        return 2 * p - 1;
    default:
        return std::sin(kTau * p);
    }
}

// A normal distribution with a third of the amplitude as its deviation, the same in every run.
double noise(std::int64_t k) {
    std::uint64_t z = static_cast<std::uint64_t>(k) * 0x9e3779b97f4a7c15ull;
    double sum = 0;
    for (int i = 0; i < 6; i++) {
        z += 0x9e3779b97f4a7c15ull;
        std::uint64_t x = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        sum += static_cast<double>((x ^ (x >> 31)) >> 11) * 0x1p-53;
    }
    return std::clamp((sum - 3) * 0.47, -1.0, 1.0);
}

// The sequence of a shift register with 15 stages, x^15 + x^14 + 1.
bool prbs(std::int64_t k) {
    constexpr std::size_t kLong = 32767;
    static const std::vector<bool> bits = [] {
        std::vector<bool> b(kLong);
        unsigned s = 0x7fff;
        for (std::size_t i = 0; i < kLong; i++) {
            b[i] = s >> 14 & 1;
            s = (s << 1 | ((s >> 14 ^ s >> 13) & 1)) & 0x7fff;
        }
        return b;
    }();
    return bits[static_cast<std::size_t>(((k % 32767) + 32767) % 32767)];
}

std::string text(double v) {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o.precision(10);
    o << v;
    return o.str();
}

} // namespace

std::vector<double> wave_points(const std::string &name) {
    std::vector<double> out;
    const auto make = [&](auto f) {
        constexpr int n = 128;
        for (int i = 0; i < n; i++)
            out.push_back(std::clamp<double>(f(static_cast<double>(i) / n), -1, 1));
    };
    if (name == "sinc")
        make([](double x) { const double a = (x - 0.5) * 16 * M_PI; return std::abs(a) < 1e-9 ? 1 : std::sin(a) / a; });
    else if (name == "gauss")
        make([](double x) { return 2 * std::exp(-50 * (x - 0.5) * (x - 0.5)) - 1; });
    else if (name == "exp-rise")
        make([](double x) { return 1 - 2 * std::exp(-6 * x); });
    else if (name == "exp-fall")
        make([](double x) { return 2 * std::exp(-6 * x) - 1; });
    else if (name == "heart")
        make([](double x) {
            const auto bump = [x](double at, double wide, double high) { return high * std::exp(-(x - at) * (x - at) / (2 * wide * wide)); };
            return bump(0.2, 0.025, 0.12) + bump(0.355, 0.01, -0.12) + bump(0.385, 0.011, 1) + bump(0.415, 0.011, -0.25) + bump(0.62, 0.04, 0.28);
        });
    else if (name == "stairs")
        for (int i = 0; i < 8; i++)
            out.insert(out.end(), 16, -1 + 2.0 * i / 7);
    else {
        std::istringstream in(name);
        in.imbue(std::locale::classic());
        for (std::string word; in >> word;) {
            double v;
            if (!parse_number(word, v) || !(std::abs(v) <= 100) || out.size() >= 4096)
                return {};
            out.push_back(v / 100);
        }
        if (out.size() < 2)
            out.clear();
    }
    return out;
}

bool FunctionSettings::set(const std::string &name, const std::string &value) {
    if (name == "output")
        output = value == "true";
    else if (name == "load")
        matched = value == "50";
    else if (name == "shape")
        return choose(shape, kShapes, value);
    else if (name == "modulation")
        return set_modulation(value);
    else if (name == "wave") {
        if (wave_points(value).empty())
            return false;
        wave = value;
    } else {
        double v;
        if (!parse_number(value, v))
            return false;
        if (name == "hertz")
            hertz = std::clamp(v, 1e-6, 25e6);
        else if (name == "amplitude")
            amplitude = std::clamp(v, 0.0, 20.0);
        else if (name == "offset")
            offset = std::clamp(v, -10.0, 10.0);
        else if (name == "duty")
            duty = std::clamp(v, 0.0, 100.0);
        else if (name == "phase")
            degrees = std::clamp(v, -360.0, 360.0);
        else if (name == "edge")
            edge = std::clamp(v, 1e-9, 1.0);
        else
            return false;
    }
    return true;
}

bool FunctionSettings::set_modulation(const std::string &all) {
    std::istringstream words(all);
    std::string word;
    FunctionSettings next = *this;
    next.mode = Plain;
    if (words >> word && !choose(next.mode, kModes, word))
        return false;
    while (words >> word) {
        const auto at = word.find('=');
        if (at == std::string::npos)
            return false;
        const std::string key = word.substr(0, at), value = word.substr(at + 1);
        if (key == "shape" || key == "trigger" || key == "spacing") {
            if (key == "shape" ? !choose(next.by, kBys, value) : key == "trigger" ? !choose(next.trigger, kTriggers, value) : value != "log" && value != "linear")
                return false;
            if (key == "spacing")
                next.logarithmic = value == "log";
            continue;
        }
        struct Field {
            const char *name;
            double *target, min, max;
        };
        const Field fields[] = {{"rate", &next.rate, 1e-3, 1e6},       {"depth", &next.depth, 0, 120},
                                {"deviation", &next.deviation, 0, 25e6}, {"degrees", &next.shift, 0, 360},
                                {"percent", &next.swing, 0, 50},       {"hop", &next.hop, 1e-6, 25e6},
                                {"from", &next.from, 1e-3, 25e6},      {"to", &next.to, 1e-3, 25e6},
                                {"seconds", &next.seconds, 1e-6, 500}, {"cycles", &next.cycles, 1, 1e6},
                                {"period", &next.period, 1e-7, 500}};
        const auto f = std::find_if(std::begin(fields), std::end(fields), [&](const Field &x) { return key == x.name; });
        double v;
        if (f == std::end(fields) || !parse_number(value, v))
            return false;
        *f->target = std::clamp(v, f->min, f->max);
    }
    next.cycles = std::round(next.cycles);
    if (next.mode != Burst && next.trigger == Gate)
        next.trigger = Internal;
    *this = next;
    return true;
}

std::string FunctionSettings::modulation() const {
    std::string s = kModes[mode];
    const std::string modulating = std::string(" shape=") + kBys[by] + " rate=" + text(rate);
    switch (mode) {
    case Plain:
        return s;
    case Am:
        return s + modulating + " depth=" + text(depth);
    case Fm:
        return s + modulating + " deviation=" + text(deviation);
    case Pm:
        return s + modulating + " degrees=" + text(shift);
    case Pwm:
        return s + modulating + " percent=" + text(swing);
    case Fsk:
        return s + " rate=" + text(rate) + " hop=" + text(hop);
    case Sweep:
        return s + " from=" + text(from) + " to=" + text(to) + " seconds=" + text(seconds) + " spacing=" +
               (logarithmic ? "log" : "linear") + " trigger=" + kTriggers[trigger];
    default:
        return s + " cycles=" + text(cycles) + " period=" + text(period) + " trigger=" + kTriggers[trigger];
    }
}

// ---------------------------------------------------------------- time

bool Function::set(const std::string &name, const std::string &value, double t) {
    const double before = cycles(t);
    const FunctionSettings::Mode was = settings_.mode;
    if (!settings_.set(name, value))
        return false;
    if (name == "wave")
        points_ = wave_points(value);
    if (name == "modulation" && (settings_.mode == FunctionSettings::Sweep || settings_.mode == FunctionSettings::Burst)) {
        epoch_ = t; // it begins now
        if (settings_.mode != was || settings_.trigger != FunctionSettings::Gate)
            fired_ = released_ = -1;
    }
    if (settings_.mode != FunctionSettings::Burst)
        base_ += part(before - cycles(t));
    return true;
}

void Function::align(double t) {
    epoch_ = t;
    base_ = 0;
    fired_ = released_ = -1;
}

void Function::fire(double t) {
    if (settings_.trigger != FunctionSettings::Manual)
        return;
    if (settings_.mode == FunctionSettings::Burst && run(t).on)
        return; // it ends first
    const double before = cycles(t);
    fired_ = t;
    if (settings_.mode == FunctionSettings::Sweep)
        base_ += part(before - cycles(t));
}

void Function::set_trigger(bool high, double t) {
    if (high == high_)
        return;
    high_ = high;
    const bool gate = settings_.trigger == FunctionSettings::Gate;
    if (settings_.trigger != FunctionSettings::External && !gate)
        return;
    if (!high) {
        if (gate)
            released_ = t;
        return;
    }
    const bool burst = settings_.mode == FunctionSettings::Burst;
    if (burst && run(t).on) {
        released_ = -1; // a gate that opens again before its last cycle ends goes on
        return;
    }
    const double before = cycles(t);
    fired_ = t;
    released_ = -1;
    if (!burst)
        base_ += part(before - cycles(t));
}

Function::Run Function::run(double t) const {
    const FunctionSettings &s = settings_;
    const bool burst = s.mode == FunctionSettings::Burst;
    double length = burst ? s.cycles / s.hertz : s.seconds;
    if (s.trigger == FunctionSettings::Internal) {
        const double period = burst ? std::max(s.period, length) : length;
        double n = whole((t - epoch_) / period);
        if (t < epoch_) // asked for the past, by a step that began before a change
            n = 0;
        const double start = epoch_ + n * period, since = std::max(t - start, 0.0);
        return since < length ? Run{true, since, start + length} : Run{false, 0, start + period};
    }
    if (fired_ < 0)
        return {false, 0, INFINITY};
    if (burst && s.trigger == FunctionSettings::Gate) // whole cycles
        length = released_ < 0 ? INFINITY : std::max(1.0, std::ceil((released_ - fired_) * s.hertz - 1e-9)) / s.hertz;
    const double since = std::max(t - fired_, 0.0);
    return since < length ? Run{true, since, fired_ + length} : Run{false, 0, INFINITY};
}

double Function::cycles(double t) const {
    const FunctionSettings &s = settings_;
    const double dt = t - epoch_;
    switch (s.mode) {
    case FunctionSettings::Fm:
        return base_ + s.hertz * dt + std::min(s.deviation, s.hertz) / s.rate * by_integral(s.by, s.rate * dt);
    case FunctionSettings::Fsk:
        return base_ + (s.hertz + s.hop) / 2 * dt + (s.hertz - s.hop) / 2 / s.rate * by_integral(FunctionSettings::BySquare, s.rate * dt);
    case FunctionSettings::Sweep: {
        const double ratio = s.to / s.from;
        const auto within = [&](double u) { // cycles in the first u seconds
            if (s.logarithmic && std::abs(ratio - 1) > 1e-9)
                return s.from * s.seconds / std::log(ratio) * (std::pow(ratio, u / s.seconds) - 1);
            return s.from * u + (s.to - s.from) * u * u / (2 * s.seconds);
        };
        if (s.trigger == FunctionSettings::Internal) {
            const double n = whole(dt / s.seconds);
            return base_ + n * within(s.seconds) + within(dt - n * s.seconds);
        }
        if (fired_ < 0)
            return base_ + s.from * dt;
        const double since = t - fired_;
        return base_ + s.from * (fired_ - epoch_) +
               (since < 0 ? s.from * since : since < s.seconds ? within(since) : within(s.seconds) + s.from * (since - s.seconds));
    }
    case FunctionSettings::Burst: {
        const Run r = run(t);
        return r.on ? s.hertz * r.since : 0;
    }
    default:
        return base_ + s.hertz * dt;
    }
}

double Function::frequency(double t) const {
    const FunctionSettings &s = settings_;
    switch (s.mode) {
    case FunctionSettings::Fm:
        return s.hertz + std::min(s.deviation, s.hertz) * by_value(s.by, s.rate * (t - epoch_));
    case FunctionSettings::Fsk:
        return part(s.rate * (t - epoch_)) < 0.5 ? s.hertz : s.hop;
    case FunctionSettings::Sweep: {
        const Run r = run(t);
        if (!r.on)
            return s.from;
        const double u = r.since / s.seconds;
        return s.logarithmic ? s.from * std::pow(s.to / s.from, u) : s.from + (s.to - s.from) * u;
    }
    default:
        return s.hertz;
    }
}

double Function::by(double t) const { return by_value(settings_.by, settings_.rate * (t - epoch_)); }

double Function::phase(double t) const {
    const bool shifts = settings_.mode == FunctionSettings::Pm;
    return cycles(t) + settings_.degrees / 360 + (shifts ? settings_.shift / 360 * by(t) : 0);
}

double Function::duty(double t) const {
    double d = settings_.duty / 100;
    if (settings_.mode == FunctionSettings::Pwm && (settings_.shape == FunctionSettings::Square || settings_.shape == FunctionSettings::Pulse))
        d += settings_.swing / 100 * by(t);
    const bool ramp = settings_.shape == FunctionSettings::Ramp;
    return std::clamp(d, ramp ? 0.0 : 1e-4, ramp ? 1.0 : 1 - 1e-4);
}

double Function::value(double cycle, double t) const {
    const FunctionSettings &s = settings_;
    const double p = part(cycle);
    switch (s.shape) {
    case FunctionSettings::Sine:
        return std::sin(kTau * p);
    case FunctionSettings::Square:
        return p < duty(t) ? 1 : -1;
    case FunctionSettings::Ramp: { // it starts in the middle of its way up
        const double up = duty(t), q = part(p + up / 2);
        return q < up ? 2 * q / up - 1 : up < 1 ? 1 - 2 * (q - up) / (1 - up) : 1;
    }
    case FunctionSettings::Pulse: {
        const double high = duty(t), edge = std::min({s.edge * frequency(t), high, 1 - high});
        return p < edge ? 2 * p / edge - 1 : p < high ? 1 : p < high + edge ? 1 - 2 * (p - high) / edge : -1;
    }
    case FunctionSettings::Noise: {
        const auto k = static_cast<std::int64_t>(whole(cycle));
        return noise(k) * (1 - p) + noise(k + 1) * p;
    }
    case FunctionSettings::Prbs:
        return prbs(static_cast<std::int64_t>(whole(cycle))) ? 1 : -1;
    case FunctionSettings::Dc:
        return 0;
    case FunctionSettings::Arb: {
        const double at = p * static_cast<double>(points_.size());
        const std::size_t i = std::min(static_cast<std::size_t>(at), points_.size() - 1);
        const double f = at - static_cast<double>(i);
        return points_[i] * (1 - f) + points_[(i + 1) % points_.size()] * f;
    }
    }
    return 0;
}

double Function::volts(double t) const {
    const FunctionSettings &s = settings_;
    double v = s.offset;
    if (s.shape != FunctionSettings::Dc) {
        const double envelope = s.mode == FunctionSettings::Am ? (1 + s.depth / 100 * by(t)) / 2 : 1;
        v += s.amplitude / 2 * envelope * value(phase(t), t);
    }
    return std::clamp(s.matched ? 2 * v : v, -kMostVolts, kMostVolts);
}

// ---------------------------------------------------------------- corners

bool Function::has_corners() const {
    return settings_.shape != FunctionSettings::Sine && settings_.shape != FunctionSettings::Dc && settings_.shape != FunctionSettings::Arb;
}

bool Function::steady() const {
    const auto m = settings_.mode;
    return m == FunctionSettings::Plain || m == FunctionSettings::Am || m == FunctionSettings::Fsk || m == FunctionSettings::Burst;
}

namespace {
// The corners within a cycle, in order, from 0 on.
struct Corners {
    std::array<double, 4> at{};
    int count = 1;
};
} // namespace

static Corners corners_of(const FunctionSettings &s, double duty, double hertz) {
    if (s.shape == FunctionSettings::Square)
        return {{0, duty}, 2};
    if (s.shape == FunctionSettings::Ramp)
        return duty <= 0 || duty >= 1 ? Corners{{part(1 - duty / 2)}, 1} : Corners{{duty / 2, 1 - duty / 2}, 2};
    if (s.shape == FunctionSettings::Pulse) {
        const double edge = std::min({s.edge * hertz, duty, 1 - duty});
        return {{0, edge, duty, duty + edge}, 4};
    }
    return {{0}, 1};
}

std::int64_t Function::piece(double t) const {
    const double c = phase(t), p = part(c);
    const Corners k = corners_of(settings_, duty(t), frequency(t));
    int n = 0;
    while (n < k.count && p >= k.at[static_cast<std::size_t>(n)])
        n++;
    return static_cast<std::int64_t>(whole(c)) * k.count + n;
}

double Function::modulation_corner(double t) const {
    const FunctionSettings &s = settings_;
    if (s.mode == FunctionSettings::Sweep || s.mode == FunctionSettings::Burst)
        return run(t).next;
    if (s.mode == FunctionSettings::Plain)
        return INFINITY;
    const auto by = s.mode == FunctionSettings::Fsk ? FunctionSettings::BySquare : s.by;
    if (by == FunctionSettings::BySine)
        return INFINITY;
    const double p = s.rate * (t - epoch_), first = by == FunctionSettings::ByTriangle ? 0.25 : 0, step = by == FunctionSettings::ByRamp ? 1 : 0.5;
    return epoch_ + (first + (whole((p - first) / step) + 1) * step) / s.rate;
}

double Function::next_corner(double t) const {
    double end = modulation_corner(t);
    if (!has_corners() || (settings_.mode == FunctionSettings::Burst && !run(t).on))
        return end;
    const double f = std::max(frequency(t), 1e-9);
    if (steady()) {
        const Corners k = corners_of(settings_, duty(t), f);
        const double p = part(phase(t));
        double wait = 1 + k.at[0] - p;
        for (int i = k.count; i-- > 0;)
            if (k.at[static_cast<std::size_t>(i)] > p)
                wait = k.at[static_cast<std::size_t>(i)] - p;
        return std::min(end, t + wait / f);
    }
    // The frequency moves: look ahead in parts of a cycle, and close in on the change.
    const std::int64_t now = piece(t);
    double low = t;
    for (int i = 0; i < 64; i++) {
        const double fastest = settings_.mode == FunctionSettings::Fm ? settings_.hertz + settings_.deviation : std::max(frequency(low), 1e-9);
        double high = low + 0.125 / fastest;
        if (settings_.mode != FunctionSettings::Sweep)
            high = std::min(high, low + 0.02 / settings_.rate);
        if (high >= end)
            high = end;
        if (piece(high - 1e-15) != now) {
            for (int k = 0; k < 60 && high - low > 1e-14; k++) {
                const double middle = (low + high) / 2;
                (piece(middle) != now ? high : low) = middle;
            }
            return high;
        }
        if (high >= end)
            return end;
        low = high;
    }
    return low; // nothing yet: a corner that is none does no harm
}

double Function::max_step(double t) const {
    const FunctionSettings &s = settings_;
    double step = 1;
    if (s.mode == FunctionSettings::Am || s.mode == FunctionSettings::Fm || s.mode == FunctionSettings::Pm)
        step = 1 / (60 * s.rate);
    if (s.mode == FunctionSettings::Sweep)
        step = s.seconds / 60;
    if (s.shape == FunctionSettings::Dc || (s.mode == FunctionSettings::Burst && !run(t).on))
        return step;
    double f = s.mode == FunctionSettings::Fm ? s.hertz + s.deviation : frequency(t);
    if (s.mode == FunctionSettings::Pm)
        f += s.shift / 360 * kTau * s.rate;
    if (s.shape == FunctionSettings::Sine)
        return std::min(step, 1 / (60 * f));
    if (s.shape == FunctionSettings::Arb)
        return std::min(step, 1 / (f * std::clamp<double>(static_cast<double>(points_.size()), 60, 400)));
    return std::min(step, 0.5 / f);
}

bool Function::sync(double t) const {
    switch (settings_.mode) {
    case FunctionSettings::Burst:
        return run(t).on;
    case FunctionSettings::Sweep: {
        const Run r = run(t);
        return r.on && r.since < settings_.seconds / 2;
    }
    case FunctionSettings::Plain:
        return part(cycles(t)) < 0.5;
    default:
        return part(settings_.rate * (t - epoch_)) < 0.5;
    }
}

double Function::next_sync(double t) const {
    const auto half = [](double p) { return (whole(p * 2) + 1) / 2 - p; };
    switch (settings_.mode) {
    case FunctionSettings::Burst:
        return run(t).next;
    case FunctionSettings::Sweep: {
        const Run r = run(t);
        return r.on && r.since < settings_.seconds / 2 ? t + settings_.seconds / 2 - r.since : r.next;
    }
    case FunctionSettings::Plain:
        return t + half(cycles(t)) / settings_.hertz;
    default:
        return t + half(settings_.rate * (t - epoch_)) / settings_.rate;
    }
}

} // namespace theseus
