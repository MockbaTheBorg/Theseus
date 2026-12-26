// SPDX-License-Identifier: AGPL-3.0-or-later
#include "analog_devices.h"

#include <algorithm>

namespace theseus::analog {

namespace {

// tanh and its derivative.
struct Smooth {
    double value, slope;
};
Smooth soft_limit(double x) {
    const double t = std::tanh(x);
    return {t, 1 - t * t};
}
// max(x, 0) with a round corner of the given size.
Smooth soft_positive(double x, double size) {
    const double u = x / size;
    if (u > 35)
        return {x, 1};
    if (u < -35)
        return {0, 0};
    return {size * std::log1p(std::exp(u)), 1 / (1 + std::exp(-u))};
}

} // namespace

// ---------------------------------------------------------------- passive parts

Resistor::Resistor(Terminal a, Terminal b, double ohms, double watts)
    : a(a), b(b), ohms(ohms) {
    heat.limit = watts;
}

void Resistor::load(Island &i) {
    const double g = 1 / std::max(ohms, 1e-3);
    i.branch(a, b, g * i.v(a, b), g);
}

void Resistor::elapse(Island &i, double dt) {
    const double v = i.v(a, b);
    if (heat.add(v * v / std::max(ohms, 1e-3), dt))
        complain("overheat", "gets more power than it is made for");
}

double Driver::amperes(const Island &i, double &g) const {
    g = 0;
    if (state == Off)
        return 0;
    const double vl = i.v(low), vh = i.v(high), v = i.v(pin);
    double better = 1;
    if (supply_exponent) {
        const double ratio = std::clamp((vh - vl) / 5, 0.2, 4.0); // the supply hardly ever changes
        if (ratio != known_ratio_ || supply_exponent != known_exponent_) {
            known_ratio_ = ratio, known_exponent_ = supply_exponent;
            known_better_ = std::pow(ratio, supply_exponent);
        }
        better = known_better_;
    }
    switch (state) {
    case Low:
        g = better / low_ohms;
        return g * (v - vl - low_volts);
    case High:
        g = better / high_ohms;
        return g * (v - vh + high_drop);
    case WeakLow:
    case WeakHigh:
        g = 1 / 47e3;
        return g * (v - (state == WeakLow ? vl : vh));
    default: // half way
        g = better / high_ohms;
        return g * (v - (vl + vh) / 2);
    }
}

void Driver::load(Island &i) {
    double g;
    const double current = amperes(i, g);
    // What goes into the pin comes out of the supply that it is connected to inside.
    const bool up = state == High || state == WeakHigh;
    const Terminal &other = up ? high : low;
    i.branch(pin, other, current, g);
}

void Driver::elapse(Island &i, double dt) {
    double g;
    const double current = amperes(i, g);
    const bool bad = (state == Low && current > max_low) || (state == High && -current > max_high);
    over_ = bad ? over_ + dt : 0;
    if (over_ > 1e-6) // charging a capacitor for a moment is normal
        complain("overcurrent", "an output gives more current than the datasheet allows");
    if (i.v(pin, low) > stands * 1.02)
        complain("overvoltage", "an output gets more voltage than it survives");
}

void InputLoad::load(Island &i) {
    const double v = i.v(pin, low);
    if (ohms > 0) {
        const Smooth s = soft_positive(volts - v, 0.05);
        i.branch(pin, low, -s.value / ohms, s.slope / ohms);
    }
    if (!quiet_) {
        constexpr double kFarads = 5e-12;
        double g;
        const double current = i.charge(q_, kFarads * v, kFarads, g);
        i.branch(pin, low, current, g);
    }
}

namespace {
constexpr double kClampVolts = 0.65, kClampOhms = 25;
}

void Clamps::load(Island &i) {
    const Smooth up = soft_positive(i.v(pin, high) - kClampVolts, 0.05);
    i.branch(pin, high, up.value / kClampOhms, up.slope / kClampOhms);
    const Smooth down = soft_positive(i.v(low, pin) - kClampVolts, 0.05);
    i.branch(pin, low, -down.value / kClampOhms, down.slope / kClampOhms);
}

void Clamps::elapse(Island &i, double dt) {
    const double beyond = std::max(i.v(pin, high), i.v(low, pin)) - kClampVolts;
    over_ = beyond > 0.02 * kClampOhms ? over_ + dt : 0;
    if (over_ > 1e-6)
        complain("input-current", "the protection diodes of an input get more than 20 mA");
}

void Capacitor::load(Island &i) {
    const double v = i.v(a, b);
    double g;
    const double current = i.charge(q_, farads * v, farads, g);
    i.branch(a, b, current, g);
}

void Capacitor::elapse(Island &i, double) {
    const double v = i.v(a, b);
    if (polar && v < -1)
        complain("reversed", "is an electrolytic capacitor connected the wrong way round. A real one may burst");
    else if (std::abs(v) > max_volts)
        complain("overvoltage", "gets more voltage than it is made for");
}

void Resonance::load(Island &i) {
    const double v = i.v(a, b);
    double g, gc;
    const double held = i.flux(flux_, 0, g);               // flux(u) = held + g * u
    const double back = i.charge(charge_, 0, farads, gc);  // amperes(q) = back + q * gc / farads
    if (g == 0) { // at rest. A millivolt beside it, or an oscillator would never start without noise
        i.charge(charge_, farads * (v + 1e-3), farads, gc);
        flux_.slope = 1 / henries;
        return;
    }
    const double elastance = 1 / gc;
    // v = ohms * amperes + (henries * amperes - held) / g + elastance * (amperes - back)
    const double all = 1 / (ohms + henries / g + elastance);
    const double amperes = (v + held / g + elastance * back) * all;
    i.flux(flux_, (henries * amperes - held) / g, g);
    flux_.slope = 1 / henries;
    i.charge(charge_, (amperes - back) * farads / gc, farads, gc);
    i.branch(a, b, amperes, all);
}

bool Inductor::admittance(std::complex<double> s, std::complex<double> &y) const {
    y = 1.0 / (ohms + s * henries) + 1 / (20 * std::sqrt(henries / 10e-12)); // with the loss of load()
    return true;
}

void Inductor::load(Island &i) {
    // With the resistance of its wire in series: v = amperes * ohms + d(flux)/dt.
    const double v = i.v(a, b);
    double g;
    // flux(u) = held + g * u for the voltage u across the ideal part.
    const double held = i.flux(flux_, 0, g);
    const double u = (v - ohms * held / henries) / (1 + ohms * g / henries);
    const double f = i.flux(flux_, u, g);
    flux_.slope = 1 / henries;
    amperes_ = f / henries;
    double slope = g / henries / (1 + ohms * g / henries);
    if (g == 0) // nothing moves: only the wire is left
        slope = 1 / std::max(ohms, 1e-3), amperes_ = v * slope;
    // The core takes a little too. Without that a coil that nothing holds rings for ever with the few
    // picofarads of the parts around it. The loss is small at the frequencies that coils are used for.
    if (henries != loss_henries_) {
        loss_henries_ = henries;
        loss_ = 1 / (20 * std::sqrt(henries / 10e-12));
    }
    const double loss = loss_;
    i.branch(a, b, amperes_ + v * loss, slope + loss);
}

// ---------------------------------------------------------------- junctions

double Junction::exp(double x, double &slope, double most) {
    if (x > most) {
        const double top = std::exp(most);
        slope = top;
        return top * (1 + x - most);
    }
    return slope = std::exp(x);
}

// As in SPICE: above the critical voltage the current, not the voltage, may grow by a factor only.
double Junction::limit(Island &island, double v) {
    const double nvt = n * kVt;
    if (is != known_is || n != known_n) { // a logarithm is worth keeping
        known_is = is, known_n = n;
        critical = nvt * std::log(nvt / (std::sqrt(2.0) * is));
    }
    double out = v;
    if (v > critical && std::abs(v - last) > 2 * nvt) {
        if (last > 0) {
            const double arg = 1 + (v - last) / nvt;
            out = arg > 0 ? last + nvt * std::log(arg) : critical;
        } else {
            out = nvt * std::log(std::max(v / nvt, 1.0));
        }
        if (std::abs(out - v) > 1e-9)
            island.unsettled();
    }
    return last = out;
}

Diode::Diode(Terminal anode, Terminal cathode, const Model &model) : a(anode), k(cathode), m(model) {
    j_.is = m.is;
    j_.n = m.n;
    heat_.limit = m.watts;
    current_.limit = m.max_amperes;
}

void Diode::load(Island &i) {
    const double rs = std::max(m.rs, 1e-3);
    i.branch(a, inner, i.v(a, inner) / rs, 1 / rs);
    const double v = i.v(inner, k);
    double slope, current, g;
    const double nvt = m.n * kVt;
    if (m.breakdown > 0 && v < -m.breakdown / 2) {
        // The same curve in the other direction, starting near the breakdown voltage.
        const double tv = 1.2 * kVt, turn = m.breakdown - tv * std::log(5e-3 / 1e-9); // 5 mA at the nominal voltage
        Junction &j = j_;
        Junction reverse{1e-9, 1.2, j.last < 0 ? -j.last - turn : 0};
        const double limited = reverse.limit(i, -v - turn);
        j.last = -(limited + turn);
        const double e = Junction::exp(limited / tv, slope);
        current = -1e-9 * e - m.is;
        g = 1e-9 * slope / tv;
        current += g * (v - j.last);
    } else {
        const double limited = j_.limit(i, v);
        const double e = Junction::exp(limited / nvt, slope);
        current = m.is * (e - 1);
        g = m.is * slope / nvt;
        current += g * (v - limited);
    }
    amperes = current;
    if (quiet_) {
        i.branch(inner, k, current, g);
        return;
    }
    double gc;
    const double stored = m.tt * std::max(current, 0.0) + m.cj * v;
    const double ic = i.charge(q_, stored, m.cj + (current > 0 ? m.tt * g : 0), gc);
    i.branch(inner, k, current + ic, g + gc);
}

void Diode::elapse(Island &i, double dt) {
    if (amperes > 0)
        charge += amperes * dt;
    if (heat_.add(std::abs(amperes * i.v(a, k)), dt))
        complain("overheat", "gets more power than it is made for");
    if (current_.add(std::abs(amperes), dt))
        complain("overcurrent", m.light ? "gets more current than its maximum. A larger series resistor helps"
                                        : "gets more current than it is made for");
}

void Bjt::load(Island &i) {
    const double vbe = sign * i.v(b, e), vbc = sign * i.v(b, c);
    be_.is = bc_.is = m.is;
    const double ube = be_.limit(i, vbe), ubc = bc_.limit(i, vbc);
    double s;
    if (m.is != most_is_) { // beyond a thousand amperes it is only a resistance
        most_is_ = m.is;
        most_ = std::log(1e3 / m.is);
    }
    const double most = most_;
    const double ef = Junction::exp(ube / kVt, s, most), gf = m.is * s / kVt, fwd = m.is * (ef - 1);
    const double er = Junction::exp(ubc / kVt, s, most), gr = m.is * s / kVt, rev = m.is * (er - 1);

    // Base charge: Early effect and high injection.
    const double q1i = std::max(1 - ubc / m.vaf, 0.2), q1 = 1 / q1i;
    const double dq1 = q1i > 0.2 ? q1 * q1 / m.vaf : 0; // by vbc
    const double root = std::sqrt(1 + 4 * std::max(fwd, 0.0) / m.ikf);
    const double qb = q1 * (1 + root) / 2;
    const double dqb_f = q1 * (fwd > 0 ? gf / (m.ikf * root) : 0), dqb_r = dq1 * (1 + root) / 2;
    const double it = (fwd - rev) / qb;
    const double it_f = (gf - it * dqb_f) / qb, it_r = (-gr - it * dqb_r) / qb;

    // Base current, with the breakdown of the emitter junction.
    double ibe = fwd / m.bf, g_be = gf / m.bf;
    if (m.ise > 0) {
        const double nvt = m.ne * kVt, x = Junction::exp(ube / nvt, s);
        ibe += m.ise * (x - 1);
        g_be += m.ise * s / nvt;
    }
    double be = ibe + g_be * (vbe - ube);
    if (m.breakdown > 0 && vbe < -m.breakdown + 0.6) {
        const double tv = 2 * kVt, u = zener_.limit(i, -vbe - m.breakdown), x = Junction::exp(u / tv, s);
        const double g = 1e-4 * s / tv;
        be -= 1e-4 * x + g * (-vbe - m.breakdown - u);
        g_be += g;
    }
    const double ibc = rev / m.br, g_bc = gr / m.br;

    // Straight lines through the limited point.
    const double de = vbe - ube, dc = vbc - ubc;
    const double ice = it + it_f * de + it_r * dc;
    const double bc = ibc + g_bc * dc;
    ic = sign * (ice - bc);
    ib = sign * (be + bc);

    double gqe, gqc;
    const double cbe = m.cje + m.tf * it_f, cbc = m.cjc + m.tr * gr;
    const double qe = i.charge(qbe_, m.cje * vbe + m.tf * std::max(ice, 0.0), std::max(cbe, m.cje), gqe);
    const double qc = i.charge(qbc_, m.cjc * vbc + m.tr * (rev + gr * dc), cbc, gqc);

    // Currents into the base-emitter and base-collector branches, and from collector to emitter.
    i.branch(b, e, sign * (be + qe), g_be + gqe);
    i.branch(b, c, sign * (bc + qc), g_bc + gqc);
    i.current(c, sign * ice);
    i.current(e, -sign * ice);
    for (const auto &[t, way] : {std::pair<const Terminal &, double>{c, 1}, {e, -1}}) {
        i.slope(t, b, way * (it_f + it_r));
        i.slope(t, e, -way * it_f);
        i.slope(t, c, -way * it_r);
    }
}

void Bjt::elapse(Island &i, double dt) {
    if (heat_.add(std::abs(ic * i.v(c, e)) + std::abs(ib * i.v(b, e)), dt))
        complain("overheat", "gets more power than it is made for");
    if (current_.add(std::abs(ic), dt))
        complain("overcurrent", "gets more collector current than it is made for");
}

void Mosfet::load(Island &i) {
    auto closer = [&](double v, double &last, double most) {
        if (std::abs(v - last) > most) {
            v = last + (v > last ? most : -most);
            i.unsettled();
        }
        return last = v;
    };
    const double vgs0 = sign * i.v(g, s), vds0 = sign * i.v(d, s);
    const double vgs = closer(vgs0, vgs_, 2), vds = closer(vds0, vds_, 4);
    // With the drain below the source the two change places.
    const bool back = vds < 0;
    const double u = back ? vgs - vds : vgs, w = std::abs(vds), over = u - m.vto;
    double current = 0, gm = 0, gds = 0;
    if (over > 0) {
        const double l = 1 + m.lambda * w;
        if (w < over) {
            current = m.kp * (over - w / 2) * w * l;
            gm = m.kp * w * l;
            gds = m.kp * (over - w) * l + m.kp * (over - w / 2) * w * m.lambda;
        } else {
            current = m.kp / 2 * over * over * l;
            gm = m.kp * over * l;
            gds = m.kp / 2 * over * over * m.lambda;
        }
    }
    double dg = gm, dd = gds; // by vgs and by vds
    if (back) {
        current = -current;
        dd = gm + gds;
        dg = -gm;
    }
    current += dg * (vgs0 - vgs) + dd * (vds0 - vds);
    id = sign * current;
    i.current(d, sign * current);
    i.current(s, -sign * current);
    for (const auto &[t, way] : {std::pair<const Terminal &, double>{d, 1}, {s, -1}}) {
        i.slope(t, g, way * dg);
        i.slope(t, d, way * dd);
        i.slope(t, s, -way * (dg + dd));
    }
    // The diode from source to drain that every power transistor has.
    const double vsd = -vds0, limited = body_.limit(i, vsd);
    double slope;
    const double e = Junction::exp(limited / kVt, slope), gb = m.is * slope / kVt;
    i.branch(s, d, sign * (m.is * (e - 1) + gb * (vsd - limited)), gb);

    double gc;
    double c = i.charge(qgs_, m.cgs * i.v(g, s), m.cgs, gc);
    i.branch(g, s, c, gc);
    c = i.charge(qgd_, m.cgd * i.v(g, d), m.cgd, gc);
    i.branch(g, d, c, gc);
}

void Mosfet::elapse(Island &i, double dt) {
    if (heat_.add(std::abs(id * i.v(d, s)), dt))
        complain("overheat", "gets more power than it is made for");
    if (current_.add(std::abs(id), dt))
        complain("overcurrent", "gets more drain current than it is made for");
    if (std::abs(i.v(g, s)) > m.max_gate)
        complain("overvoltage", "gets more gate voltage than it survives");
}

void Ujt::load(Island &i) {
    i.branch(e, inner, i.v(e, inner) / m.rs, 1 / m.rs);
    const double v = i.v(inner, bar), limited = j_.limit(i, v), nvt = m.n * kVt;
    double slope, gc;
    const double x = Junction::exp(limited / nvt, slope), g = m.is * slope / nvt;
    const double emitter = m.is * (x - 1) + g * (v - limited);
    const double junction = i.charge(cj_, 20e-12 * v, 20e-12, gc);
    i.branch(inner, bar, emitter + junction, g + gc);

    // `carriers` follows the emitter current: one volt stands for a milliampere.
    constexpr double kScale = 1000;
    double gq;
    const double n = i.v(carriers);
    const double stored = i.charge(q_, m.transit * n, m.transit, gq);
    i.current(carriers, n - kScale * emitter + stored);
    i.slope(carriers, carriers, 1 + gq);
    i.slope(carriers, inner, -kScale * g);
    i.slope(carriers, bar, kScale * g);

    const double upper = 1 / (m.rbb * (1 - m.eta)), lower0 = 1 / (m.rbb * m.eta);
    i.branch(b2, bar, upper * i.v(b2, bar), upper);
    const Smooth filled = soft_positive(n / kScale, 1e-7);
    const double lower = lower0 + m.modulation * filled.value, across = i.v(bar, b1);
    i.branch(bar, b1, lower * across, lower);
    const double by = m.modulation * filled.slope / kScale * across;
    i.slope(bar, carriers, by);
    i.slope(b1, carriers, -by);
}

// ---------------------------------------------------------------- amplifiers

// The current of an input transistor. An open input goes as far as the supply that it flows to.
static void input_bias(Island &i, const Terminal &pin, const Terminal &low, const Terminal &high, double amperes) {
    const Terminal &end = amperes > 0 ? low : high;
    const double size = amperes > 0 ? 0.1 : -0.1;
    // Constant until a tenth of a volt from the end, and then like a resistor, which any guess finds back from.
    const Smooth lost = soft_positive(1 - i.v(pin, end) / size, 0.1);
    i.branch(pin, end, amperes * (1 - lost.value), amperes * lost.slope / size);
}

void OpAmp::load(Island &i) {
    constexpr double kFarads = 1e-9; // of the inner stage; any value gives the same result
    const double vd = i.v(plus, minus) + m.offset, vh = i.v(high), vl = i.v(low), x = i.v(stage);
    const bool alive = vh - vl > m.least; // without a supply it does nothing
    const double w = 2 * M_PI * m.bandwidth;
    const Smooth s = soft_limit(w * vd / m.slew);
    double gq;
    const double stored = i.charge(q_, kFarads * x, kFarads, gq);
    const double leak = kFarads * w / m.gain, push = alive ? kFarads * m.slew : 0, gm = alive ? kFarads * w * s.slope : 0;
    // The stage cannot go far beyond what the output can reach.
    const double clamp = kFarads * m.slew / 0.02;
    const double top = std::max(vh - m.high_swing, vl), bottom = std::min(vl + m.low_swing, top);
    const Smooth above = soft_positive(x - top, 5e-3), below = soft_positive(bottom - x, 5e-3);
    i.current(stage, stored + leak * (x - (vh + vl) / 2) - push * s.value + clamp * (above.value - below.value));
    i.slope(stage, stage, gq + leak + clamp * (above.slope + below.slope));
    i.slope(stage, plus, -gm);
    i.slope(stage, minus, gm);
    i.slope(stage, high, -leak / 2 - clamp * above.slope);
    i.slope(stage, low, -leak / 2 + clamp * below.slope);

    if (alive) {
        const Smooth o = soft_limit((x - i.v(out)) / (m.ohms * m.max_amperes));
        const double current = m.max_amperes * o.value, g = o.slope / m.ohms;
        const Terminal &from = current >= 0 ? high : low;
        i.current(out, -current);
        i.current(from, current);
        i.slope(out, out, g);
        i.slope(out, stage, -g);
        i.slope(from, out, -g);
        i.slope(from, stage, g);
    }
    const double g_supply = m.supply / 15;
    i.branch(high, low, g_supply * (vh - vl), g_supply);
    i.branch(plus, minus, i.v(plus, minus) / m.input_ohms, 1 / m.input_ohms);
    if (alive)
        for (const Terminal *t : {&plus, &minus})
            input_bias(i, *t, low, high, m.bias);
}

void OpAmp::elapse(Island &i, double dt) {
    const double vh = i.v(high), vl = i.v(low);
    bool bad = false;
    for (const Terminal *t : {&plus, &minus})
        bad |= i.v(*t) > vh - m.high_input || i.v(*t) < vl + m.low_input;
    outside_ = bad && vh - vl > m.least ? outside_ + dt : 0;
    if (outside_ > 1e-3)
        complain("input-range", "an input is closer to a supply than the datasheet allows. A real one may not work there");
}

void Comparator::load(Island &i) {
    constexpr double kFarads = 1e-9;
    const double vd = i.v(minus, plus) + m.offset, y = i.v(stage);
    const bool alive = i.v(high, low) > 1.5;
    // The stage goes from 0 (off) to 1 V (on); the output switches half way.
    const double push = kFarads * 0.5 / m.response;
    const Smooth s = soft_limit(vd / 1e-3);
    const double drive = alive ? push * s.value : -push, gm = alive ? push * s.slope / 1e-3 : 0;
    double gq;
    const double stored = i.charge(q_, kFarads * y, kFarads, gq);
    const double clamp = push / 2e-3;
    const Smooth above = soft_positive(y - 1, 1e-3), below = soft_positive(-y, 1e-3);
    i.current(stage, stored - drive + clamp * (above.value - below.value));
    i.slope(stage, stage, gq + clamp * (above.slope + below.slope));
    i.slope(stage, minus, -gm);
    i.slope(stage, plus, gm);

    const double u = std::clamp((y - 0.4) / 0.2, 0.0, 1.0), on = u * u * (3 - 2 * u), on_slope = 6 * u * (1 - u) / 0.2;
    const double vo = i.v(out, low);
    const Smooth o = soft_limit(vo / (m.ohms * m.max_amperes));
    i.branch(out, low, on * m.max_amperes * o.value, on * o.slope / m.ohms);
    const double by = on_slope * m.max_amperes * o.value;
    i.slope(out, stage, by);
    i.slope(low, stage, -by);
    if (m.high_ohms > 0) {
        const Smooth up = soft_limit(i.v(out, high) / (m.high_ohms * m.max_amperes));
        const double part = alive ? 1 - on : 0;
        i.branch(out, high, part * m.max_amperes * up.value, part * up.slope / m.high_ohms);
        const double less = alive ? -on_slope * m.max_amperes * up.value : 0;
        i.slope(out, stage, less);
        i.slope(high, stage, -less);
    }
    const double g_supply = m.supply / 5;
    i.branch(high, low, g_supply * i.v(high, low), g_supply);
    if (alive) // the bias current of its PNP inputs flows out
        for (const Terminal *t : {&plus, &minus})
            input_bias(i, *t, low, high, -m.bias);
}

void Comparator::elapse(Island &i, double dt) {
    // One input above the range is allowed as long as the other is inside.
    const double top = i.v(high) - m.high_input, bottom = i.v(low) - 0.3;
    const bool bad = (i.v(plus) > top && i.v(minus) > top) || i.v(plus) < bottom || i.v(minus) < bottom;
    outside_ = bad && i.v(high, low) > 1.5 ? outside_ + dt : 0;
    if (outside_ > 1e-3)
        complain("input-range", "its inputs are outside the range of the datasheet. A real one may not work there");
}

double Slow::limit(Island &i, double v) {
    if (last > 0 && v < last / 4 - 1e-3) {
        v = last / 4 - 1e-3;
        i.unsettled();
    }
    return last = v;
}

void Regulator::load(Island &i) {
    const double sign = m.negative ? -1 : 1;
    const double vi = sign * i.v(in, common), vo = sign * i.v(out, common), x = i.v(stage);
    // `stage` is the current that the reference asks for, one volt for an ampere. It needs a moment to change.
    // A bench supply holds its limit closely; the corner of a chip is wider.
    constexpr double kDelay = 1e-8;
    const double kCorner = m.limits ? std::min(1e-3, 1e-3 * m.max_amperes) : 1e-3;
    const double fastest = m.max_amperes / 5e-7 * kDelay;
    const double wish = (m.volts - vo) / m.ohms;
    const Smooth push = soft_limit((wish - x) / fastest);
    const Smooth above = soft_positive(x - m.max_amperes, kCorner), below = soft_positive(-x, kCorner / 10);
    const double clamp = fastest / (4 * kCorner);
    double gq;
    const double stored = i.charge(q_, kDelay * x, kDelay, gq);
    i.current(stage, stored - fastest * push.value + clamp * (above.value - below.value));
    i.slope(stage, stage, gq + push.slope + clamp * (above.slope + below.slope));
    i.slope(stage, out, sign * push.slope / m.ohms);
    i.slope(stage, common, -sign * push.slope / m.ohms);

    // The voltage that is left over may not allow that much: the smaller of the two, with a round corner.
    // It is nothing at all if one of them is nothing, so that open pins are left alone.
    const double left = vi - vo - m.dropout, limited = left_.limit(i, left);
    const Smooth asked = soft_positive(x, kCorner / 10), room = soft_positive(limited / 0.5, kCorner / 10);
    const double less = std::min(asked.value, room.value), more = std::max(asked.value, room.value);
    amperes = 0;
    double g_room = 0, g_stage = 0;
    if (less > 0) {
        amperes = less * std::pow(1 + std::pow(less / more, 8), -0.125);
        g_room = std::pow(amperes / room.value, 9) * room.slope / 0.5;
        g_stage = std::pow(amperes / asked.value, 9) * asked.slope;
        amperes += g_room * (left - limited);
    }
    i.branch(in, out, sign * amperes, g_room);
    i.slope(in, stage, sign * g_stage);
    i.slope(out, stage, -sign * g_stage);
    if (m.efficiency > 0) { // the rest of the output current comes from the common pin
        const double rest = 1 - taken_;
        i.current(in, -sign * rest * amperes);
        i.current(common, sign * rest * amperes);
        for (const auto &[t, way] : {std::pair<const Terminal &, double>{in, -rest}, {common, rest}}) {
            i.slope(t, in, way * g_room);
            i.slope(t, out, -way * g_room);
            i.slope(t, stage, way * sign * g_stage);
        }
    }
    // Its own current goes from the input to the common pin.
    // The leaks hold pins that are open.
    constexpr double kLeak = 1e-8;
    const double input = input_.limit(i, vi);
    const Smooth some = soft_positive(input, 0.05), own = soft_limit(some.value / 1.5);
    const double g_own = m.common_amperes * own.slope / 1.5 * some.slope;
    i.branch(in, common, sign * (m.common_amperes * own.value + g_own * (vi - input) + kLeak * vi), g_own + kLeak);
    const double g_inner = m.volts > 0 ? m.inner_amperes / m.volts : 0;
    i.branch(out, common, sign * g_inner * vo, g_inner);
    constexpr double kFarads = 1e-10; // of the chip and its pin
    double g_out;
    const double filling = i.charge(q_out_, kFarads * i.v(out, common), kFarads, g_out);
    i.branch(out, common, filling, g_out);
}

void Regulator::elapse(Island &i, double dt) {
    coulombs += amperes * dt;
    volt_seconds += i.v(out, common) * dt;
    seconds += dt;
    const double across = std::abs(i.v(in, out));
    double watts = across * amperes;
    if (m.efficiency > 0) {
        const double vi = std::abs(i.v(in, common)), vo = std::abs(i.v(out, common));
        taken_ = std::min(vo / std::max(vi * m.efficiency, 0.1), 1.0);
        watts = amperes * std::max(taken_ * vi - vo, 0.0);
    }
    if (heat_.add(watts + std::abs(i.v(in, common)) * m.common_amperes, dt))
        complain("overheat", "gets hotter than it survives without a larger heat sink");
    if (across > m.max_input)
        complain("overvoltage", "gets more input voltage than it survives");
    low_ = amperes > 1e-3 && std::abs(i.v(out, common)) < m.volts * 0.97 ? low_ + dt : 0;
    if (low_ > 5e-3 && !m.limits) // not only while capacitors are filled
        complain("dropout", "cannot keep its output voltage: too little input voltage, or too much load");
}

void Shunt::load(Island &i) {
    // One volt of `stage` stands for an ampere.
    constexpr double kCorner = 1e-5;
    const double x = i.v(stage), wish = m.siemens * (i.v(r, a) - m.volts);
    // Less than a tenth of a volt too much already asks for everything, and the stage does not go beyond that.
    const Smooth push = soft_limit(wish / (2 * m.max_amperes));
    const double most = 2 * m.max_amperes, hold = 1e3;
    const Smooth above = soft_positive(x - most, kCorner), below = soft_positive(-x, kCorner);
    double gq;
    const double stored = i.charge(q_, m.delay * x, m.delay, gq);
    i.current(stage, stored + x - most * push.value + hold * (above.value - below.value));
    i.slope(stage, stage, gq + 1 + hold * (above.slope + below.slope));
    i.slope(stage, r, -m.siemens * push.slope);
    i.slope(stage, a, m.siemens * push.slope);

    const Smooth asked = soft_positive(x, 1e-7), room = soft_positive(i.v(k, a) - m.saturation, 0.02);
    const Smooth part = soft_limit(room.value / 0.1);
    amperes = asked.value * part.value;
    i.branch(k, a, amperes, asked.value * part.slope * room.slope / 0.1);
    const double by = asked.slope * part.value;
    i.slope(k, stage, by);
    i.slope(a, stage, -by);
    const Smooth into = soft_limit(i.v(r, a));
    i.branch(r, a, m.bias * into.value, m.bias * into.slope);
}

void Shunt::elapse(Island &i, double dt) {
    const double v = i.v(k, a);
    if (heat_.add(std::abs(v) * amperes, dt))
        complain("overheat", "gets more power than it is made for");
    if (v > m.max_volts)
        complain("overvoltage", "gets more voltage than it survives");
    over_ = amperes > m.max_amperes ? over_ + dt : 0;
    if (over_ > 1e-3)
        complain("overcurrent", "has to carry more current than it is made for");
}

void CurrentSource::load(Island &i) {
    const double v = i.v(a, b), limited = v_.limit(i, v);
    const Smooth some = soft_positive(limited, needs / 10), part = soft_limit(3 * some.value / needs);
    const double g = 3 * amperes * part.slope * some.slope / needs;
    i.branch(a, b, amperes * part.value + g * (v - limited), g);
}

std::vector<Terminal *> Mirror::terminals() {
    std::vector<Terminal *> all{&ref, &common, &follow, &by};
    for (auto &o : outs)
        all.insert(all.end(), {&o->from, &o->to});
    return all;
}

std::vector<std::vector<Terminal *>> Mirror::paths() {
    std::vector<std::vector<Terminal *>> all{{&ref, &common}};
    for (auto &o : outs)
        all.push_back({&o->from, &o->to});
    return all;
}

void Mirror::load(Island &i) {
    // Only gives current, like the transistor that it is.
    const Smooth wish = soft_positive(i.v(follow, common) + volts, 1e-3);
    const Smooth given = soft_positive((wish.value - i.v(ref, common)) / ohms, 1e-8);
    const double g = given.slope / ohms, by_follow = g * wish.slope;
    i.current(ref, -given.value);
    i.current(common, given.value);
    for (const auto &[node, sign] : {std::pair{&ref, -1.0}, std::pair{&common, 1.0}}) {
        i.slope(*node, ref, -g * sign);
        i.slope(*node, follow, by_follow * sign);
        i.slope(*node, common, (g - by_follow) * sign);
    }
    double part = 1, part_slope = 0;
    if (by_full > by_none) {
        // From nothing at by_none up to all at by_full, and no more above it.
        const Smooth p = soft_positive((i.v(by, common) - by_none) / (by_full - by_none), 0.02);
        const Smooth over = soft_positive(p.value - 1, 0.02);
        part = p.value - over.value, part_slope = p.slope * (1 - over.slope) / (by_full - by_none);
    }
    for (auto &o : outs) {
        if (!o->contact.closed)
            continue;
        const double v = i.v(o->from, o->to), limited = o->across.limit(i, v);
        const Smooth some = soft_positive(limited - o->drop, o->needs / 10), room = soft_limit(3 * some.value / o->needs);
        const double full = o->ratio * given.value * part;
        const double across = 3 * full * room.slope * some.slope / o->needs;
        i.branch(o->from, o->to, full * room.value + across * (v - limited), across);
        const double copy = o->ratio * part * room.value, bent = o->ratio * given.value * part_slope * room.value;
        for (const auto &[node, sign] : {std::pair{&o->from, 1.0}, std::pair{&o->to, -1.0}}) {
            i.slope(*node, ref, -copy * g * sign);
            i.slope(*node, follow, copy * by_follow * sign);
            i.slope(*node, common, (copy * (g - by_follow) - bent) * sign);
            i.slope(*node, by, bent * sign);
        }
    }
}

// ---------------------------------------------------------------- the rest

void Optocoupler::elapse(Island &i, double dt) {
    lamp.elapse(i, dt);
    trouble = lamp.trouble;
    trouble_text = lamp.trouble_text;
    lamp.trouble = nullptr;
}

void Optocoupler::load(Island &i) {
    lamp.load(i);
    // The light follows the current of the lamp: one volt stands for a milliampere.
    constexpr double kScale = 1000;
    const double g_lamp = 1 / std::max(lamp.m.rs, 1e-3), n = i.v(light);
    const double current = i.v(lamp.a, lamp.inner) * g_lamp;
    double gq;
    const double stored = i.charge(q_, delay * n, delay, gq);
    i.current(light, n - kScale * current + stored);
    i.slope(light, light, 1 + gq);
    i.slope(light, lamp.a, -kScale * g_lamp);
    i.slope(light, lamp.inner, kScale * g_lamp);

    const Smooth on = soft_positive(n / kScale, 1e-7);
    const double v = i.v(c, e) + shift;
    const Smooth s = soft_limit(std::max(v, 0.0) / 0.12);
    const double most = ratio * on.value;
    i.branch(c, e, v > 0 ? most * s.value * (1 + v / 100) : most * v / 0.12,
             v > 0 ? most * (s.slope / 0.12 * (1 + v / 100) + s.value / 100) : most / 0.12);
    const double by = v > 0 ? ratio * on.slope / kScale * s.value * (1 + v / 100) : ratio * on.slope / kScale * v / 0.12;
    i.slope(c, light, by);
    i.slope(e, light, -by);
}

double Generator::volts(double t) const {
    const double phase = t * hertz - std::floor(t * hertz);
    switch (shape) {
    case Square:
        return offset + (phase < 0.5 ? amplitude : -amplitude);
    case Triangle:
        return offset + amplitude * (phase < 0.25 ? 4 * phase : phase < 0.75 ? 2 - 4 * phase : 4 * phase - 4);
    default:
        return offset + amplitude * std::sin(2 * M_PI * phase);
    }
}

void Generator::load(Island &i) {
    const double g = 1 / std::max(ohms, 1e-3);
    i.branch(plus, minus, g * (i.v(plus, minus) - (i.at_rest ? held() : volts(i.time))), g);
}

double Generator::next_corner(double t) const {
    if (shape == Sine)
        return INFINITY;
    const double half = 0.5 / hertz, shift = shape == Triangle ? 0.25 / hertz : 0;
    double next = (std::floor((t - shift) / half + 1e-9) + 1) * half + shift;
    return next;
}

void FunctionOutput::load(Island &i) {
    for (Function &f : functions)
        f.set_trigger(closed, i.time);
    const bool on = channel >= 0 && (sync || functions[channel].settings().output);
    const double g = on ? 1.0 / 50 : 1e-9; // a relay opens the output
    const double v = !on ? 0 : i.at_rest ? held() : sync ? (functions[channel].sync(i.time) ? 3.3 : 0) : functions[channel].volts(i.time);
    i.branch(plus, minus, g * (i.v(plus, minus) - v), g);
}

double FunctionOutput::held() const {
    if (!std::isnan(held_))
        return held_;
    if (channel < 0 || sync)
        return 0;
    const FunctionSettings &s = functions[channel].settings();
    return s.matched ? 2 * s.offset : s.offset; // inside, before the 50 ohms
}

double FunctionOutput::next_corner(double t) const {
    return channel < 0 ? INFINITY : sync ? functions[channel].next_sync(t) : functions[channel].next_corner(t);
}

double FunctionOutput::max_step(double t) const {
    return channel < 0 || sync ? 1 : functions[channel].max_step(t); // never without a limit: it can change at any time
}

void Meter::elapse(Island &i, double dt) {
    now = i.v(a, b);
    sum += now * dt;
    squares += now * now * dt;
    seconds += dt;
}

} // namespace theseus::analog
