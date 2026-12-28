// TIA television interface adaptor. SPDX-License-Identifier: AGPL-3.0-or-later
//
// From the Stella programmer's guide (Atari, 1979), the TIA 1A schematics and the analyses of its counters that
// have been published since. The chip counts the clocks of OSC: 228 for each line, 68 of them in the horizontal
// blank and 160 for the pixels. PHI0 is OSC divided by three, low for one clock and high for two, so that a line
// takes 76 cycles of the CPU. A write is taken when PHI2 falls and counts from the next pixel.
//
//   line         sync from clock 16 to 32, the colour burst from 40 to 52, and the pixels from 68, or from 76 on a
//                line that HMOVE began. VSYNC makes sync of whole lines, VBLANK blanks them
//   WSYNC        RDY low until the next line begins
//   objects      two players, two missiles and the ball each have a counter of 160 pixels that steps with the
//                pixels, and also with the extra clocks of HMOVE. A player or missile shows up five or four
//                pixels after its reset, on the next line; the copies of NUSIZ already on this one. The ball,
//                four pixels after, on this line. Players of two and four times the width start one pixel later
//   playfield    20 bits, each four pixels wide, taken at the start of each; the right half repeats or mirrors
//   colours      players and missiles 0 above 1, above the ball and the playfield, above the background; or the
//                ball and the playfield above all. Score mode colours each half as its player
//   collisions   15 latches, read as D7 and D6
//   inputs       I0 to I3 are low while VBLANK D7 grounds them; I4 and I5 can be latched low with VBLANK D6
//   sound        two channels: a frequency divider of 5 bits, a waveform of AUDC from three counters and a
//                volume of four bits, that each closes a transistor from AUD0 or AUD1 to ground. They step at
//                two moments of each line
//
// The luminance comes out as three bits, LUM0 to LUM2, which pull low for a zero. COL is the colour carrier:
// OSC itself delayed by hue_ns for each hue from 1, with no carrier at all for hue 0 and in the blanks; during
// the burst it has the phase of hue 1. BLK is high during the blanks.
#include <array>
#include <cstdint>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin {
    OSC = 0, PHI0, PHI2, RW, RDY, A0, D0 = 11, CS0 = 19, CS1, CS2, CS3, SYNC, LUM0, BLK = 27, COL, DEL, AUD0, AUD1,
    I0, VCC = 38, VSS, V0A
};
const char *const kPins[] = {"OSC",  "PHI0", "PHI2", "RW",  "RDY", "A0",  "A1",  "A2",  "A3",  "A4",
                             "A5",   "D0",   "D1",   "D2",  "D3",  "D4",  "D5",  "D6",  "D7",  "CS0",
                             "CS1",  "CS2",  "CS3",  "SYNC", "LUM0", "LUM1", "LUM2", "BLK", "COL", "DEL",
                             "AUD0", "AUD1", "I0",   "I1",  "I2",  "I3",  "I4",  "I5",  "VCC", "VSS",
                             "V0A",  "V0B",  "V0C",  "V0D", "V1A", "V1B", "V1C", "V1D"};

constexpr int kLine = 228, kBlank = 68, kWide = 160;
constexpr int kSyncFrom = 16, kSyncTo = 32, kBurstFrom = 40, kBurstTo = 52;
enum Object { P0, P1, M0, M1, BL, PF, kObjects };

class Tia : public Module {
  public:
    explicit Tia(const Params &p) : hue_(ns(p.num("hue_ns", 20))) {}

    void start() override {
        sensitive(OSC, Edge::Rise);
        sensitive(PHI2);
        sensitive(I0 + 4, 2, Edge::Fall);
        for (int i = 0; i < 4; i++)
            fill_bus(I0 + i, 1, Level::Z, 0);
        drive(RDY, Level::Z, 0);
        for (auto &c : counter_)
            c = static_cast<int>(random() % kWide);
    }

