// 8257 programmable DMA controller: four channels. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Behaviour and timing from the Intel 8257/8257-5 datasheet. A channel whose DRQ rises asks the CPU for its bus
// with HRQ. Once HLDA comes, each transfer takes the states S1 to S4, one clock each, at rising edges of CLK:
//   S1  AEN rises; A0..A7 carry the low byte of the address, and the data bus the high byte, which ADSTB latches;
//   S2  the data bus floats, DACK falls and the read strobe falls (MEMR, or IOR for a write to memory);
//   S3  the write strobe falls (IOW, or MEMW for a write to memory); with extended write it falls in S2. A low
//       READY here adds wait states;
//   S4  the strobes and DACK rise. A channel that still asks goes on at S2, or at S1 when the high byte changes.
// TC is high during the last transfer of a block, MARK during every 128th before it. Verify transfers have no
// strobes. Between transfers the chip is a peripheral: with CS low, IOW writes and IOR reads its registers.
#include <algorithm>

#include "theseus/module.h"

using namespace theseus;

namespace {

enum {
    D0 = 0, A0 = 8, IOR = 16, IOW, MEMR, MEMW, CS, CLK, RESET, READY, HLDA, DRQ0, DACK0 = 29, HRQ = 33, AEN, ADSTB,
    TC, MARK
};
const char *const kPins[] = {"D0",    "D1",    "D2",    "D3",   "D4",   "D5",   "D6",    "D7",   "A0",    "A1",
                             "A2",    "A3",    "A4",    "A5",   "A6",   "A7",   "IOR",   "IOW",  "MEMR",  "MEMW",
                             "CS",    "CLK",   "RESET", "READY", "HLDA", "DRQ0", "DRQ1", "DRQ2", "DRQ3", "DACK0",
                             "DACK1", "DACK2", "DACK3", "HRQ",  "AEN",  "ADSTB", "TC",   "MARK", "VCC",   "GND"};

enum State { Idle, S0, S1, S2, S3, S4 };

class Dma : public Module {
  public:
    explicit Dma(const Params &) {}

    void start() override {
        k_ = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.6 : 0.3; // below maximum: estimates
        sensitive(CLK, Edge::Rise);
        for (int pin : {CS, IOR, IOW, RESET})
            sensitive(pin);
        for (auto &c : ch_)
            c.address = static_cast<std::uint16_t>(random()), c.count = static_cast<std::uint16_t>(random());
        reset();
    }

    void on_change() override {
        if (bit(RESET)) {
            if (changed(RESET))
                reset();
            return;
        }
        if (changed(CLK) && bit(CLK))
            clock();
        if (state_ == Idle || state_ == S0)
            peripheral();
    }

  private:
    struct Channel {
        std::uint16_t address = 0, count = 0; // count: transfers left minus one, then the mode in bits 14 and 15
    };

    Time ns_k(double t) const { return ns(t * k_); }

    void reset() {
        mode_ = 0, status_ = 0, first_last_ = false;
        state_ = Idle;
        drive(HRQ, false, 0), drive(AEN, false, 0), drive(ADSTB, false, 0), drive(TC, false, 0), drive(MARK, false, 0);
        for (int i = 0; i < 4; i++)
            drive(DACK0 + i, true, 0);
        release(0);
        reading_ = writing_ = false;
    }

    // Lets go of the buses and the strobes, as a peripheral does.
    void release(Time delay) {
        fill_bus(A0, 8, Level::Z, delay);
        fill_bus(IOR, 4, Level::Z, delay);
        if (!reading_)
            fill_bus(D0, 8, Level::Z, delay);
    }

    // ---- the CPU's side
    void peripheral() {
        const bool write = !bit(CS) && !bit(IOW), read = !bit(CS) && !bit(IOR) && !write;
        if (write && !writing_)
            write_start_ = now();
        if (!write && writing_) {
            require(now() - write_start_, ns(200), "write-pulse", "write pulse is too short");
            write_register(static_cast<int>(bus(A0, 4)),
                           static_cast<std::uint8_t>(sample(D0, 8, ns(200), "write-setup",
                                                            "data was not stable before the end of the write")));
        }
        writing_ = write;
        if (read && !reading_) {
            const std::uint8_t v = read_register(static_cast<int>(bus(A0, 4)));
            drive_bus(D0, 8, v, 0, false);
            drive_bus(D0, 8, v, ns_k(300));
        } else if (!read && reading_) {
            fill_bus(D0, 8, Level::Z, ns_k(150));
            if (read_address_ < 8)
                first_last_ = !first_last_;
        }
        reading_ = read;
    }

    void write_register(int a, std::uint8_t v) {
        if (a & 8) {
            if (a == 8)
                mode_ = v, first_last_ = false;
            return;
        }
        // With autoload, what is written to channel 2 also goes to channel 3, which keeps it for the reload.
        for (int i : {a >> 1, (mode_ & 0x80) && a >> 1 == 2 ? 3 : -1}) {
            if (i < 0)
                continue;
            std::uint16_t &r = a & 1 ? ch_[i].count : ch_[i].address;
            r = first_last_ ? static_cast<std::uint16_t>((r & 0xff) | v << 8) : static_cast<std::uint16_t>((r & 0xff00) | v);
        }
        first_last_ = !first_last_;
    }

