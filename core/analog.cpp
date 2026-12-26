// SPDX-License-Identifier: AGPL-3.0-or-later
#include "analog.h"

#include <algorithm>
#include <utility>

namespace theseus::analog {

const double kZero = 0;

namespace {

// TR-BDF2: a trapezoidal stage up to this part of the step, then a backward difference to its end.
const double kGamma = 2 - std::sqrt(2.0);
const double kA1 = 1 / (kGamma * (2 - kGamma)), kA2 = (1 - kGamma) * (1 - kGamma) / (kGamma * (2 - kGamma));
const double kError = 2 * (-3 * kGamma * kGamma + 4 * kGamma - 2) / (12 * (2 - kGamma));

constexpr double kGmin = 1e-12;      // from every node to the reference, so that none is undefined
constexpr double kJump = 1e-12;      // length of the step across a jump, which counts as no time at all
constexpr double kShortest = 1e-12;
constexpr double kAfter = 2e-12; // sources are asked for their voltage right after a corner, not at it
constexpr double kLongest = 5e-3;
constexpr int kMany = 16; // nodes from which the zeros of the matrix are worth the trouble
constexpr int kRounds = 8; // a step that needs more is better made shorter
constexpr double kAbsolute = 3e-4, kRelative = 3e-4; // error allowed for each step, in volts

} // namespace

double Detector::excess(const Island &island, const std::vector<double> &x) const {
    (void)island;
    auto v = [&](const Terminal &t) { return (t.node < 0 ? 0 : x[t.node]) + *t.offset; };
    const double base = v(low);
    const double span = v(high) - base, side = hysteresis + wide * span;
    return v(a) - base - volts - fraction * span + (state ? side : -side);
}

void Island::prepare() {
    const auto n = static_cast<std::size_t>(nodes);
    x.assign(n, 0);
    x0_ = x1_ = best_ = f_ = trend_ = x;
    jacobian_.assign(n * n, 0);
    lu_ = jacobian_;
    pivot_.assign(n, 0);
    used_.assign(n * n, 0);
    order_.clear();
    linear_ = true;
    int state_node = -1; // the one node that the capacitors touch, or -2 when there are more
    bool flux = false;
    for (Device *d : devices) {
        const std::size_t had = reactances_.size();
        d->setup(*this);
        linear_ &= d->linear();
        moves_ |= std::isfinite(d->max_step(0));
        for (std::size_t i = had; i < reactances_.size(); i++)
            flux |= reactances_[i]->flux;
        if (reactances_.size() > had)
            for (const Terminal *t : d->terminals())
                if (t->node >= 0)
                    state_node = state_node == -1 || state_node == t->node ? t->node : -2;
    }
    single_ = linear_ && !moves_ && !flux && !reactances_.empty() && state_node >= 0;
    q_end_.assign(reactances_.size(), 0);
}

double Island::charge(Reactance &r, double q, double c, double &g) const {
    r.q = q;
    r.slope = c;
    switch (phase_) {
    case Static:
        g = 0;
        return r.i = 0;
    case Start:
        r.i = alpha_ * (q - r.q0);
        break;
    case First:
        r.i = alpha_ * (q - r.q0) - r.i0;
        break;
    case Second:
        r.i = alpha_ * (q - kA1 * r.q1 + kA2 * r.q0);
        break;
    }
    g = alpha_ * c;
    return r.i;
}

double Island::flux(Reactance &r, double v, double &g) const {
    r.i = v;
    switch (phase_) {
    case Static:
        r.q = r.q0;
        g = 0;
        return r.q;
    case Start:
        r.q = r.q0 + v / alpha_;
        break;
    case First:
        r.q = r.q0 + (v + r.i0) / alpha_;
        break;
    case Second:
        r.q = kA1 * r.q1 - kA2 * r.q0 + v / alpha_;
        break;
    }
    g = 1 / alpha_;
    return r.q;
}

namespace {
// Calls f.template operator()<N>() with N the number of nodes, or 0 for more than the dense solver usually has.
// With N known the compiler unrolls the loops over the nodes of small islands.
template <int N = 1, class F> auto by_size(int n, F &&f) {
    if constexpr (N < kMany) {
        if (n == N)
            return f.template operator()<N>();
        return by_size<N + 1>(n, f);
    } else {
        return f.template operator()<0>();
    }
}

// A product that the compiler cannot fuse with the subtraction that follows: rounded on its own, it gives
// substitute() the same results for every size of island, unrolled or not.
inline double apart(double p) {
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
    asm("" : "+x"(p));
#elif defined(__GNUC__) && defined(__aarch64__)
    asm("" : "+w"(p));
#endif
    return p;
}
} // namespace

bool Island::factor() {
    return by_size(nodes, [this]<int N>() { return factor<N>(); });
}

template <int N> bool Island::factor() {
    const int n = N ? N : nodes;
    lu_ = jacobian_;
    // The largest entry of each column, before any rows move.
    column_max_.assign(n, 0);
    for (int r = 0; r < n; r++) {
        const double *row = &jacobian_[r * n];
        for (int c = 0; c < n; c++)
            column_max_[c] = std::max(column_max_[c], std::abs(row[c]));
    }
    double *const lu = lu_.data();
    for (int k = 0; k < n; k++) {
        int best = k;
        for (int r = k + 1; r < n; r++)
            if (std::abs(lu[r * n + k]) > std::abs(lu[best * n + k]))
                best = r;
        // Parts that only capacitors tie to the rest leave a pivot that is nothing but rounding errors,
        // because their conductances to anywhere vanish beside those of the capacitors. A tiny
        // conductance in its place keeps their common voltage where it is.
        const double least = std::max(1e-30, column_max_[k] * 1e-13);
        if (!(std::abs(lu[best * n + k]) > least)) {
            best = k;
            lu[k * n + k] = least;
        }
        pivot_[k] = best;
        if (best != k)
            std::swap_ranges(lu + k * n, lu + k * n + n, lu + best * n);
        const double *__restrict mine = lu + k * n;
        const double inverse = 1 / mine[k];
        for (int r = k + 1; r < n; r++) {
            double *__restrict row = lu + r * n;
            const double m = row[k];
            if (m == 0)
                continue;
            const double factor = row[k] = m * inverse;
            for (int c = k + 1; c < n; c++)
                row[c] -= factor * mine[c];
        }
    }
    return true;
}

void Island::substitute(std::vector<double> &b) const {
    by_size(nodes, [&]<int N>() { substitute<N>(b); });
}

template <int N> void Island::substitute(std::vector<double> &b) const {
    const int n = N ? N : nodes;
    for (int k = 0; k < n; k++)
        if (pivot_[k] != k)
            std::swap(b[k], b[pivot_[k]]);
    for (int r = 1; r < n; r++)
        for (int c = 0; c < r; c++)
            b[r] -= apart(lu_[r * n + c] * b[c]);
    for (int r = n - 1; r >= 0; r--) {
        for (int c = r + 1; c < n; c++)
            b[r] -= apart(lu_[r * n + c] * b[c]);
        b[r] /= lu_[r * n + r];
    }
}

// Takes the node with the fewest neighbours each time, and joins those with each other.
void Island::plan() {
    const int n = nodes;
    std::vector<std::vector<std::uint8_t>> near(n, std::vector<std::uint8_t>(n, 0));
    places_.clear(), copies_.clear(), filled_.clear(), after_.clear(), first_after_.assign(1, 0);
    for (int r = 0; r < n; r++)
        for (int c = 0; c < n; c++)
            if (used_[r * n + c] || r == c)
                places_.push_back(r * n + c), near[r][c] = near[c][r] = 1;
    std::vector<int> place(n, -1);
    std::vector<std::vector<int>> touched;
    for (int k = 0; k < n; k++) {
        int best = -1, fewest = n + 1;
        for (int i = 0; i < n; i++)
            if (place[i] < 0)
                if (const int d = static_cast<int>(std::count(near[i].begin(), near[i].end(), 1)); d < fewest)
                    best = i, fewest = d;
        place[best] = k;
        order_.push_back(best);
        auto &mine = touched.emplace_back();
        for (int i = 0; i < n; i++)
            if (near[best][i] && i != best)
                mine.push_back(i);
        for (const int a : mine) {
            for (const int b : mine)
                near[a][b] = 1;
            near[a][best] = 0;
        }
    }
    for (const int p : places_)
        copies_.emplace_back(p, place[p / n] * n + place[p % n]);
    for (int k = 0; k < n; k++) {
        filled_.push_back(k * n + k);
        auto &mine = touched[k];
        for (int &i : mine)
            i = place[i];
        std::sort(mine.begin(), mine.end());
        for (const int i : mine)
            filled_.push_back(k * n + i), filled_.push_back(i * n + k);
        after_.insert(after_.end(), mine.begin(), mine.end());
        first_after_.push_back(static_cast<int>(after_.size()));
    }
    sorted_.assign(n, 0);
}

bool Island::factor_sparse() {
    const int n = nodes;
    if (order_.empty())
        plan();
    for (const int p : filled_)
        lu_[p] = 0;
    for (const auto &[from, to] : copies_)
        lu_[to] = jacobian_[from];
    for (int k = 0; k < n; k++) {
        const int *begin = after_.data() + first_after_[k], *end = after_.data() + first_after_[k + 1];
        const double *mine = &lu_[k * n];
        const double p = mine[k];
        double largest = 1e-30;
        for (const int *r = begin; r < end; r++)
            largest = std::max(largest, std::abs(lu_[*r * n + k]));
        if (!(std::abs(p) > 1e-3 * largest))
            return false;
        const double inverse = 1 / p;
        for (const int *r = begin; r < end; r++) {
            double *row = &lu_[*r * n];
            if (row[k] == 0)
                continue;
            const double factor = row[k] *= inverse;
            for (const int *c = begin; c < end; c++)
                row[*c] -= factor * mine[*c];
        }
    }
    return true;
}

void Island::substitute_sparse(std::vector<double> &b) const {
    const int n = nodes;
    double *s = sorted_.data();
    const int *after = after_.data();
    for (int k = 0; k < n; k++)
        s[k] = b[order_[k]];
    for (int k = 0; k < n; k++)
        for (int i = first_after_[k]; i < first_after_[k + 1]; i++)
            s[after[i]] -= lu_[after[i] * n + k] * s[k];
    for (int k = n - 1; k >= 0; k--) {
        for (int i = first_after_[k]; i < first_after_[k + 1]; i++)
            s[k] -= lu_[k * n + after[i]] * s[after[i]];
        s[k] /= lu_[k * n + k];
    }
    for (int k = 0; k < n; k++)
        b[order_[k]] = s[k];
}

bool Island::newton(int limit, double gmin, double most) {
    const int n = nodes;
    for (int round = 0; round < limit; round++) {
        iterations++;
        again_ = false;
        std::fill(f_.begin(), f_.end(), 0);
        if (order_.empty())
            std::fill(jacobian_.begin(), jacobian_.end(), 0);
        else
            for (const int p : places_)
                jacobian_[p] = 0;
        for (int i = 0; i < n; i++) {
            jacobian_[i * n + i] = gmin;
            f_[i] = gmin * x[i];
        }
        for (Device *d : devices)
            d->load(*this);
        const bool reuse = linear_ && factored_for_ == alpha_ && gmin == kGmin;
        if (!reuse) {
            sparse_ = n >= kMany && factor_sparse();
            if (!sparse_ && !factor())
                return false;
            factored_for_ = gmin == kGmin ? alpha_ : -1;
        }
        sparse_ ? substitute_sparse(f_) : substitute(f_);
        bool settled = !again_;
        if (std::isfinite(most)) {
            double largest = 0;
            for (double d : f_)
                largest = std::max(largest, std::abs(d));
            if (largest > most && std::isfinite(largest))
                for (double &d : f_)
                    d *= most / largest;
        }
        for (int i = 0; i < n; i++) {
            if (!(std::abs(f_[i]) < 1e12))
                return false;
            settled &= std::abs(f_[i]) < 1e-5 + 1e-4 * std::abs(x[i]);
            x[i] -= f_[i];
        }
        // A linear circuit is solved by the first round. What follows needs the currents at its result.
        if (settled)
            return true;
    }
    return false;
}

bool Island::solve() {
    best_ = x;
    if (newton(40, kGmin))
        return true;
    // Conductances to the reference make it easier; they are taken away little by little.
    x = best_;
    for (double g = 1e-2; g > kGmin; g *= 0.1)
        if (!newton(60, g))
            break;
    if (newton(100, kGmin))
        return true;
    x = best_;
    if (newton(200, kGmin, 2))
        return true;
    x = best_;
    return false;
}

// ---------------------------------------------------------------- analyses

bool Island::rest() {
    at_rest = true;
    phase_ = Static;
    alpha_ = 0;
    factored_for_ = -1;
    exact_ = false;
    return solve();
}

// Every device but an inductor gives a Jacobian that is g + alpha * c, because its reactances go through
// charge(). The same with alpha = j * omega is the small-signal model at that angular frequency.
void Island::linearize(Device &source) {
    const auto n = static_cast<std::size_t>(nodes);
    Linear &m = linear_model_;
    m = {};
    std::complex<double> y;
    for (Device *d : devices)
        if (d->admittance(1.0, y))
            m.own.push_back(d);
    auto jacobian_at = [&](double alpha) {
        phase_ = Start;
        alpha_ = alpha;
        std::fill(jacobian_.begin(), jacobian_.end(), 0);
        std::fill(f_.begin(), f_.end(), 0);
        for (Device *d : devices)
            if (std::find(m.own.begin(), m.own.end(), d) == m.own.end())
                d->load(*this);
        return jacobian_;
    };
    const std::vector<double> plus = jacobian_at(1), minus = jacobian_at(-1);
    m.g.resize(n * n);
    m.c.resize(n * n);
    for (std::size_t i = 0; i < n * n; i++) {
        m.g[i] = (plus[i] + minus[i]) / 2;
        m.c[i] = (plus[i] - minus[i]) / 2;
    }
    for (std::size_t i = 0; i < n; i++)
        m.g[i * n + i] += kGmin;
    // What 1 V more at the source does to the currents: its conductance is in g already.
    phase_ = Static;
    alpha_ = 0;
    const double held = source.held();
    auto currents_for = [&](double volts) {
        source.hold(volts);
        std::fill(f_.begin(), f_.end(), 0);
        source.load(*this);
        return f_;
    };
    const std::vector<double> before = currents_for(held), after = currents_for(held + 1);
    source.hold(held);
    m.b.resize(n);
    for (std::size_t i = 0; i < n; i++)
        m.b[i] = before[i] - after[i];
}

std::vector<std::complex<double>> Island::respond(double hertz) const {
    using Complex = std::complex<double>;
    const auto n = static_cast<std::size_t>(nodes);
    const Linear &m = linear_model_;
    const double w = 2 * M_PI * hertz;
    std::vector<Complex> a(n * n), x(m.b.begin(), m.b.end());
    for (std::size_t i = 0; i < n * n; i++)
        a[i] = {m.g[i], w * m.c[i]};
    for (Device *d : m.own) {
        Complex y;
        d->admittance({0, w}, y);
        const std::vector<Terminal *> t = d->terminals();
        const int p = t[0]->node, q = t[1]->node;
        if (p >= 0)
            a[p * n + p] += y;
        if (q >= 0)
            a[q * n + q] += y;
        if (p >= 0 && q >= 0)
            a[p * n + q] -= y, a[q * n + p] -= y;
    }
    for (std::size_t k = 0; k < n; k++) { // Gauss with partial pivoting: islands are small
        std::size_t best = k;
        for (std::size_t r = k + 1; r < n; r++)
            if (std::abs(a[r * n + k]) > std::abs(a[best * n + k]))
                best = r;
        if (best != k) {
            std::swap_ranges(&a[k * n], &a[k * n] + n, &a[best * n]);
            std::swap(x[k], x[best]);
        }
        if (std::abs(a[k * n + k]) < 1e-30)
            a[k * n + k] = 1e-30;
        for (std::size_t r = k + 1; r < n; r++) {
            const Complex factor = a[r * n + k] / a[k * n + k];
            if (factor == Complex{})
                continue;
            for (std::size_t c = k; c < n; c++)
                a[r * n + c] -= factor * a[k * n + c];
            x[r] -= factor * x[k];
        }
    }
    for (std::size_t k = n; k-- > 0;) {
        for (std::size_t c = k + 1; c < n; c++)
            x[k] -= a[k * n + c] * x[c];
        x[k] /= a[k * n + k];
    }
    return x;
}

std::vector<std::pair<const Terminal *, double>> Island::currents(Device &d) {
    std::vector<std::pair<const Terminal *, double>> list;
    recording_ = &list;
    std::fill(f_.begin(), f_.end(), 0);
    d.load(*this);
    recording_ = nullptr;
    return list;
}

// One short step with a method that forgets the currents before the jump.
bool Island::restart() {
    factored_for_ = -1; // a switch or a value may have changed
    time = t0_ + kAfter;
    if (is_static()) {
        phase_ = Static;
        alpha_ = 0;
    } else {
        phase_ = Start;
        alpha_ = 1 / kJump;
    }
    exact_ = false;
    const bool good = solve();
    if (!good) {
        failures++;
        stand_still();
    }
    for (Reactance *r : reactances_) {
        r->q0 = r->q;
        r->i0 = r->i;
    }
    x0_ = x;
    std::fill(trend_.begin(), trend_.end(), 0);
    h_ = 0;
    wanted_ = std::min(wanted_, 1e-6);
    find_crossings();
    return good;
}

// The attempt may have left anything in the voltages and charges, so nothing of it is used. One simple
// step from the last good state, with all the help there is; and if that fails, everything stays as it was.
void Island::endure(double h) {
    h_ = h;
    time = t0_ + h;
    phase_ = Start;
    alpha_ = 1 / h;
    x = x0_;
    const bool good = solve();
    if (!good || std::any_of(x.begin(), x.end(), [](double v) { return std::abs(v) > 1e7; }))
        stand_still();
    x1_ = x;
}

void Island::stand_still() {
    x = best_;
    for (Reactance *r : reactances_) {
        r->q = r->q0;
        r->i = 0;
    }
}

bool Island::attempt(double h) {
    h_ = h;
    exact_ = false;
    // The guess continues the last step.
    const double ahead = std::min(kGamma * h / last_h_, 2.0);
    for (int i = 0; i < nodes; i++)
        x[i] = x0_[i] + trend_[i] * ahead;
    phase_ = First;
    alpha_ = 2 / (kGamma * h);
    time = t0_ + kGamma * h;
    if (!newton(kRounds, kGmin))
        return false;
    for (Reactance *r : reactances_) {
        r->q1 = r->q;
        r->i1 = r->i;
    }
    x1_ = x;
    for (int i = 0; i < nodes; i++)
        x[i] += (x[i] - x0_[i]) * ((1 - kGamma) / kGamma);
    phase_ = Second;
    time = t0_ + h;
    return newton(kRounds, kGmin);
}

double Island::step(double limit) {
    double corner = INFINITY, longest = kLongest;
    for (const Device *d : devices) {
        corner = std::min(corner, d->next_corner(t0_ + kAfter) - t0_ - 1e-12);
        longest = std::min(longest, d->max_step(t0_ + kAfter));
    }
    if (double h; exponential(std::min(limit, longest), corner, h))
        return h;
    const double most = std::max(std::min({limit, longest, corner}), shortest_);
    double h = std::min(wanted_, most);
    bool solved = true;
    for (int tries = 0;; tries++) {
        const bool good = attempt(h);
        double error = 0;
        if (good)
            for (const Reactance *r : reactances_) {
                const double lost = kError * h *
                                    (r->i0 / kGamma - r->i1 / (kGamma * (1 - kGamma)) + r->i / (1 - kGamma));
                const double size = std::max(std::abs(r->q), std::abs(r->q0));
                // In volts, or in amperes for an inductor.
                const double allowed = (r->flux ? 1e-6 + kRelative * size * r->slope
                                                : kAbsolute + kRelative * size / r->slope) * r->tolerance;
                error = std::max(error, std::abs(lost) * (r->flux ? r->slope : 1 / r->slope) / allowed);
            }
        if ((!good || error > 2) && h > shortest_ * 1.01 && tries < 60) {
            rejected++;
            if (!good) {
                growth_ = 1.2;
                // Where this goes on and on, such as at a chip with open supply pins, get over it.
                if (h < 1e-10 && ++crawling_ > 300)
                    shortest_ = std::min(shortest_ * 2, 1e-6);
            }
            h = std::max(h * (good ? std::max(0.1, 0.8 / std::cbrt(error)) : 0.125), shortest_);
            continue;
        }
        if (!good) {
            failures++;
            solved = false;
            shortest_ = std::min(shortest_ * 4, 1e-6); // or time would stand still
            endure(h);
        } else {
            if (h > 1e-9 && crawling_ > 0)
                crawling_--;
            if (crawling_ == 0)
                shortest_ = std::max(shortest_ / 2, kShortest);
        }
        wanted_ = std::clamp(h * std::clamp(0.9 / std::cbrt(std::max(error, 1e-6)), 0.2, growth_), shortest_, kLongest);
        growth_ = std::min(growth_ * 1.5, 4.0);
        break;
    }
    steps++;

    // Detectors want the step to end where they switch. Without a solution there is no such moment.
    const double keep = wanted_;
    for (int tries = 0; solved && tries < 8 && h > 3 * kShortest; tries++) {
        double first = 1;
        for (const Detector *d : detectors) {
            if (!d->fine)
                continue;
            const double sign = d->state ? -1 : 1;
            const double a = sign * d->excess(*this, x0_), b = sign * d->excess(*this, x1_),
                         c = sign * d->excess(*this, x);
            if (a >= 0 || (b < 0 && c < 0))
                continue;
            // A parabola through the three points, searched by halving.
            auto curve = [&](double s) {
                const double g = kGamma;
                return a * (s - g) * (s - 1) / g + b * s * (s - 1) / (g * (g - 1)) + c * s * (s - g) / (1 - g);
            };
            double from = 0, to = b >= 0 ? kGamma : 1;
            for (int i = 0; i < 40; i++) {
                const double middle = (from + to) / 2;
                (curve(middle) < 0 ? from : to) = middle;
            }
            first = std::min(first, to);
        }
        if (first > 0.995)
            break;
        const double shorter = std::max(h * first * 1.001 + 1e-12, kShortest);
        if (shorter >= h)
            break;
        h = shorter;
        if (!attempt(h)) {
            endure(h);
            break;
        }
    }
    wanted_ = std::max(keep, h);
    corner_ = h >= corner * (1 - 1e-9);
    find_crossings();
    return h;
}

void Island::step_exactly(double h) {
    corner_ = false;
    if (exact_) {
        follow(std::max(h, kShortest));
        find_crossings();
        return;
    }
    const double keep = wanted_;
    if (!attempt(std::max(h, kShortest)))
        endure(h_);
    wanted_ = keep;
    find_crossings();
}

bool Island::exponential(double limit, double corner, double &h) {
    if (!single_ || std::isfinite(corner))
        return false;
    auto total = [&](double Reactance::*q) {
        double sum = 0;
        for (const Reactance *r : reactances_)
            sum += r->*q;
        return sum;
    };
    // Where it ends: the capacitors carry no current.
    phase_ = Static;
    alpha_ = 0;
    time = t0_ + kAfter;
    x = x0_;
    if (!newton(kRounds, kGmin))
        return false;
    x_end_ = x;
    for (std::size_t i = 0; i < reactances_.size(); i++)
        q_end_[i] = reactances_[i]->q;
    const double q_end = total(&Reactance::q), q0 = total(&Reactance::q0), c = total(&Reactance::slope);
    // How fast. One backward difference of length h gives (q - q0) / h = (q_end - q) / tau, exactly for a
    // straight line; a length near tau keeps the numbers apart.
    tau_ = 0;
    if (std::abs(q_end - q0) > 1e-9 * c) { // more than a nanovolt to go
        double length = tau_guess_;
        for (int tries = 0; tries < 3; tries++) {
            phase_ = Start;
            alpha_ = 1 / length;
            x = x0_;
            if (!newton(kRounds, kGmin))
                return false;
            const double q = total(&Reactance::q);
            tau_ = length * (q_end - q) / (q - q0);
            if (!(tau_ > 0) || !std::isfinite(tau_))
                return false;
            if (tau_ < length * 1e3 && tau_ > length * 1e-3)
                break;
            length = tau_;
        }
        tau_guess_ = tau_;
    }
    // The first detector to switch ends the step, on the next whole picosecond.
    h = limit;
    for (const Detector *d : detectors) {
        if (!d->fine || tau_ <= 0)
            continue;
        const double sign = d->state ? -1 : 1;
        const double from = sign * d->excess(*this, x0_), to = sign * d->excess(*this, x_end_);
        if (from >= 0 || to < 0)
            continue;
        const double at = -tau_ * std::log(to / (to - from)); // where to + (from - to) e^(-t / tau) is 0
        h = std::min(h, std::ceil(at * 1e12 + 1e-3) * 1e-12);
    }
    follow(std::max(h, kShortest));
    exact_ = true;
    corner_ = false;
    steps++;
    find_crossings();
    return true;
}

void Island::follow(double h) {
    h_ = h;
    const double e = tau_ > 0 ? std::exp(-h / tau_) : 0, e1 = tau_ > 0 ? std::exp(-kGamma * h / tau_) : 0;
    for (int i = 0; i < nodes; i++) {
        x1_[i] = x_end_[i] + (x0_[i] - x_end_[i]) * e1;
        x[i] = x_end_[i] + (x0_[i] - x_end_[i]) * e;
    }
    for (std::size_t i = 0; i < reactances_.size(); i++) {
        Reactance &r = *reactances_[i];
        r.q1 = q_end_[i] + (r.q0 - q_end_[i]) * e1;
        r.q = q_end_[i] + (r.q0 - q_end_[i]) * e;
        r.i1 = tau_ > 0 ? (q_end_[i] - r.q1) / tau_ : 0;
        r.i = tau_ > 0 ? (q_end_[i] - r.q) / tau_ : 0;
    }
    time = t0_ + h;
}

void Island::find_crossings() {
    crossed.clear();
    for (Detector *d : detectors) {
        const double over = d->excess(*this, x);
        if (d->state ? over < 0 : over >= 0)
            crossed.push_back(d);
    }
}

void Island::commit() {
    t0_ += h_;
    time = t0_;
    for (Reactance *r : reactances_) {
        r->q0 = r->q;
        r->i0 = r->i;
    }
    // How the last part of the step moved, for the next guess.
    for (int i = 0; i < nodes; i++)
        trend_[i] = (x[i] - x1_[i]) / (1 - kGamma);
    last_h_ = h_;
    x0_ = x;
    const double dt = h_;
    h_ = 0;
    for (Device *d : devices)
        d->elapse(*this, dt);
}

void Island::pass(double t) {
    const double dt = t - t0_;
    if (dt <= 0)
        return;
    t0_ = time = t;
    for (Device *d : devices)
        d->elapse(*this, dt);
}

double Island::at(const Terminal &t, double s) const {
    if (t.node < 0)
        return *t.offset;
    if (h_ <= 0 || s >= 1)
        return (h_ <= 0 ? x0_ : x)[t.node] + *t.offset;
    if (exact_)
        return x_end_[t.node] + (x0_[t.node] - x_end_[t.node]) * (tau_ > 0 ? std::exp(-s * h_ / tau_) : 0) + *t.offset;
    const double a = x0_[t.node], b = x1_[t.node], c = x[t.node], g = kGamma;
    return (s < g ? a + (b - a) * s / g : b + (c - b) * (s - g) / (1 - g)) + *t.offset;
}

} // namespace theseus::analog
