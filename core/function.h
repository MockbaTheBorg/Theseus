// The mathematics of a bench function generator: waveforms, modulation, sweeps and bursts as functions of time.
// The simulator and the window of the instrument share it. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace theseus {

struct FunctionSettings {
    enum Shape { Sine, Square, Ramp, Pulse, Noise, Prbs, Dc, Arb };
    enum Mode { Plain, Am, Fm, Pm, Pwm, Fsk, Sweep, Burst };
    enum By { BySine, BySquare, ByTriangle, ByRamp }; // the shape that modulates
    enum Trigger { Internal, External, Manual, Gate };

    bool output = true;
    bool matched = false; // the load has 50 ohms, so the voltage inside is twice as high
    Shape shape = Sine;
    double hertz = 1e3, amplitude = 2, offset = 0; // volts from peak to peak, at the load
    double duty = 50;    // percent: the high part of a square wave or pulse, the rising part of a ramp
    double degrees = 0;  // of the start
    double edge = 10e-9; // of a pulse, seconds
    std::string wave = "sinc";

    Mode mode = Plain;
    By by = BySine;
    double rate = 100;       // of the modulation, hertz
    double depth = 50;       // AM: percent
    double deviation = 100;  // FM: hertz
    double shift = 90;       // PM: degrees
    double swing = 20;       // PWM: percent of a cycle
    double hop = 2e3;        // FSK: the other frequency
    double from = 100, to = 10e3, seconds = 0.1; // of a sweep
    bool logarithmic = true;
    double cycles = 3, period = 10e-3; // of a burst
    Trigger trigger = Internal;

    // Takes a parameter of the module, without the number of the channel. False if the value makes no sense.
    bool set(const std::string &name, const std::string &value);
    // The mode with its numbers, such as "fm shape=sine rate=100 deviation=500". Empty text: "none".
    bool set_modulation(const std::string &);
    std::string modulation() const;
};

// The points of a drawn wave, -1 to 1: the name of a known one, or numbers from -100 to 100. Empty: neither.
std::vector<double> wave_points(const std::string &);
inline const std::vector<std::string> kWaveNames{"sinc", "gauss", "exp-rise", "exp-fall", "heart", "stairs"};

class Function {
  public:
    explicit Function(FunctionSettings s = {}) : settings_(std::move(s)), points_(wave_points(settings_.wave)) {}
    const FunctionSettings &settings() const { return settings_; }
    bool set(const std::string &name, const std::string &value, double time); // without a jump of the phase
    void set_trigger(bool high, double time); // the trigger input
    void fire(double time);                   // the key on the front
    void align(double time);                  // starts again at its phase

    double volts(double time) const; // inside, before the 50 ohms
    double next_corner(double time) const;
    double max_step(double time) const;
    bool sync(double time) const; // high in the first half of a cycle, of the modulation or sweep, or during a burst
    double next_sync(double time) const;

  private:
    struct Run { // a burst or a sweep
        bool on;
        double since; // seconds after its start; without a start: 0
        double next;  // when the state changes by itself
    };
    Run run(double time) const;
    double cycles(double time) const;    // of the carrier, since the beginning
    double frequency(double time) const; // now
    double phase(double time) const;     // in cycles, with the start and the phase modulation
    double by(double time) const;        // the modulating wave, -1 to 1
    double duty(double time) const;      // 0 to 1
    double value(double phase, double time) const;
    std::int64_t piece(double time) const; // changes at each corner of the carrier
    bool steady() const; // the frequency changes at most at corners of the modulation
    bool has_corners() const;
    double modulation_corner(double time) const;

    FunctionSettings settings_;
    std::vector<double> points_;
    double base_ = 0, epoch_ = 0;        // cycles at the time epoch_
    double fired_ = -1, released_ = -1;  // of the trigger
    bool high_ = false;
};

} // namespace theseus
