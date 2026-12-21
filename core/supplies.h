// Voltage sources and what they feed. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "simulator.h"

namespace theseus {

class AnalogEngine;
namespace analog {
class Regulator;
class Switch;
}

// Knows every voltage source of a circuit. It works out the voltage between any two supply nets,
// gives these nets their levels, and switches chips on and off.
//
// Nets joined by sources form an island. There is no voltage between islands: they are isolated.
class SupplyNetwork : public Module {
  public:
    struct Source {
        int plus, minus; // rails
        double volts;
        bool on = true;
    };
    struct Feed {
        int pin_rail; // -1: not on a supply net
        double min, max;
    };
    struct Chip {
        int module;      // in the simulator
        int ground;      // rail, -1 if not on a supply net
        std::vector<Feed> feeds;
        bool on = true;
    };
    struct Finding {
        int chip; // index into `chips`, -1 for the network itself
        const char *code, *message;
    };
    struct Potential {
        int island = -1;
        double volts = 0; // from the island's ground
    };

    static constexpr double kMostVolts = 100;
    explicit SupplyNetwork(Simulator &sim) : sim_(sim) {}

    int rail(int net); // its index, made when new
    int find_rail(int net) const;
    const std::vector<int> &nets() const { return nets_; }
    void set_ground(int rail) { grounds_.push_back(rail); }
    const std::vector<int> &grounds() const { return grounds_; }
    std::function<void()> on_update; // voltages have changed while the circuit runs

    std::vector<Source> sources;
    std::vector<Chip> chips;

    // With `all_on`, as if every source were switched on.
    std::vector<Potential> solve(bool all_on, bool *fight = nullptr) const;
    std::vector<Finding> settle(); // decides which chips run. Call it before start()
    void update();                 // the same after a source has changed, while the circuit runs

    // Digital levels say nothing about voltage: a rail is high from this voltage on.
    static bool is_high(double volts) { return volts > 1; }

    void start() override { drive_rails(); }

  private:
    void drive_rails();

    Simulator &sim_;
    std::vector<int> nets_; // by rail, which is also the pin number
    std::vector<int> grounds_;
    std::vector<Potential> now_;
};

// A part that contains voltage sources, such as a battery or a bench supply. Channel "set" takes
// "parameter=value" while the circuit runs.
//
// An output with a current limit is a regulator, fed by a source a little above its voltage: it keeps the voltage
// until the load asks for more than the limit, and then the current. On "look" it tells what its outputs gave.
class SourceBlock : public Module {
  public:
    static constexpr double kHeadroom = 1; // volts between the inner source and the output
    struct Knob {
        std::string parameter;
        int source; // of the network
        bool is_switch;
        double min = -SupplyNetwork::kMostVolts, max = SupplyNetwork::kMostVolts;
        int output = -1; // that has a limit, by its place in the part
    };
    struct Limited {
        int output; // by its place in the part
        std::string limit; // the parameter
        analog::Regulator *regulator;
        analog::Switch *discharge; // empties the output while it is off
    };
    SourceBlock(SupplyNetwork &n, std::vector<Knob> knobs) : network_(n), knobs_(std::move(knobs)) {}
    void limit(AnalogEngine &engine, int self, std::vector<Limited> outputs) {
        engine_ = &engine, self_ = self, limited_ = std::move(outputs);
    }
    void start() override {}
    void on_input(std::string_view channel, std::span<const std::uint8_t> bytes) override;

  private:
    SupplyNetwork &network_;
    std::vector<Knob> knobs_;
    AnalogEngine *engine_ = nullptr;
    int self_ = -1;
    std::vector<Limited> limited_;
};

// "+15V", "-12V" and "3V3" say their voltage. Other names mean 5 V.
double volts_of_name(const std::string &net);

} // namespace theseus
