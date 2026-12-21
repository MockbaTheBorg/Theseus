// The board "1.8TFT SPI 128x160": a colour TFT with the Sitronix ST7735S and a slot for an SD card.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Sources: Sitronix ST7735 and ST7735R datasheets; the ST7735S has the same commands. The controller takes
// 4-line serial data only: SDA is sampled at the rising edge of SCK, A0 (D/CX) with the last bit of each byte. Reading back is not modelled,
// as the board does not bring out the line for it. The glass shows the memory turned by half a turn, so that
// MADCTL with MX and MY set, as libraries send for their rotation 0, gives an upright picture.
//
// J1 bridges the regulator (marked 65Z5 on one such board): closed, VCC feeds the display and the card
// directly. The card in the slot is the one of ../../storage/sd_spi.h; 1K resistors in series with its four
// lines let it work with 5 V logic, as the clamp diodes of the card take the rest.
#include <array>

#include "../../storage/sd_spi.h"
#include "../lcd.h"

using namespace theseus;

namespace {

enum { VCC, GND, CS, RESET, A0, SDA, SCK, LED, SD_CS, SD_MOSI, SD_MISO, SD_SCK };
const char *const kPins[] = {"VCC", "GND", "CS", "RESET", "A0", "SDA", "SCK", "LED", "SD_CS", "SD_MOSI", "SD_MISO", "SD_SCK"};

constexpr int kWide = 128, kHigh = 160; // dots of the glass

class Tft : public SdSlot {
  public:
    explicit Tft(const Params &p) {
        const std::string tab = p.str("tab", "black");
        if (tab != "black" && tab != "green" && tab != "red")
            throw std::runtime_error("tft-st7735: tab must be black, green or red");
        if (tab == "green") // GM = 00: 132 x 162 in memory, the glass on columns 2 to 129 and rows 1 to 160
            w_ = 132, h_ = 162, left_ = 2, top_ = 1;
        bgr_panel_ = tab != "black";
        j1_ = p.str("j1", "closed") == "closed";
        make_card(p);
        ram_.resize(static_cast<std::size_t>(w_ * h_ * 3));
    }

    void start() override {
        for (std::uint8_t &b : ram_)
            b = static_cast<std::uint8_t>(random());
        sensitive(RESET, Edge::Both);
        sensitive(CS, Edge::Both);
        sensitive(SCK, Edge::Rise);
        start_card({SD_CS, SD_SCK, SD_MOSI, SD_MISO}, true);
        reset();
    }

    void on_change() override {
        card_change();
        if (changed(SD_CS) && !bit(SD_CS))
            check_inputs({SD_CS, SD_MOSI, SD_SCK}, 5.8); // 1K in series with each line of the card
        if (changed(RESET)) {
            if (!bit(RESET))
                reset_at_ = now();
            else {
                require(now() - reset_at_, ns(9000), "reset-pulse", "RESET must stay low for 9 us");
                reset();
            }
        }
        if (!bit(RESET))
            return;
        if (changed(CS)) {
            count_ = 0;
            if (!bit(CS))
                check_inputs({CS, A0, SDA, SCK});
        }
        if (!changed(SCK) || !bit(SCK) || bit(CS))
            return;
        require(now() - rose_, ns(66), "clock-cycle", "SCK is faster than 15 MHz");
        rose_ = now();
        shift_ = static_cast<std::uint8_t>(shift_ << 1 | bit(SDA));
        if (++count_ < 8)
            return;
        count_ = 0;
        if (now() < busy_until_) {
            warn("busy", "a byte came while the controller was still resetting: it was lost");
            return;
        }
        bit(A0) ? data(shift_) : command(shift_);
    }

