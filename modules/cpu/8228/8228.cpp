// 8228 system controller and bus driver for the 8080A. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From its data sheet in Intel's MCS-80 User's Manual (October 1977). The status that the 8080A puts on its data
// bus at the start of each machine cycle goes into a latch while STSTB is low. The strobes come from it:
//
//   MEMR   MEMR status and DBIN        MEMW   a write that is not OUT, and WR low
//   I/OR   INP status and DBIN         I/OW   OUT status and WR low
//   INTA   INTA status and DBIN
//
// The bus driver passes the system bus DB to the CPU while DBIN is high, and the CPU's bus to DB while WR is low.
// BUSEN high floats DB and the strobes. With INTA tied to +12 V through a resistor, the 8228 itself puts RST 7
// (FF) on the CPU's bus in an interrupt acknowledge. It finds the resistor at the first status: INTA is high
// before it has driven it.
//
// Left out: HLDA, which only an 8080A in HOLD raises, and HOLD is not simulated.
#include <cstdint>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin { STSTB, HLDA, WR, DBIN, BUSEN, INTA, MEMR, IOR, MEMW, IOW, D0, DB0 = D0 + 8 };
const char *const kPins[] = {"STSTB", "HLDA", "WR",  "DBIN", "BUSEN", "INTA", "MEMR", "I/OR", "MEMW", "I/OW",
                             "D0",    "D1",   "D2",  "D3",   "D4",    "D5",   "D6",   "D7",   "DB0",  "DB1",
                             "DB2",   "DB3",  "DB4", "DB5",  "DB6",   "DB7",  "GND",  "VCC"};

// Typical delays of the Schottky parts, in ns, within the maximums of the data sheet.
constexpr double kStrobe = 30, kBuffer = 20, kEnable = 30;
constexpr double kHold = 60; // the system bus stays driven after WR rises, past the end of MEMW and I/OW

enum : std::uint8_t { S_INTA = 1, S_WO = 2, S_OUT = 16, S_INP = 64, S_MEMR = 128 };

class Controller : public Module {
  public:
    explicit Controller(const Params &) {}

    void start() override {
        sensitive(STSTB);
        sensitive(DBIN);
        sensitive(WR);
        sensitive(BUSEN);
        for (int i = 0; i < 8; i++) {
            sensitive(D0 + i);
            sensitive(DB0 + i);
        }
        update();
    }

    void on_change() override {
        if (!probed_ && !bit(STSTB)) { // at the first status, when the pull-ups have long settled
            probed_ = true;
            rst7_ = in(INTA) == Level::High; // pulled up, to +12 V through 1 kOhm in the data sheet
        }
        if (!bit(STSTB))
            status_ = static_cast<std::uint8_t>(bus(D0, 8));
        update();
    }

  private:
    void update() {
        const bool off = bit(BUSEN), dbin = bit(DBIN), wr = !bit(WR);
        const bool inta = (status_ & S_INTA) && dbin;
        strobe(MEMR, !off && (status_ & S_MEMR) && dbin);
        strobe(IOR, !off && (status_ & S_INP) && dbin);
        strobe(MEMW, !off && !(status_ & S_WO) && !(status_ & S_OUT) && wr);
        strobe(IOW, !off && (status_ & S_OUT) && wr);
        if (!rst7_)
            strobe(INTA, !off && inta);
        // The CPU's bus: driven from DB while it reads, or with RST 7.
        const int to_cpu = dbin ? (inta && rst7_ ? 0xff : off ? -1 : static_cast<int>(bus(DB0, 8))) : -1;
        if (to_cpu != cpu_) {
            if (to_cpu < 0)
                fill_bus(D0, 8, Level::Z, ns(kEnable));
            else
                drive_bus(D0, 8, static_cast<std::uint64_t>(to_cpu), ns(kBuffer));
            cpu_ = to_cpu;
        }
        const int to_system = wr && !off ? static_cast<int>(bus(D0, 8)) : -1;
        if (to_system != system_) {
            if (to_system < 0)
                fill_bus(DB0, 8, Level::Z, ns(kHold));
            else
                drive_bus(DB0, 8, static_cast<std::uint64_t>(to_system), ns(kBuffer));
            system_ = to_system;
        }
    }
    void strobe(int pin, bool active) {
        bool &shown = active_[pin - INTA];
        if (shown != active || !started_[pin - INTA]) {
            drive(pin, level(!active), ns(kStrobe), Strength::Strong, DelayMode::Transport);
            shown = active;
            started_[pin - INTA] = true;
        }
    }

    std::uint8_t status_ = S_WO;
    bool rst7_ = false, probed_ = false;
    bool active_[5] = {}, started_[5] = {};
    int cpu_ = -2, system_ = -2; // what each side is driven with; -1: nothing
};

} // namespace

THESEUS_MODULE("8228", Controller, kPins)
