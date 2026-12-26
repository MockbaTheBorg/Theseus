// The logic array of the Sinclair ZX81. SPDX-License-Identifier: AGPL-3.0-or-later
//
// It divides its 6.5 MHz by two for the CPU and makes the picture by letting the CPU run the display file:
//
// - Fetches with A15 high, while the CPU does not halt, are taken at the fall of T2. A byte with D6 low is a
//   character: the chip keeps it and puts 00, a NOP, on the data bus until RD rises.
// - In the refresh that follows, it puts its line counter on A0' to A2' and bits 0 to 5 of the character on A3' to
//   A8', so that the I register and these select a row of the font in the ROM. At the end of the refresh it takes
//   that byte, inverted when bit 7 of the character is set, and shifts it out at 6.5 MHz, a set bit black.
// - A line lasts 207 CPU clocks. Its sync takes clocks 192 to 206, and so does NMI while the NMI generator runs.
//   The line counter counts the syncs.
// - IN from a port with A0 low reads the keys on KBD0 to KBD4 into D0 to D4, USA on D6 and TAPE on D7. D5 reads 1.
//   While the NMI generator is off, it also starts the vertical sync: the lines stop and the line counter stays 0.
// - OUT to any port ends the vertical sync, and the lines begin again. With A0 low it starts the NMI generator, with
//   A1 low it stops it.
// - ROMCS is low for memory cycles with A14 and A15 low, RAMCS for those with A14 high.
//
// VIDEO gives about 0 V for sync, 2.5 V for black and 5 V for white, from switches in the chip. Saving to tape uses
// the same pin, through the vertical sync. The oscillator is the chip's own: the resonator on OSC is not solved.
#include <cmath>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum Pin {
    A0 = 0, A14 = 9, A15, D0, RD = D0 + 8, WR, MREQ, IORQ, M1, HALT, NMI, ROMCS, RAMCS, CLK, OSC, VIDEO, TAPE, USA,
    KBD0, VCC = KBD0 + 5, GND, SYNC_ON, WHITE_ON
};
const char *const kPins[] = {"A0",   "A1",   "A2",   "A3",   "A4",   "A5",    "A6",    "A7",   "A8",   "A14",
                             "A15",  "D0",   "D1",   "D2",   "D3",   "D4",    "D5",    "D6",   "D7",   "RD",
                             "WR",   "MREQ", "IORQ", "M1",   "HALT", "NMI",   "ROMCS", "RAMCS", "CLK", "OSC",
                             "VIDEO", "TAPE", "USA", "KBD0", "KBD1", "KBD2", "KBD3",  "KBD4",  "VCC",  "GND",
                             "SYNC_ON", "WHITE_ON"};

constexpr int kLine = 207, kSyncFrom = 192;
enum : std::uint32_t { kClock, kFetch };

class Ula : public Module {
  public:
    explicit Ula(const Params &p) : hertz_(p.num("frequency", 6.5e6)) {
        if (!(hertz_ >= 1e5 && hertz_ <= 2e7))
            throw std::runtime_error("2c184e: the frequency must be from 100 kHz to 20 MHz");
    }

    void start() override {
        const double k = corner() == Corner::Min ? 0.6 : corner() == Corner::Max ? 1.4 : 1.0;
        t_out_ = ns(25 * k);
        t_data_ = ns(40 * k);
        t_select_ = ns(30 * k);
        for (int pin : {RD, WR, MREQ, IORQ, M1})
            sensitive(pin);
        fill_bus(A0, 9, Level::Z, 0);
        fill_bus(D0, 8, Level::Z, 0);
        drive(NMI, true, 0);
        drive(ROMCS, true, 0);
        drive(RAMCS, true, 0);
        drive(CLK, false, 0);
        show(false, true, 0);
        start_ = now();
        schedule(at(2), kClock);
    }

