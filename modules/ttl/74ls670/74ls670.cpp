// 74LS670: 4-by-4 register file with three-state outputs. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the TI datasheet (SDLS193); the delays are estimates near those of the datasheet. While GW is low the word
// that WA and WB choose follows D1 to D4. While GR is low, Q1 to Q4 show the word that RA and RB choose; reading
// and writing are separate, so a word can be read while another is written.
#include "theseus/module.h"

using namespace theseus;

namespace {

enum { D1, WA = 4, WB, GW, RA, RB, GR, Q1 };
const char *const kPins[] = {"D1", "D2", "D3", "D4", "WA", "WB", "GW", "RA", "RB", "GR", "Q1", "Q2", "Q3", "Q4", "VCC", "GND"};

class RegisterFile : public Module {
  public:
    explicit RegisterFile(const Params &) {}

    void start() override {
        sensitive(D1, 10, Edge::Both);
        for (auto &w : words_)
            w = random() & 15;
        show(0);
    }

    void on_change() override {
        Time delay = -1;
        if (!bit(GW)) {
            const unsigned at = static_cast<unsigned>(bus(WA, 2));
            const auto d = bus(D1, 4);
            if (d != words_[at]) {
                words_[at] = d;
                delay = write_.at(corner());
            }
        }
        if (changed(GR))
            delay = (bit(GR) ? off_ : on_).at(corner());
        else if (changed(RA) || changed(RB))
            delay = read_.at(corner());
        if (delay >= 0)
            show(delay);
    }

  private:
    void show(Time delay) {
        if (bit(GR))
            fill_bus(Q1, 4, Level::Z, delay);
        else
            drive_bus(Q1, 4, words_[bus(RA, 2)], delay);
    }

    const Delay read_{9, 23, 40}, write_{11, 28, 45}, on_{6, 15, 35}, off_{5, 16, 50};
    std::uint64_t words_[4] = {};
};

} // namespace

THESEUS_MODULE("74ls670", RegisterFile, kPins)
