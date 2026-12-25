// Makes analog devices from module.json. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "analog_engine.h"
#include "circuit.h"

namespace theseus {

// Stands for a part made of analog devices only. It passes on what the user does with it:
// channel "press" closes a switch, "set" takes "parameter=value", and "look" asks for a reading.
class AnalogPart : public Module {
  public:
    explicit AnalogPart(AnalogEngine &e) : engine_(e) {}
    void start() override {}
    void on_input(std::string_view channel, std::span<const std::uint8_t> bytes) override;

    double seconds() const { return static_cast<double>(now()) * 1e-12; }
    int index = -1; // of this module
    struct Knob {
        std::string parameter;
        std::function<void(double)> turn;
        double min = -INFINITY, max = INFINITY;
        std::function<void(const std::string &)> choose{}; // for a parameter that is a name, in place of turn
    };
    std::vector<Knob> knobs;
    analog::Switch *pressed = nullptr;
    std::vector<analog::Diode *> lamps;
    analog::Meter *meter = nullptr;
    char unit = 'V';
    double scale = 1; // of the meter, per volt across it

  private:
    AnalogEngine &engine_;
    Time looked_ = 0;
};

// Adds the devices of one part. `nets` is by pin, -1 when open, and covers the internal pins of the module
// too. Open pins get a node of their own. `part` may be null.
void add_devices(AnalogEngine &, int module, const ModuleInfo &, const Params &, const std::vector<int> &nets,
                 AnalogPart *part, std::uint64_t seed);

// The "logic" entry of a module or pin: the name of a family, or an object with "family" and changes to it.
LogicFamily logic_family(const theseus::Json &families, const theseus::Json &entry);

} // namespace theseus