    void on_input(std::string_view channel, std::span<const std::uint8_t>) override {
        if (channel != "look")
            return;
        auto f = frame(kWide, kHigh, 0, 0, backlight(voltage(LED) - voltage(GND), 2.9, 10));
        f.resize(6 + static_cast<std::size_t>(kWide * kHigh * 3));
        const bool blank = asleep_ || !on_; // the glass lets all light through
        for (int y = 0; y < kHigh; y++) {
            const int row = shown_row(top_ + kHigh - 1 - y);
            for (int x = 0; x < kWide; x++) {
                std::uint8_t *to = &f[static_cast<std::size_t>(6 + (y * kWide + x) * 3)];
                if (blank || row < 0) {
                    to[0] = to[1] = to[2] = blank ? 255 : 0;
                    continue;
                }
                const std::uint8_t *c = &ram_[static_cast<std::size_t>((row * w_ + left_ + kWide - 1 - x) * 3)];
                const bool swap = bgr_panel_ != bgr_; // the order of the dots on the glass, and that of MADCTL
                for (int i = 0; i < 3; i++) {
                    std::uint8_t v = c[swap ? 2 - i : i];
                    if (idle_)
                        v = v & 0x80 ? 255 : 0;
                    to[i] = inverted_ ? static_cast<std::uint8_t>(255 - v) : v;
                }
            }
        }
        emit("frame", f);
    }

    std::vector<MemoryView> memories() override {
        std::vector<MemoryView> m = card_memories(); // first: it is saved to the image
        if (!m.empty()) // without a card there is nothing to save, and the frame memory must not take its place
            m.push_back({"Frame memory", ram_, true, false});
        return m;
    }

  private:
    void check_inputs(std::initializer_list<int> pins, double most = 3.9) {
        const double supply = voltage(VCC) - voltage(GND);
        if (j1_ && supply > 3.7)
            warn("j1-closed", "J1 is closed, so VCC reaches the display and the card directly: it must not exceed 3.6 V");
        if (!j1_ && supply < 4.3)
            warn("j1-open", "J1 is open: the regulator needs about 4.3 V at VCC. Close J1 for a 3.3 V supply");
        for (const int pin : pins)
            if (voltage(pin) - voltage(GND) > most)
                warn("over-voltage", most < 5 ? "an input of the display is above 3.6 V: the board has no level shifters for it"
                                              : "an input of the card is above 5.5 V");
    }

    void reset() {
        asleep_ = true, on_ = inverted_ = idle_ = partial_ = bgr_ = false;
        madctl_ = 0, colmod_ = 6;
        xs_ = 0, xe_ = w_ - 1, ys_ = 0, ye_ = h_ - 1;
        tfa_ = 0, vsa_ = h_, ssa_ = 0, psl_ = 0, pel_ = h_ - 1;
        cmd_ = -1;
        busy_until_ = now() + ms(5);
    }

    static Time ms(double v) { return ns(v * 1e6); }

    // The row of memory that a row of the glass shows, or -1 for black.
    int shown_row(int r) const {
        if (partial_ && (psl_ <= pel_ ? r < psl_ || r > pel_ : r < psl_ && r > pel_))
            return -1;
        if (r >= tfa_ && r < tfa_ + vsa_ && vsa_ > 0) {
            int m = ssa_ + (r - tfa_);
            if (m >= tfa_ + vsa_)
                m -= vsa_;
            return m >= 0 && m < h_ ? m : -1;
        }
        return r;
    }

    void command(std::uint8_t c) {
        cmd_ = c, n_ = 0;
        switch (c) {
        case 0x01: // SWRESET
            reset();
            busy_until_ = now() + ms(asleep_ ? 5 : 120);
            break;
        case 0x10: asleep_ = true; break;  // SLPIN
        case 0x11: asleep_ = false; break; // SLPOUT
        case 0x12: partial_ = true; break; // PTLON
        case 0x13: partial_ = false; break; // NORON
        case 0x20: inverted_ = false; break;
        case 0x21: inverted_ = true; break;
        case 0x28: on_ = false; break;
        case 0x29: on_ = true; break;
        case 0x2c: x_ = xs_, y_ = ys_, have_ = 0; break; // RAMWR
        case 0x38: idle_ = false; break;
        case 0x39: idle_ = true; break;
        case 0x04: case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x0e: case 0x0f: case 0x2e:
        case 0xda: case 0xdb: case 0xdc:
            warn("read", "reading from the ST7735S is not modelled: the board has no line for it");
            break;
        default: break; // the rest set up the panel and the voltages, or take parameters
        }
    }