    void on_change() override {
        if (changed(OSC) && bit(OSC))
            clock();
        for (int i = 0; i < 2; i++) // a latched input stays low from its first low level
            if (changed(I0 + 4 + i) && !bit(I0 + 4 + i))
                latched_[i] = false;
        if (changed(PHI2)) {
            if (bit(PHI2)) {
                reading_ = selected() && bit(RW);
                if (reading_)
                    drive_bus(D0 + 6, 2, read() >> 6, ns(100));
            } else if (reading_) {
                fill_bus(D0 + 6, 2, Level::Z, ns(30));
                reading_ = false;
            } else if (selected() && !bit(RW)) {
                write(static_cast<unsigned>(bus(A0, 6)),
                      static_cast<std::uint8_t>(sample(D0, 8, ns(100), "write-setup", "data was not stable before the end of the write")));
            }
        }
    }

  private:
    bool selected() const { return !bit(CS0) && bit(CS1) && !bit(CS2) && !bit(CS3); }

    // ---------------------------------------------------------------- the clock

    void clock() {
        if (last_ >= 0)
            period_ = now() - last_;
        last_ = now();
        if (++h_ == kLine) {
            h_ = 0;
            hmove_bar_ = false;
            if (waiting_) { // after PHI0 has fallen, so that the cycle that waited ends one cycle later
                waiting_ = false;
                drive(RDY, Level::Z, ns(40));
            }
        }
        if (h_ % 3 == 0)
            drive(PHI0, false, ns(10));
        else if (h_ % 3 == 1)
            drive(PHI0, true, ns(10));
        if (h_ == 0 || h_ == kLine / 2)
            sound();

        const bool sync = vsync_ || (h_ >= kSyncFrom && h_ < kSyncTo);
        const bool hblank = h_ < kBlank + (hmove_bar_ ? 8 : 0), blank = vblank_ || hblank;
        if (sync != shown_sync_)
            drive(SYNC, sync ? Level::Low : Level::Z, ns(30));
        shown_sync_ = sync;
        if (blank != shown_blank_)
            drive(BLK, blank, ns(30));
        shown_blank_ = blank;

        std::uint8_t colour = 0;
        if (h_ >= kBlank) {
            const int x = h_ - kBlank;
            if (x % 4 == 0) { // the playfield bit of the next four pixels
                int i = x / 4;
                if (i >= 20)
                    i = ctrlpf_ & 1 ? 39 - i : i - 20;
                pf_on_ = playfield_ >> i & 1;
            }
            if (!hblank) // in the bar of HMOVE the objects do not step
                colour = pixel(x);
        }
        if (blank)
            colour = 0;
        const int lum = colour >> 1 & 7;
        if (lum != shown_lum_)
            for (int i = 0; i < 3; i++)
                if ((lum ^ shown_lum_) >> i & 1)
                    drive(LUM0 + i, lum >> i & 1 ? Level::Z : Level::Low, ns(30));
        shown_lum_ = lum;

        int hue = colour >> 4;
        if (!vsync_ && h_ >= kBurstFrom && h_ < kBurstTo)
            hue = 1;
        if (hue && period_ > 0) { // one period of the carrier, as late as the hue asks
            const Time at = ns(20) + (hue - 1) * hue_;
            drive(COL, Level::High, at, Strength::Strong, DelayMode::Transport);
            drive(COL, Level::Low, at + period_ / 2, Strength::Strong, DelayMode::Transport);
        }
    }

    // ---------------------------------------------------------------- the picture

    // The colour of pixel x, and its collisions. The counters of the objects step here.
    std::uint8_t pixel(int x) {
        bool on[kObjects] = {};
        for (int o = P0; o <= BL; o++) {
            on[o] = shows(o);
            step(o);
        }
        follow_players();
        on[PF] = pf_on_;
        if (resmp_[0])
            on[M0] = false;
        if (resmp_[1])
            on[M1] = false;
        collide(on[P0] | on[P1] << 1 | on[M0] << 2 | on[M1] << 3 | on[BL] << 4 | on[PF] << 5);

        const bool left = x < kWide / 2;
        const std::uint8_t pf_colour = ctrlpf_ & 2 ? (left ? colup_[0] : colup_[1]) : colupf_;
        const bool above = ctrlpf_ & 4;
        if (above && (on[PF] || on[BL]))
            return on[PF] ? pf_colour : colupf_;
        if (on[P0] || on[M0])
            return colup_[0];
        if (on[P1] || on[M1])
            return colup_[1];
        if (on[BL])
            return colupf_;
        if (on[PF])
            return pf_colour;
        return colubk_;
    }

