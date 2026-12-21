// Am28F020 flash memory. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Commands work only while VPP is at 12 V. The program, not the chip, times the pulses: 10 us to program a byte
// and 10 ms to erase, each ended by the verify command. A real chip needs many erase pulses, about a hundred;
// here one of full length erases everything.
#include <algorithm>
#include <vector>

#include "theseus/image.h"
#include "theseus/module.h"

using namespace theseus;

namespace {

constexpr int kAddr = 18;
enum { A0 = 0, D0 = kAddr, CE = D0 + 8, OE, WE, VPP, VCC, GND };
const char *const kPins[] = {"A0",  "A1",  "A2",  "A3",  "A4",  "A5", "A6", "A7", "A8", "A9", "A10",
                             "A11", "A12", "A13", "A14", "A15", "A16", "A17", "D0", "D1", "D2", "D3",
                             "D4",  "D5",  "D6",  "D7",  "CE",  "OE", "WE", "VPP", "VCC", "GND"};

class Flash : public Module {
  public:
    explicit Flash(const Params &p) : mem_(1 << kAddr, 0xff), access_(p.num("access_ns", 90)) {
        if (std::string f = p.str("image"); !f.empty())
            load_image(f, mem_, piece_of(p.values));
    }

    void start() override {
        // Datasheets give maximums; the other corners are estimates.
        const double k = corner() == Corner::Max ? 1.0 : corner() == Corner::Typ ? 0.7 : 0.4;
        t_access_ = ns(access_ * k);
        t_oe_ = ns(access_ * 0.4 * k);
        t_off_ = ns(25 * k);
        for (int pin : {CE, OE, WE})
            sensitive(pin);
    }

    void on_change() override {
        const bool write = !bit(CE) && !bit(WE) && bit(OE);
        if (write && !writing_) {
            write_start_ = now();
            write_addr_ = static_cast<std::uint32_t>(bus(A0, kAddr));
        }
        if (!write && writing_) {
            require(now() - write_start_, ns(45), "write-pulse", "write pulse is too short");
            const auto v = static_cast<std::uint8_t>(
                sample(D0, 8, ns(45), "write-setup", "data was not stable before the end of the write"));
            if (voltage(VPP) > 11.3)
                command(v);
            else
                warn("vpp", "write ignored: VPP is not at 12 V");
        }
        writing_ = write;
        const bool read = !bit(CE) && !bit(OE) && bit(WE);
        if (read != reading_) {
            reading_ = read;
            sensitive(A0, kAddr, read ? Edge::Both : Edge::None);
            if (!read)
                fill_bus(D0, 8, Level::Z, t_off_);
        }
        if (read)
            output();
    }

    std::vector<MemoryView> memories() override { return {{"FLASH", mem_, true, true}}; }

  private:
    enum State { Read, Codes, EraseSetup, Erasing, EraseVerify, ProgramSetup, Programming, ProgramVerify };

    void command(std::uint8_t v) {
        if (state_ == ProgramSetup) {
            state_ = Programming;
            addr_ = write_addr_;
            data_ = v;
            began_ = now();
            return;
        }
        if (state_ == EraseSetup && v == 0x20) {
            state_ = Erasing;
            began_ = now();
            return;
        }
        if (state_ == Programming) {
            if (now() - began_ >= 10 * kUs)
                mem_[addr_] &= data_;
            else
                warn("program-pulse", "the byte was not programmed: the pulse was shorter than 10 us");
        }
        if (state_ == Erasing) {
            if (now() - began_ < 9'500 * kUs)
                warn("erase-pulse", "the chip was not erased: the pulse was shorter than 9.5 ms");
            else if (std::any_of(mem_.begin(), mem_.end(), [](std::uint8_t b) { return b != 0 && b != 0xff; }))
                warn("over-erase", "all bytes should be programmed to 00 before an erase"), erase();
            else
                erase();
        }
        switch (v) {
        case 0x00:
        case 0xff:
            state_ = Read;
            break;
        case 0x80:
        case 0x90:
            state_ = Codes;
            break;
        case 0x20:
            state_ = EraseSetup;
            break;
        case 0xa0:
            state_ = EraseVerify;
            addr_ = write_addr_;
            break;
        case 0x40:
            state_ = ProgramSetup;
            break;
        case 0xc0:
            state_ = ProgramVerify;
            break;
        default:
            warn("command", "unknown command");
            state_ = Read;
        }
    }
    void erase() { std::fill(mem_.begin(), mem_.end(), std::uint8_t(0xff)); }

    void output() {
        if (!bus_known(A0, kAddr)) {
            fill_bus(D0, 8, Level::X, 0);
            warn("address", "read from an undefined address");
            return;
        }
        const auto addr = static_cast<std::uint32_t>(bus(A0, kAddr));
        std::uint8_t v = mem_[addr];
        if (state_ != Read && voltage(VPP) <= 11.3)
            state_ = Read; // the command register works only with high voltage
        if (state_ == Codes)
            v = addr & 1 ? 0x2a : 0x01;
        else if (state_ == EraseVerify || state_ == ProgramVerify)
            v = mem_[addr_];
        const Time select = std::max({newest_change(A0, kAddr), changed_at(CE), changed_at(WE)});
        const Time ready = std::max({select + t_access_, changed_at(OE) + t_oe_, now()});
        if (ready > now())
            drive_bus(D0, 8, v, 0, false);
        drive_bus(D0, 8, v, ready - now());
    }

    std::vector<std::uint8_t> mem_;
    double access_;
    Time t_access_ = 0, t_oe_ = 0, t_off_ = 0, write_start_ = 0, began_ = 0;
    State state_ = Read;
    std::uint32_t addr_ = 0, write_addr_ = 0;
    std::uint8_t data_ = 0;
    bool writing_ = false, reading_ = false;
};

} // namespace

THESEUS_MODULE("28f020", Flash, kPins)
