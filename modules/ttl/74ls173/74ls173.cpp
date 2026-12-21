// 74LS173A: 4-bit D register with three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS067A); the shortest delays are estimates. At the rising clock the register takes
// 1D to 4D when G1 and G2 are both low; a high CLR clears it at once. The outputs are on while M and N are low.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { D1, CLK = 4, G1, G2, CLR, M, N, Q1 };
const char *const kPins[] = {"1D", "2D", "3D", "4D", "CLK", "G1", "G2", "CLR", "M", "N", "1Q", "2Q", "3Q", "4Q", "VCC", "GND"};

class Register : public Module {
  public:
    explicit Register(const Params &) {}

    void start() override {
        for (int pin : {CLK, CLR, M, N})
            sensitive(pin);
        q_ = random() & 15;
        show(0);
    }

    void on_change() override {
        Time delay = -1;
        if (changed(CLR) && bit(CLR) && q_) {
            q_ = 0;
            delay = clear_.at(corner());
        }
        if (changed(CLK) && bit(CLK) && !bit(CLR)) {
            const bool take = !sample(G1, 1, ns(35), "enable-setup", "G1 changed too close to the rising clock") &&
                              !sample(G2, 1, ns(35), "enable-setup", "G2 changed too close to the rising clock");
            const auto d = take ? sample(D1, 4, ns(17), "setup", "data changed too close to the rising clock") : q_;
            if (d != q_) {
                q_ = d;
                delay = clock_.at(corner());
            }
        }
        if (changed(M) || changed(N))
            delay = (bit(M) || bit(N) ? off_ : on_).at(corner());
        if (delay >= 0)
            show(delay);
    }

  private:
    void show(Time delay) {
        if (bit(M) || bit(N))
            fill_bus(Q1, 4, Level::Z, delay);
        else
            drive_bus(Q1, 4, q_, delay);
    }

    const Delay clock_{8, 20, 30}, clear_{10, 26, 35}, on_{6, 17, 27}, off_{4, 11, 20};
    std::uint64_t q_ = 0;
};

} // namespace

THESEUS_MODULE("74ls173", Register, kPins)
