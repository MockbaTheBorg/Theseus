// Joins the analog solver to the digital simulation. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Each island of analog nets runs one step ahead of the digital side. When a digital output changes
// before the step is over, the step is computed again up to that moment. Islands whose surroundings
// do not change take long steps, and those without capacitors take none, so a digital board pays
// only for the analog parts that it has.
#pragma once

#include <functional>
#include <unordered_map>

#include "analog_devices.h"
#include "simulator.h"
#include "supplies.h"

namespace theseus {

// How the pins of a logic family behave electrically.
struct LogicFamily {
    double threshold = 1.4, threshold_of_supply = 0;    // volts, and a part of the supply voltage
    double low_max = 0.8, low_max_of_supply = 0;        // what the datasheet calls low
    double high_min = 2.0, high_min_of_supply = 0;      // and high
    double hysteresis = 0.02, hysteresis_of_supply = 0; // to each side of the threshold
    double low_volts = 0, low_ohms = 30, high_drop = 0, high_ohms = 50;
    double max_low = 0.02, max_high = 0.02;             // amperes of an output
    double supply_exponent = 0;
    double clamps = 0;                                  // inputs have diodes to both supply pins
    double stands = INFINITY;                           // volts that an output survives
    double input_volts = 0, input_ohms = 0;             // a TTL input gives current below this voltage
};

class AnalogEngine : public Module, public NetSolver {
  public:
    AnalogEngine(Simulator &sim, SupplyNetwork &supplies) : sim_(sim), supplies_(supplies) {}

    // ---- building. Terminals stay provisional until finish().
    void add_net(int net); // its level and voltage come from here
    bool has(int net) const { return nodes_.contains(net); }
    analog::Terminal terminal(int net); // of an analog net or a supply
    analog::Terminal internal_node();
    template <class T> T &add(int module, std::unique_ptr<T> d) {
        T &r = *d;
        devices_.push_back({std::move(d), module});
        return r;
    }
    // A digital pin on an analog net. Returns the net to connect it to, which has the right levels.
    struct PinSupply {
        analog::Terminal low, high;
    };
    int add_input(int module, int net, const LogicFamily &, const PinSupply &, bool fine = true);
    void add_output(int module, int pin, int net, const LogicFamily &, const PinSupply &, const std::string &type);
    // An analog comparison that a digital pin sees, and a digital pin that controls a switch or the like.
    void add_compare(int out_net, const analog::Detector &);
    void add_control(int net, const analog::Device &, analog::Contact &);
    // A chip that is fed by an analog net.
    void add_chip(int module, const PinSupply &, double min, double max, double amperes);
    // What drives a digital net, to tell its voltage. The supplies are nets, -1 for 0 and 5 V.
    void describe(int net, const LogicFamily &f, int low, int high) { digital_.try_emplace(net, f, low, high); }
    // A resistor or button gives a digital net the level of `from`, which may be a supply of any voltage.
    void describe_pull(int net, int from) { pulls_[net].push_back(from); }
    int finish(); // returns the number of pins
    const std::vector<int> &pins() const { return pins_; } // nets, by pin

    // ---- running, for the parts
    // Changes something about the circuit, which takes effect now.
    void change(int module, const std::function<void()> &);
    void account(int module); // brings what its devices have summed up to date

    void start() override;
    void on_change() override;
    void on_event(std::uint32_t tag) override;
    void drivers_changed(int net) override;
    double voltage(int net, Level) override;
    void watch_voltage(Module &, int net, bool on) override;
    void supplies_changed();

    // ---- analyses, for plots on the sheet. Afterwards the circuit cannot run on.
    // Puts every island at rest; see analog::Island::rest(). False if one of them has no solution.
    bool rest();
    // A source of a module: the output of a generator, or the one on `net`. Null: it has none.
    analog::Device *source(int module, int net = -1);
    int source_net(const analog::Device &source) const; // where its output is, or -1
    // After rest(): the voltage of a net. NaN for a net that is not analog.
    double rest_volts(int net) const;
    // After rest(): for each frequency, the change of each net for 1 V more inside the source.
    std::vector<std::vector<std::complex<double>>> response(analog::Device &source, const std::vector<int> &nets,
                                                            const std::vector<double> &hertz);
    // After rest(): the power that a module takes, and the current into each of its pins on analog nets.
    struct Draw {
        double watts = 0;
        std::unordered_map<int, double> amperes; // by net
    };
    Draw draw(int module);

    struct Statistics {
        int islands = 0, nodes = 0;
        std::uint64_t steps = 0, rejected = 0, rounds = 0, failures = 0;
    };
    Statistics statistics() const;

  private:
    struct Owned {
        std::unique_ptr<analog::Device> device;
        int module; // who gets its complaints
        int cell = -1;
    };
    struct Output {
        int module, pin, net;
        analog::Driver *driver;
        bool unknown = false;
        int cell = -1;
        bool silent = false; // has not driven since the start, though this kind of pin always does
    };
    struct Watch { // what a detector is for
        enum Kind { Input, Compare, Power } kind;
        std::unique_ptr<analog::Detector> detector;
        int pin = -1;    // of this module, to tell the digital side
        int net = -1;    // the analog one
        int module = -1; // who reads it, or whose power it is
        LogicFamily family;
        PinSupply supply;
        double min_volts = 0, max_volts = 0;
        int cell = -1;
        double last = 0; // voltage at the last check
        int odd = 0;     // checks with a strange voltage
    };
    struct Cell {
        analog::Island island;
        Time from = 0, to = 0;
        bool planned = false, queued = false;
        std::uint32_t generation = 0;
        std::vector<int> devices, outputs, watches;
        std::vector<std::pair<Module *, int>> watchers; // and how many of its pins
        std::uint64_t failures = 0;                     // already reported
    };
    static constexpr int kCellBits = 12;
    static constexpr std::uint32_t kGenerations = (1u << (32 - kCellBits)) - 1;

    void patch(analog::Terminal &, const std::vector<int> &reference);
    void advance(Cell &); // to now, with the old inputs
    void settle(Cell &);  // now, after a change
    void plan(Cell &);
    void commit(Cell &);
    void apply_crossings(Cell &);
    void publish(Watch &);
    void read_outputs(Cell &);
    analog::Driver::State state(const Output &) const;
    void tell(Cell &);
    void collect(Cell &);
    void queue(int cell);
    void check_levels();
    static double seconds(Time t) { return static_cast<double>(t) * 1e-12; }
    double volts_now(int cell, const analog::Terminal &) const;

    Simulator &sim_;
    SupplyNetwork &supplies_;
    std::unordered_map<int, int> nodes_; // net to provisional node
    int node_count_ = 0;
    std::vector<Owned> devices_;
    std::vector<Output> outputs_;
    std::vector<Watch> watches_;
    struct Control {
        int pin;
        const analog::Device *device;
        analog::Contact *contact;
        int cell = -1;
    };
    std::vector<Control> controls_;
    std::vector<int> pins_;
    std::unordered_map<int, std::vector<int>> inputs_of_; // analog net to watches
    std::unordered_map<int, int> analog_of_;              // any solved net to the analog one
    struct Place {
        int cell = -1;
        analog::Terminal terminal;
    };
    std::unordered_map<int, Place> places_; // of analog nets
    struct Described {
        LogicFamily family;
        int low, high;
    };
    std::unordered_map<int, Described> digital_;
    std::unordered_map<int, std::vector<int>> pulls_;
    std::vector<double> rail_volts_;
    std::vector<std::unique_ptr<Cell>> cells_;
    bool started_ = false;
};

} // namespace theseus