    void data(std::uint8_t d) {
        const int n = n_++;
        auto word = [&](int &hi_lo, int index) { // two-byte parameters, the high byte first
            hi_lo = index % 2 == 0 ? (hi_lo & 0xff) | d << 8 : (hi_lo & 0xff00) | d;
        };
        switch (cmd_) {
        case 0x2a: // CASET
            if (n < 2) word(xs_, n); else if (n < 4) word(xe_, n);
            break;
        case 0x2b: // RASET
            if (n < 2) word(ys_, n); else if (n < 4) word(ye_, n);
            break;
        case 0x2c: pixel_byte(d); break;
        case 0x30: // PTLAR
            if (n < 2) word(psl_, n); else if (n < 4) word(pel_, n);
            break;
        case 0x33: // SCRLAR
            if (n < 2) word(tfa_, n); else if (n < 4) word(vsa_, n);
            break;
        case 0x37: // VSCSAD
            if (n < 2) word(ssa_, n);
            break;
        case 0x36: // MADCTL
            madctl_ = d, bgr_ = d & 0x08;
            break;
        case 0x3a: // COLMOD
            colmod_ = d & 7;
            if (colmod_ != 3 && colmod_ != 5 && colmod_ != 6)
                warn("colmod", "COLMOD knows 3 (12 bits), 5 (16 bits) and 6 (18 bits) for each dot");
            break;
        case -1: warn("no-command", "data before the first command"); break;
        default: break;
        }
    }

    void pixel_byte(std::uint8_t d) {
        bytes_[have_++] = d;
        const auto b = bytes_;
        auto six = [](int v, int bits) { return static_cast<std::uint8_t>(bits == 4 ? v << 4 | v : bits == 5 ? v << 3 | v >> 2 : v << 2 | v >> 4); };
        if (colmod_ == 5 && have_ == 2) { // RRRRRGGG GGGBBBBB
            have_ = 0;
            put(six(b[0] >> 3, 5), six((b[0] & 7) << 3 | b[1] >> 5, 6), six(b[1] & 0x1f, 5));
        } else if (colmod_ == 3 && have_ == 3) { // RRRRGGGG BBBBRRRR GGGGBBBB: two dots
            have_ = 0;
            put(six(b[0] >> 4, 4), six(b[0] & 15, 4), six(b[1] >> 4, 4));
            put(six(b[1] & 15, 4), six(b[2] >> 4, 4), six(b[2] & 15, 4));
        } else if (colmod_ != 5 && colmod_ != 3 && have_ == 3) { // RRRRRR-- GGGGGG-- BBBBBB--
            have_ = 0;
            put(static_cast<std::uint8_t>(b[0] | b[0] >> 6), static_cast<std::uint8_t>(b[1] | b[1] >> 6),
                static_cast<std::uint8_t>(b[2] | b[2] >> 6));
        }
    }

    // MADCTL: MV exchanges the counters of columns and rows, then MX and MY mirror them.
    void put(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        const bool my = madctl_ & 0x80, mx = madctl_ & 0x40, mv = madctl_ & 0x20;
        const int a = mv ? y_ : x_, c = mv ? x_ : y_;
        const int col = mx ? w_ - 1 - a : a, row = my ? h_ - 1 - c : c;
        if (col >= 0 && col < w_ && row >= 0 && row < h_) {
            std::uint8_t *to = &ram_[static_cast<std::size_t>((row * w_ + col) * 3)];
            to[0] = r, to[1] = g, to[2] = b;
        }
        if (++x_ > xe_) {
            x_ = xs_;
            if (++y_ > ye_)
                y_ = ys_;
        }
    }

    std::vector<std::uint8_t> ram_;
    int w_ = kWide, h_ = kHigh, left_ = 0, top_ = 0;
    bool bgr_panel_ = false, j1_ = true;
    bool asleep_ = true, on_ = false, inverted_ = false, idle_ = false, partial_ = false, bgr_ = false;
    int madctl_ = 0, colmod_ = 6, cmd_ = -1, n_ = 0;
    int xs_ = 0, xe_ = 0, ys_ = 0, ye_ = 0, x_ = 0, y_ = 0;
    int tfa_ = 0, vsa_ = 0, ssa_ = 0, psl_ = 0, pel_ = 0;
    std::array<std::uint8_t, 3> bytes_{};
    int have_ = 0, count_ = 0;
    std::uint8_t shift_ = 0;
    Time rose_ = -kSec, reset_at_ = -kSec, busy_until_ = 0;
};

} // namespace

THESEUS_MODULE("tft-st7735", Tft, kPins)
