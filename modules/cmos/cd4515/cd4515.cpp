// CD4515: latch of four bits and a decoder to sixteen lines, low when selected. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { D1, STROBE = 4, INHIBIT, S0, VDD = 22, VSS };
const char *const kPins[] = {"D1", "D2", "D3", "D4", "STROBE", "INHIBIT", "S0",  "S1",  "S2",  "S3",  "S4",  "S5",
                             "S6", "S7", "S8", "S9", "S10",    "S11",     "S12", "S13", "S14", "S15", "VDD", "VSS"};

class Decoder : public Cd4000 {
  public:
    explicit Decoder(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        sensitive(D1, 6, Edge::Both);
        address_ = static_cast<unsigned>(bit(STROBE) ? bus(D1, 4) : random() & 15);
        show(0);
    }

    void on_change() override {
        if (bit(STROBE))
            address_ = static_cast<unsigned>(bus(D1, 4));
        else if (changed(STROBE))
            address_ = static_cast<unsigned>(sample(D1, 4, limit(150), "setup", "data changed too close to the end of the strobe"));
        show(changed(INHIBIT) ? at({80, 250, 500}) : at({160, 485, 970}));
    }

  private:
    void show(Time delay) {
        const unsigned lines = bit(INHIBIT) ? 0xffff : 0xffff & ~(1u << address_);
        if (lines != shown_)
            drive_bus(S0, 16, lines, delay, true, DelayMode::Inertial);
        shown_ = lines;
    }

    unsigned address_ = 0, shown_ = 0;
};

} // namespace

THESEUS_MODULE("cd4515", Decoder, kPins)
