// CD4008: adds two numbers of four bits. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/cmos.h"

using namespace theseus;

namespace {

enum { A1, B1 = 4, CIN = 8, S1, COUT = 13, VDD, VSS };
const char *const kPins[] = {"A1", "A2", "A3", "A4", "B1", "B2",   "B3",  "B4",
                             "CIN", "S1", "S2", "S3", "S4", "COUT", "VDD", "VSS"};

class Adder : public Cd4000 {
  public:
    explicit Adder(const Params &) {}

    void start() override {
        measure_supply(VDD, VSS);
        sensitive(A1, 9, Edge::Both);
        show(0, 0);
    }
    void on_change() override {
        if (bus(A1, 8) != before_)
            show(at({150, 425, 750}), at({90, 250, 500}));
        else
            show(at({110, 320, 650}), at({45, 130, 245}));
    }

  private:
    void show(Time sum, Time carry) {
        before_ = bus(A1, 8);
        const unsigned s = static_cast<unsigned>(bus(A1, 4) + bus(B1, 4)) + bit(CIN);
        drive_bus(S1, 4, s & 15, sum, true, DelayMode::Inertial);
        drive(COUT, s >> 4 & 1, carry);
    }
    std::uint64_t before_ = 0;
};

} // namespace

THESEUS_MODULE("cd4008", Adder, kPins)
