// 74HC688: compares two bytes. SPDX-License-Identifier: AGPL-3.0-or-later
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { P0, Q0 = 8, G = 16, SAME };
const char *const kPins[] = {"P0", "P1", "P2", "P3", "P4", "P5", "P6", "P7", "Q0",  "Q1",
                             "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "G",  "P=Q", "VCC", "GND"};

class Comparator : public Module {
  public:
    explicit Comparator(const Params &) {}

    void start() override {
        data_ = Delay{8, 22, 35}.at(corner());
        enable_ = Delay{5, 15, 24}.at(corner());
        sensitive(P0, 17, Edge::Both);
        show(0);
    }
    void on_change() override { show(changed(G) ? enable_ : data_); }

  private:
    void show(Time delay) { drive(SAME, bit(G) || bus(P0, 8) != bus(Q0, 8), delay); } // low when equal

    Time data_ = 0, enable_ = 0;
};

} // namespace

THESEUS_MODULE("74hc688", Comparator, kPins)