    void on_change() override {
        const bool mreq = !bit(MREQ), rd = !bit(RD), wr = !bit(WR), iorq = !bit(IORQ), m1 = !bit(M1);
        // Memory selects.
        const bool a14 = bit(A14), a15 = bit(A15);
        if (changed(MREQ)) {
            sensitive(A14, 2, mreq ? Edge::Both : Edge::None);
        }
        put(ROMCS, !(mreq && !a14 && !a15), t_select_, rom_);
        put(RAMCS, !(mreq && a14), t_select_, ram_);

        if (changed(M1) && m1)
            fetch_ = clocks_; // a new fetch, or an acknowledge, in T1 of this clock
        // The fetch ends: the data bus is the CPU's again.
        if (forcing_ && !rd) {
            fill_bus(D0, 8, Level::Z, t_data_);
            forcing_ = false;
        }
        // The refresh after a character: the row of its font.
        if (changed(MREQ) && mreq && !m1 && !rd && !wr && character_ >= 0) {
            drive_bus(A0, 9, (line_ & 7) | (character_ & 0x3f) << 3, t_out_);
            addressing_ = true;
        } else if (changed(MREQ) && !mreq && addressing_) {
            const std::uint8_t row = static_cast<std::uint8_t>(bus(D0, 8));
            fill_bus(A0, 9, Level::Z, t_out_);
            addressing_ = false;
            pattern_ = character_ & 0x80 ? static_cast<std::uint8_t>(~row) : row;
            dots_ = 8;
            character_ = -1;
        }
        // I/O.
        if (iorq && !m1 && rd && !reading_ && !bit(A0)) {
            int v = 0x20 | static_cast<int>(bus(KBD0, 5)) | (bit(USA) ? 0x40 : 0) | (bit(TAPE) ? 0x80 : 0);
            drive_bus(D0, 8, static_cast<std::uint64_t>(v), t_data_);
            reading_ = true;
            if (!nmi_on_ && !vertical_) {
                vertical_ = true;
                line_ = 0;
                end_sync();
            }
        } else if (reading_ && !(iorq && rd)) {
            fill_bus(D0, 8, Level::Z, t_data_);
            reading_ = false;
        }
        if (iorq && !m1 && wr && !writing_) {
            writing_ = true;
            if (!bit(A0))
                nmi_on_ = true;
            if (!bit(A0 + 1))
                nmi_on_ = false;
            if (vertical_) {
                vertical_ = false;
                count_ = 0;
            }
            end_sync();
        } else if (writing_ && !(iorq && wr)) {
            writing_ = false;
        }
    }

    // Each clock of the CPU, at its rising edge; and the fall of T2 of a fetch.
    void on_event(std::uint32_t tag) override {
        if (tag == kFetch) {
            fetch();
            return;
        }
        clocks_++;
        const Time half = at(2 * clocks_ + 1) - now();
        drive(CLK, Level::High, t_out_, Strength::Strong, DelayMode::Transport);
        drive(CLK, Level::Low, half + t_out_, Strength::Strong, DelayMode::Transport);
        if (clocks_ == fetch_ + 1)
            schedule(half, kFetch);
        if (!vertical_ && ++count_ == kLine)
            count_ = 0;
        if (!vertical_ && count_ == kSyncFrom) {
            sync_ = true;
            if (nmi_on_)
                drive(NMI, false, t_out_);
        } else if (sync_ && count_ == 0) {
            line_++;
            end_sync();
        }
        // Two dots.
        for (const Time when : {Time(0), half}) {
            bool black = false;
            if (dots_ > 0) {
                black = pattern_ & 0x80;
                pattern_ = static_cast<std::uint8_t>(pattern_ << 1);
                dots_--;
            }
            show(sync_ || vertical_, !black, when);
        }
        schedule(at(2 * clocks_ + 2) - now(), kClock);
    }

  private:
    Time at(std::uint64_t tick) const { return start_ + static_cast<Time>(std::llround(tick * 1e12 / hertz_)); }

    void put(int pin, bool v, Time delay, bool &was) {
        if (v != was) {
            was = v;
            drive(pin, v, delay);
        }
    }

    void end_sync() {
        sync_ = false;
        drive(NMI, true, t_out_);
    }

    // The fall of T2 of a fetch with A15 high: a character, or an instruction that the CPU runs.
    void fetch() {
        if (bit(M1) || bit(MREQ) || bit(RD) || !bit(A15) || !bit(HALT))
            return;
        const auto v = static_cast<int>(sample(D0, 8, ns(20), "data", "the byte of the display file came too late"));
        if (v & 0x40)
            return;
        character_ = v;
        drive_bus(D0, 8, 0, t_data_);
        forcing_ = true;
    }

    void show(bool sync, bool white, Time when) {
        if (sync != shown_sync_ || first_) {
            shown_sync_ = sync;
            drive(SYNC_ON, level(sync), when, Strength::Strong, DelayMode::Transport);
        }
        white &= !sync;
        if (white != shown_white_ || first_) {
            shown_white_ = white;
            drive(WHITE_ON, level(white), when, Strength::Strong, DelayMode::Transport);
        }
        first_ = false;
    }

    double hertz_;
    Time t_out_ = 0, t_data_ = 0, t_select_ = 0, start_ = 0;
    std::uint64_t clocks_ = 0, fetch_ = ~std::uint64_t(0) >> 1;
    int count_ = 0, line_ = 0, dots_ = 0, character_ = -1;
    std::uint8_t pattern_ = 0;
    bool sync_ = false, vertical_ = false, nmi_on_ = false;
    bool forcing_ = false, addressing_ = false, reading_ = false, writing_ = false;
    bool rom_ = true, ram_ = true, shown_sync_ = false, shown_white_ = false, first_ = true;
};

} // namespace

THESEUS_MODULE("2c184e", Ula, kPins)