    // Where the copies of NUSIZ begin, in pixels from the main one.
    static int copies(std::uint8_t nusiz, int (&at)[3]) {
        switch (nusiz & 7) {
        case 1: at[0] = 0, at[1] = 16; return 2;
        case 2: at[0] = 0, at[1] = 32; return 2;
        case 3: at[0] = 0, at[1] = 16, at[2] = 32; return 3;
        case 4: at[0] = 0, at[1] = 64; return 2;
        case 6: at[0] = 0, at[1] = 32, at[2] = 64; return 3;
        default: at[0] = 0; return 1;
        }
    }

    bool shows(int o) const {
        const int c = counter_[o];
        if (o == BL) {
            const bool enabled = vdelbl_ ? enabl_old_ : enabl_;
            return enabled && c < (1 << (ctrlpf_ >> 4 & 3));
        }
        const int n = o - (o >= M0 ? M0 : P0);
        const std::uint8_t nusiz = nusiz_[n];
        int at[3];
        const int count = copies(nusiz, at);
        if (o >= M0) {
            if (!enam_[n])
                return false;
            const int width = 1 << (nusiz >> 4 & 3);
            for (int i = 0; i < count; i++) {
                const int d = c - at[i];
                if (d >= 0 && d < width && (i || !hidden_[o]))
                    return true;
            }
            return false;
        }
        const int scale = (nusiz & 7) == 5 ? 2 : (nusiz & 7) == 7 ? 4 : 1;
        const std::uint8_t g = vdelp_[n] ? grp_old_[n] : grp_[n];
        for (int i = 0; i < count; i++) {
            const int d = c - at[i] - (scale > 1 ? 1 : 0);
            if (d >= 0 && d < 8 * scale && (i || !hidden_[o])) {
                const int b = d / scale;
                return g >> (refp_[n] ? b : 7 - b) & 1;
            }
        }
        return false;
    }

    void step(int o) {
        if (++counter_[o] == kWide)
            counter_[o] = 0;
        else if (counter_[o] == 40) // past the widest main copy
            hidden_[o] = false;
    }
    // While RESMP holds a missile, it follows the middle of its player.
    void follow_players() {
        for (int n = 0; n < 2; n++)
            if (resmp_[n]) {
                const int s = nusiz_[n] & 7;
                const int middle = s == 5 ? 6 : s == 7 ? 10 : 3;
                counter_[M0 + n] = (counter_[P0 + n] - middle + kWide) % kWide;
                hidden_[M0 + n] = false;
            }
    }

    void collide(unsigned s) {
        auto both = [&](int a, int b) { return (s >> a & 1) && (s >> b & 1); };
        collisions_ |= both(M0, P1) << 0 | both(M0, P0) << 1 | both(M1, P0) << 2 | both(M1, P1) << 3 |
                       both(P0, PF) << 4 | both(P0, BL) << 5 | both(P1, PF) << 6 | both(P1, BL) << 7 |
                       both(M0, PF) << 8 | both(M0, BL) << 9 | both(M1, PF) << 10 | both(M1, BL) << 11 |
                       both(BL, PF) << 12 | both(P0, P1) << 14 | both(M0, M1) << 15;
    }

    // An object reset at the pixel that shows now begins `delay` pixels later.
    void reset_object(int o, int delay) {
        const bool blank = h_ < kBlank + (hmove_bar_ ? 8 : 0);
        counter_[o] = blank ? kWide - (delay - 2) : kWide - (delay - 1);
        hidden_[o] = o != BL; // a player or missile shows its main copy from the next line
    }

    // ---------------------------------------------------------------- the registers

