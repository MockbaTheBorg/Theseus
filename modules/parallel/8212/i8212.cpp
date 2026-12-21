// Intel 8212: eight-bit input/output port. SPDX-License-Identifier: AGPL-3.0-or-later
//
// An eight-bit latch with three-state outputs, device selection, a mode pin and a service request flip-flop,
// after the logic diagram and the times of Intel's datasheet (AFN-00731B). The shortest and typical delays
// are estimates; the datasheet gives maximums only.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { DI1, DO1 = 8, DS1 = 16, DS2, MD, STB, CLR, INT, VCC, GND };
const char *const kPins[] = {"DI1", "DI2", "DI3", "DI4", "DI5", "DI6", "DI7", "DI8", "DO1", "DO2", "DO3", "DO4",
                             "DO5", "DO6", "DO7", "DO8", "DS1", "DS2", "MD",  "STB", "CLR", "INT", "VCC", "GND"};

class Port : public Module {
  public:
    explicit Port(const Params &) {}

    void start() override {
        sensitive(DI1, 8, Edge::Both);
        for (int pin : {DS1, DS2, MD, STB, CLR})
            sensitive(pin);
        data_ = random() & 0xff;
        request_ = false; // as after a clear
        update(0);
    }

    void on_change() override {
        const bool selected = !bit(DS1) && bit(DS2);
        // The service request flip-flop: a falling strobe asks for service, the selection or a clear ends it.
        if (changed(STB) && !bit(STB))
            request_ = true;
        if (selected || !bit(CLR))
            request_ = false;
        Time delay = 0;
        if (latching()) { // the latch follows its inputs while its clock is high, and the clock wins over a clear
            const auto in = bus(DI1, 8);
            if (in != data_ || !bus_known(DI1, 8))
                delay = std::max(delay, changed(MD) || changed(STB) || changed(DS1) || changed(DS2) ? t(40) : t(30));
            data_ = in;
            known_ = bus_known(DI1, 8);
        } else if (!bit(CLR) && (data_ || !known_)) {
            data_ = 0;
            known_ = true;
            delay = t(55);
        }
        if (changed(MD) || changed(DS1) || changed(DS2))
            delay = std::max(delay, t(45));
        update(delay);
    }

  private:
    // The clock of the latch: the selection in output mode, the strobe in input mode.
    bool latching() const { return bit(MD) ? !bit(DS1) && bit(DS2) : bit(STB); }
    Time t(double max_ns) const {
        const double k = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3;
        return ns(max_ns * k);
    }
    void update(Time delay) {
        const bool selected = !bit(DS1) && bit(DS2);
        if (bit(MD) || selected)
            drive_bus(DO1, 8, data_, delay, known_);
        else
            fill_bus(DO1, 8, Level::Z, t(45));
        // INT is low while service is requested, and also while the port is selected.
        drive(INT, !(request_ || selected), t(request_ ? 30 : 40));
    }

    std::uint64_t data_ = 0;
    bool known_ = true, request_ = false;
};

} // namespace

THESEUS_MODULE("8212", Port, kPins)
