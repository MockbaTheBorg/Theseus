// Graphic LCD of 128 x 64 dots with two KS0108 column drivers and a KS0107. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Sources: Samsung KS0108B datasheet; the pins are those of the AG12864E.
#include <array>
#include <utility>

#include "../lcd.h"

using namespace theseus;

namespace {

enum { D = 0, DI = 8, RW, E, CS1, CS2, RST, VDD, VSS, VO, VEE, LEDA, LEDK };
const char *const kPins[] = {"D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "D/I", "R/W", "E", "CS1", "CS2", "RST",
                             "VDD", "VSS", "VO", "VEE", "LEDA", "LEDK"};

class GraphicLcd : public Module {
  public:
    explicit GraphicLcd(const Params &p) : high_(p.str("select") == "high") {}

    void start() override {
        access_ = Delay{100, 200, 320}.at(corner());
        command_ = Delay{4000, 8000, 12000}.at(corner()); // one to three clocks of 250 kHz
        for (Half &h : halves_)
            for (std::uint8_t &b : h.ram)
                b = static_cast<std::uint8_t>(random());
        fill_bus(D, 8, Level::Z, 0);
        sensitive(D, 14, Edge::Both);
    }

    void on_change() override {
        if (changed(RST) && !bit(RST))
            for (Half &h : halves_)
                h.on = false, h.first = 0;
        if (changed(DI) || changed(RW) || changed(CS1) || changed(CS2))
            addressed_ = now();
        for (int i = 0; i < 8; i++)
            if (changed(D + i) && !driving_)
                data_ = now();
        // An open input is no pulse: controllers start with open pins.
        const bool was = std::exchange(enabled_, bit(E, false));
        if (enabled_ == was) {
            if (enabled_ && addressed_ == now())
                outputs();
            return;
        }
        if (enabled_) {
            require(now() - addressed_, ns(140), "address-setup", "D/I, R/W or CS changed less than 140 ns before E rises");
            require(now() - rose_, ns(1000), "enable-cycle", "E comes again in less than 1 us");
            rose_ = now();
            outputs();
            return;
        }
        require(now() - rose_, ns(450), "enable-width", "E is high for less than 450 ns");
        if (!bit(RW) && (chosen(0) || chosen(1)))
            require(now() - data_, ns(200), "data-setup", "data changed less than 200 ns before E falls");
        const auto v = static_cast<std::uint8_t>(bus(D, 8));
        for (int i = 0; i < 2; i++)
            if (chosen(i))
                take(halves_[i], v);
        outputs();
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t>) override {
        if (channel != "look")
            return;
        const Glass glass{64, 9, 1.27, 0.15};
        const double volts = voltage(VDD) - voltage(VO);
        const std::uint8_t dark = glass.darkness(volts, true), pale = glass.darkness(volts, false);
        auto f = frame(128, 64, 0, 0, backlight(voltage(LEDA) - voltage(LEDK), 2.9, 50));
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 128; x++) {
                const Half &h = halves_[x >> 6];
                const int row = (y + h.first) & 63;
                f[static_cast<std::size_t>(6 + y * 128 + x)] =
                    h.on && h.ram[(row >> 3) * 64 + (x & 63)] >> (row & 7) & 1 ? dark : pale;
            }
        emit("frame", f);
    }

    std::vector<MemoryView> memories() override { return {{"left", halves_[0].ram}, {"right", halves_[1].ram}}; }

  private:
    struct Half {
        std::array<std::uint8_t, 512> ram{};
        int page = 0, column = 0, first = 0;
        std::uint8_t out = 0;
        bool on = false;
        Time busy_until = 0;
    };

    bool chosen(int i) const { return bit(CS1 + i) == high_; }

    void outputs() {
        driving_ = enabled_ && bit(RW) && (chosen(0) || chosen(1));
        if (!driving_) {
            fill_bus(D, 8, Level::Z, ns(20));
            return;
        }
        const Half &h = halves_[chosen(0) ? 0 : 1];
        drive_bus(D, 8, bit(DI) ? h.out : (now() < h.busy_until ? 0x80 : 0) | (h.on ? 0 : 0x20) | (bit(RST) ? 0 : 0x10), access_);
    }

    void take(Half &h, std::uint8_t v) {
        if (bit(RW) && !bit(DI))
            return; // the status is there at any time
        if (now() < h.busy_until) {
            warn("busy", "an access while the controller is still busy with the one before. It is lost", h.busy_until - now(), 0);
            return;
        }
        h.busy_until = now() + command_;
        if (bit(DI)) {
            std::uint8_t &cell = h.ram[static_cast<std::size_t>(h.page * 64 + h.column)];
            if (bit(RW))
                h.out = cell; // comes out with the next read
            else
                cell = v;
            h.column = (h.column + 1) & 63;
        } else if (!bit(RST)) {
            return;
        } else if ((v & 0xfe) == 0x3e) {
            h.on = v & 1;
        } else if ((v & 0xc0) == 0x40) {
            h.column = v & 63;
        } else if ((v & 0xf8) == 0xb8) {
            h.page = v & 7;
        } else if ((v & 0xc0) == 0xc0) {
            h.first = v & 63;
        }
    }

    const bool high_;
    Half halves_[2];
    bool driving_ = false, enabled_ = false;
    Time access_ = 0, command_ = 0, rose_ = -kSec, addressed_ = -kSec, data_ = -kSec;
};

} // namespace

THESEUS_MODULE("lcd-128x64", GraphicLcd, kPins)