    std::uint8_t read() {
        const unsigned a = static_cast<unsigned>(bus(A0, 4));
        if (a < 8) {
            const unsigned c = collisions_ >> (a * 2) & 3; // the first of the pair is D7
            return static_cast<std::uint8_t>((c & 1) << 7 | (c >> 1 & 1) << 6);
        }
        if (a < 12)
            return dump_ ? 0 : bit(I0 + static_cast<int>(a - 8), false) ? 0x80 : 0;
        if (a < 14) {
            const int i = static_cast<int>(a - 12);
            const bool v = latch_inputs_ ? latched_[i] && bit(I0 + 4 + i) : bit(I0 + 4 + i);
            return v ? 0x80 : 0;
        }
        return 0;
    }

    void write(unsigned a, std::uint8_t v) {
        switch (a) {
        case 0x00: vsync_ = v & 2; break;
        case 0x01:
            vblank_ = v & 2;
            if (bool dump = v & 0x80; dump != dump_) {
                dump_ = dump;
                for (int i = 0; i < 4; i++)
                    drive(I0 + i, dump ? Level::Low : Level::Z, ns(100));
            }
            if (!(v & 0x40))
                latched_[0] = latched_[1] = true;
            latch_inputs_ = v & 0x40;
            break;
        case 0x02:
            if (!waiting_) {
                waiting_ = true;
                drive(RDY, Level::Low, ns(30));
            }
            break;
        case 0x03: h_ = kLine - 3; break; // RSYNC: the line ends soon
        case 0x04:
        case 0x05: nusiz_[a - 4] = v; break;
        case 0x06:
        case 0x07: colup_[a - 6] = v & 0xfe; break;
        case 0x08: colupf_ = v & 0xfe; break;
        case 0x09: colubk_ = v & 0xfe; break;
        case 0x0a: ctrlpf_ = v; break;
        case 0x0b:
        case 0x0c: refp_[a - 0x0b] = v & 8; break;
        case 0x0d: playfield_ = (playfield_ & ~0xfu) | v >> 4; break;
        case 0x0e: {
            unsigned r = 0;
            for (int i = 0; i < 8; i++)
                r |= (v >> i & 1u) << (7 - i);
            playfield_ = (playfield_ & ~0xff0u) | r << 4;
            break;
        }
        case 0x0f: playfield_ = (playfield_ & ~0xff000u) | static_cast<unsigned>(v) << 12; break;
        case 0x10:
        case 0x11: reset_object(P0 + static_cast<int>(a - 0x10), 5); break;
        case 0x12:
        case 0x13: reset_object(M0 + static_cast<int>(a - 0x12), 4); break;
        case 0x14: reset_object(BL, 4); break;
        case 0x15:
        case 0x16: audc_[a - 0x15] = v & 15; break;
        case 0x17:
        case 0x18: audf_[a - 0x17] = v & 31; break;
        case 0x19:
        case 0x1a: audv_[a - 0x19] = v & 15; show_sound(static_cast<int>(a - 0x19)); break;
        case 0x1b:
            grp_[0] = v;
            grp_old_[1] = grp_[1];
            break;
        case 0x1c:
            grp_[1] = v;
            grp_old_[0] = grp_[0];
            enabl_old_ = enabl_;
            break;
        case 0x1d:
        case 0x1e: enam_[a - 0x1d] = v & 2; break;
        case 0x1f: enabl_ = v & 2; break;
        case 0x20:
        case 0x21:
        case 0x22:
        case 0x23:
        case 0x24: hm_[a - 0x20] = static_cast<std::int8_t>(v) >> 4; break;
        case 0x25:
        case 0x26: vdelp_[a - 0x25] = v & 1; break;
        case 0x27: vdelbl_ = v & 1; break;
        case 0x28:
        case 0x29: resmp_[a - 0x28] = v & 2; break;
        case 0x2a: hmove(); break;
        case 0x2b:
            for (auto &m : hm_)
                m = 0;
            break;
        case 0x2c: collisions_ = 0; break;
        default: break;
        }
    }