    std::uint8_t read_register(int a) {
        read_address_ = a;
        if (a & 8) {
            const std::uint8_t s = status_;
            status_ &= 0x10; // reading clears the TC bits
            return s;
        }
        const std::uint16_t r = a & 1 ? ch_[a >> 1].count : ch_[a >> 1].address;
        return static_cast<std::uint8_t>(first_last_ ? r >> 8 : r);
    }

    // ---- transfers
    int asking() const { // the channel that asks first: 0 has the highest priority, or the next after the last
        for (int n = 0; n < 4; n++) {
            const int i = mode_ & 0x10 ? (last_ + 1 + n) & 3 : n;
            if ((mode_ >> i & 1) && bit(DRQ0 + i))
                return i;
        }
        return -1;
    }

    void clock() {
        const Time t = ns_k(250);
        switch (state_) {
        case Idle:
            if (asking() >= 0)
                drive(HRQ, true, ns_k(160)), state_ = S0;
            break;
        case S0:
            if (!bit(HLDA))
                break;
            if (channel_ = asking(); channel_ < 0) {
                drive(HRQ, false, ns_k(160)), state_ = Idle;
                break;
            }
            writing_ = reading_ = false;
            drive(AEN, true, ns_k(300));
            begin(true, t);
            break;
        case S1:
            drive(ADSTB, false, ns_k(150));
            fill_bus(D0, 8, Level::Z, ns_k(150) + ns(15)); // after ADSTB falls, before the strobes
            strobes(t, true);
            state_ = S2;
            break;
        case S2:
            strobes(t, false);
            state_ = S3;
            break;
        case S3:
            if (!sample(READY, 1, ns(30), "ready-setup", "READY changed too close to the clock"))
                break; // a wait state
            end(t);
            break;
        case S4:
            next(t);
            break;
        }
    }

    // A transfer starts: S1 puts out the whole address, S2 only the low byte.
    void begin(bool whole, Time t) {
        const Channel &c = ch_[channel_];
        drive_bus(A0, 8, c.address & 0xff, t);
        if (whole) {
            drive_bus(D0, 8, c.address >> 8, ns_k(300));
            drive(ADSTB, true, ns_k(200));
            state_ = S1;
        } else {
            strobes(t, true);
            state_ = S2;
        }
    }

    int kind() const { return ch_[channel_].count >> 14; } // 0 verify, 1 write to memory, 2 read from memory

    // S2 (first) lowers the read strobe and DACK, and with extended write also the write strobe; S3 the write strobe.
    void strobes(Time t, bool first) {
        const int k = kind();
        const int read = k == 1 ? IOR : MEMR, write = k == 1 ? MEMW : IOW;
        if (first) {
            drive(DACK0 + channel_, false, ns_k(300));
            const Channel &c = ch_[channel_];
            if ((c.count & 0x3fff) == 0)
                drive(TC, true, ns_k(400));
            else if ((c.count & 0x7f) == 0)
                drive(MARK, true, ns_k(400));
            if (k == 1 || k == 2) {
                drive(read == IOR ? MEMR : IOR, true, t), drive(write == MEMW ? IOW : MEMW, true, t); // the others
                drive(read, false, t);
                drive(write, !(mode_ & 0x20), t);
            } else {
                fill_bus(IOR, 4, Level::Z, 0);
            }
        } else if (k == 1 || k == 2) {
            drive(write, false, t);
        }
    }

    // S4: the strobes end, and the address and count move on.
    void end(Time t) {
        const int k = kind();
        if (k == 1 || k == 2)
            for (int pin = IOR; pin <= MEMW; pin++)
                drive(pin, true, t);
        drive(DACK0 + channel_, true, ns_k(300));
        drive(TC, false, ns_k(400)), drive(MARK, false, ns_k(400));
        Channel &c = ch_[channel_];
        const std::uint16_t high = c.address >> 8;
        const bool last = (c.count & 0x3fff) == 0;
        c.address++;
        c.count = static_cast<std::uint16_t>((c.count & 0xc000) | ((c.count - 1) & 0x3fff));
        changed_high_ = c.address >> 8 != high;
        last_ = channel_;
        if (last) {
            status_ |= static_cast<std::uint8_t>(1 << channel_);
            if (mode_ & 0x40)
                mode_ &= static_cast<std::uint8_t>(~(1 << channel_));
            if ((mode_ & 0x80) && channel_ == 2) {
                ch_[2] = ch_[3];
                status_ |= 0x10;
            }
        }
        state_ = S4;
    }

    // After S4: another transfer if a channel still asks and the CPU still holds, or back to the CPU.
    void next(Time t) {
        const int i = bit(HLDA) ? asking() : -1;
        if (i < 0) {
            drive(AEN, false, ns_k(300));
            drive(HRQ, false, ns_k(160));
            release(ns_k(150));
            state_ = Idle;
            return;
        }
        const bool whole = i != channel_ || changed_high_;
        channel_ = i;
        begin(whole, t);
    }

    Channel ch_[4];
    std::uint8_t mode_ = 0, status_ = 0;
    bool first_last_ = false, changed_high_ = false;
    State state_ = Idle;
    int channel_ = 0, last_ = 3, read_address_ = 0;
    bool reading_ = false, writing_ = false;
    Time write_start_ = 0;
    double k_ = 1;
};

} // namespace

THESEUS_MODULE("8257", Dma, kPins)