    // Each object steps 8 more pixels plus its value of HM, in the blank; HM is positive to the left. Early in
    // the blank it also lengthens it by 8 pixels, in which the objects do not step, so that they move by HM.
    void hmove() {
        for (int o = P0; o <= BL; o++)
            for (int i = 0; i < hm_[o] + 8; i++)
                step(o);
        follow_players();
        if (h_ < kBlank)
            hmove_bar_ = true;
    }

    // ---------------------------------------------------------------- the sound

    void sound() {
        for (int c = 0; c < 2; c++) {
            if (++divide_[c] <= audf_[c])
                continue;
            divide_[c] = 0;
            Voice &v = voice_[c];
            const bool five = v.poly5 & 1;
            v.poly5 = static_cast<std::uint8_t>((v.poly5 >> 1) | (((v.poly5 >> 0) ^ (v.poly5 >> 2)) & 1) << 4);
            v.count31 = (v.count31 + 1) % 31;
            const bool edge31 = v.count31 == 0 || v.count31 == 18;
            auto four = [&] {
                v.poly4 = static_cast<std::uint8_t>((v.poly4 >> 1) | (((v.poly4 >> 0) ^ (v.poly4 >> 1)) & 1) << 3);
                v.out = v.poly4 & 1;
            };
            auto three = [&] {
                if (++v.count3 == 3) {
                    v.count3 = 0;
                    v.out = !v.out;
                }
            };
            switch (audc_[c]) {
            case 0:
            case 11: v.out = true; break;
            case 1: four(); break;
            case 2:
                if (edge31)
                    four();
                break;
            case 3:
                if (five)
                    four();
                break;
            case 4:
            case 5: v.out = !v.out; break;
            case 6:
            case 10: v.out = v.count31 < 18; break;
            case 7:
            case 9: v.out = five; break;
            case 8:
                v.poly9 = static_cast<std::uint16_t>((v.poly9 >> 1) | (((v.poly9 >> 0) ^ (v.poly9 >> 4)) & 1) << 8);
                v.out = v.poly9 & 1;
                break;
            case 12:
            case 13: three(); break;
            case 14:
                if (edge31)
                    three();
                break;
            default:
                if (five)
                    three();
            }
            show_sound(c);
        }
    }
    void show_sound(int c) {
        const int on = voice_[c].out ? audv_[c] : 0;
        if (on != shown_volume_[c])
            for (int i = 0; i < 4; i++)
                if ((on ^ shown_volume_[c]) >> i & 1)
                    drive(V0A + 4 * c + i, (on >> i & 1) != 0, ns(50));
        shown_volume_[c] = on;
    }

    struct Voice {
        std::uint8_t poly4 = 15, poly5 = 31;
        std::uint16_t poly9 = 511;
        int count31 = 0, count3 = 0;
        bool out = true;
    };

    Time hue_;
    Time last_ = -1, period_ = 0;
    int h_ = 0;
    bool waiting_ = false, reading_ = false;
    bool vsync_ = false, vblank_ = false, dump_ = false, latch_inputs_ = false;
    bool latched_[2] = {true, true};
    bool hmove_bar_ = false;
    bool shown_sync_ = false, shown_blank_ = false;
    int shown_lum_ = 7;

    std::uint8_t colup_[2] = {}, colupf_ = 0, colubk_ = 0, ctrlpf_ = 0, nusiz_[2] = {};
    bool refp_[2] = {}, enam_[2] = {}, enabl_ = false, enabl_old_ = false;
    bool vdelp_[2] = {}, vdelbl_ = false, resmp_[2] = {};
    std::uint8_t grp_[2] = {}, grp_old_[2] = {};
    unsigned playfield_ = 0; // PF0 bits 4 to 7, PF1 7 to 0 and PF2 0 to 7, from the left
    bool pf_on_ = false;
    int hm_[5] = {};
    int counter_[5] = {};
    bool hidden_[5] = {};
    unsigned collisions_ = 0;

    std::uint8_t audc_[2] = {}, audf_[2] = {}, audv_[2] = {};
    int divide_[2] = {};
    Voice voice_[2];
    int shown_volume_[2] = {};
};

} // namespace

THESEUS_MODULE("tia", Tia, kPins)
