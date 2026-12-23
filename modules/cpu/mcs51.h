// MCS-51 microcontrollers, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Sources: Philips 80C31/80C32 (2000) and Intel 87C51 (1995) datasheets, Intel MCS-51 User's Manual, Atmel AT89S52,
// AT89C52 and AT89C51RC2 datasheets.
//
// A machine cycle has twelve clocks, numbered 0 (S1P1) to 11 (S6P2). Code is read twice in a cycle: the
// address goes out at 2 and 8, and the byte is taken at 7 and 1. Instructions do their work at clock 7 of
// their last cycle, before the next address goes out; ports change at clock 0 that follows.
//
// Ports 1 to 3 hold their ones weakly, like the real ones. The strong pull-up that helps for two clocks after
// a rising edge is left out. So are the ONCE mode and the encryption and lock bits of the EPROM.
//
// Newer chips add registers, which `Kind::extras` names: two data pointers, a watchdog, the programmable counter
// array (PCA) with five modules at P1.3 to P1.7, a mode with six clocks in a cycle (X2) and RAM inside that MOVX
// reaches. Left out of those: the reset pulse that the watchdog puts out at RST, programming through the pins and
// the boot ROM, and the bits of CKCON that keep single parts at the speed of X1.
#pragma once

#include <array>
#include <bit>
#include <vector>

#include "disassemble/mcs51.h"
#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus {

class Mcs51 : public Module, public CpuDebug {
  public:
    enum Extra : unsigned {
        kAuxr = 1,          // AUXR with ALE off, AUXR1 with the second data pointer in place of the first
        kAddressing = 2,    // SADDR, SADEN and the framing error of the serial port
        kIph = 4,           // four levels of interrupts
        kDp1 = 8,           // the second data pointer at 84h, with DPS in AUXR1 (Atmel AT89S)
        kWatchdog = 16,     // WDTRST
        kWdtPrescaler = 32, // WDTPRG
        kPca = 64,
        kX2 = 128,          // CKCON
        kPhilips = kAuxr | kAddressing | kIph,
    };
    struct Kind {
        int ram;          // bytes inside
        int rom;          // bytes of program memory inside
        bool timer2;
        bool wakes;       // an interrupt always ends power-down; otherwise WUPD allows it
        double megahertz; // without a parameter "grade"
        unsigned extras = kPhilips;
        int xram = 0; // bytes of RAM inside that MOVX reaches
    };
    enum { P0 = 0, P1 = 8, P2 = 16, P3 = 24, RST = 32, ALE, PSEN, EA, XTAL1, XTAL2, VCC, VSS, COUNT };

    Mcs51(const Params &p, const Kind &k) : kind_(k), rom_(k.rom, 0xff), ram_(k.ram), xram_(k.xram) {
        x2_fuse_ = (k.extras & kX2) && p.flag("x2", false);
        kind_.timer2 = p.flag("timer2", k.timer2);
        period_ = static_cast<Time>(1e6 / p.num("grade", k.megahertz) * 0.99) * (kNs / 1000);
        if (const std::string f = p.str("image"); k.rom && !f.empty())
            load_image(f, rom_);
    }

    void start() override {
        control_ = Delay{8, 16, 30}.at(corner());
        address_ = Delay{10, 22, 45}.at(corner());
        port_ = Delay{10, 30, 70}.at(corner());
        setup_ = Delay{10, 30, 70}.at(corner());
        echo_ = is_analog(XTAL1) || is_analog(XTAL2);
        for (std::uint8_t &b : ram_)
            b = static_cast<std::uint8_t>(random());
        for (std::uint8_t &b : xram_)
            b = static_cast<std::uint8_t>(random());
        clear();
        sfr(PCON) = 0x10; // power has been off
        pc_ = static_cast<std::uint16_t>(random());
        sensitive(XTAL1, echo_ || has(kX2) ? Edge::Both : Edge::Rise);
        sensitive(RST);
        drive(RST, Level::Low, 0, Strength::Weak); // a resistor of 40k to 225k to ground
        drive(ALE, true, 0);
        drive(PSEN, true, 0);
        drive(XTAL2, !bit(XTAL1), 0);
        if (bit(RST))
            hold();
        else
            show_all();
    }

    void on_change() override {
        if (changed(RST) && bit(RST))
            hold(); // the ports do not wait for the clock
        if (asleep_) {
            wake();
            return;
        }
        if (changed(XTAL1)) {
            if (echo_)
                drive(XTAL2, !bit(XTAL1), control_);
            if (bit(XTAL1)) {
                require(now() - edge_, x2() ? 2 * period_ : period_, "clock-fast", "the clock is faster than this speed grade allows");
                edge_ = now();
                clock();
            } else if (x2()) { // the second half of a clock is a clock of its own
                clock();
            }
        }
    }

    std::vector<MemoryView> memories() override {
        std::vector<MemoryView> all{{"RAM", ram_}};
        if (kind_.rom)
            all.push_back({"EPROM", rom_, false, true});
        if (!xram_.empty())
            all.push_back({"XRAM", xram_});
        return all;
    }
    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return at_; }
    std::uint64_t instructions() const override { return count_; }
    std::int64_t code(std::uint64_t a) const override {
        return a >= 0x10000 ? -1 : inside(static_cast<std::uint16_t>(a)) ? rom_[a] : seen_[a];
    }
    // Internal RAM as direct and indirect addresses reach it, the SFRs, and the external data of MOVX. R0 to R7
    // used by name are not watched.
    std::vector<std::string> spaces() const override { return {"data", "SFR", "xdata"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(
            mcs51_text([this](std::uint16_t x) { return static_cast<int>(code(x)); }, static_cast<std::uint16_t>(a)),
            {"acall", "lcall"});
    }
    std::vector<RegisterView> registers() const override {
        auto s = [&](int a) { return std::uint64_t(sfr_[a - 0x80]); };
        std::vector<RegisterView> r{{"PC", at_, 16}, {"A", s(ACC), 8}, {"B", s(B), 8}, {"PSW", psw(), 8}, {"SP", s(SP), 8},
                                    {"DPTR", s(DPH) << 8 | s(DPL), 16}};
        for (int i = 0; i < 8; i++)
            r.push_back({"R" + std::to_string(i), ram_[(s(PSW) & 0x18) + i], 8});
        for (const auto &[name, a] : std::initializer_list<std::pair<const char *, int>>{
                 {"P0", 0x80}, {"P1", 0x90}, {"P2", 0xa0}, {"P3", 0xb0}, {"IE", IE}, {"IP", IP}, {"TCON", TCON},
                 {"TMOD", TMOD}, {"TL0", TL0}, {"TH0", TH0}, {"TL1", TL1}, {"TH1", TH1}, {"SCON", SCON}, {"PCON", PCON}})
            r.push_back({name, s(a), 8});
        if (has(kPca))
            for (const auto &[name, a] : std::initializer_list<std::pair<const char *, int>>{
                     {"CCON", CCON}, {"CMOD", CMOD}, {"CL", CL}, {"CH", CH}})
                r.push_back({name, s(a), 8});
        return r;
    }

  private:
    enum Sfr {
        SP = 0x81, DPL, DPH, PCON = 0x87, TCON, TMOD, TL0, TL1, TH0, TH1, AUXR, SCON = 0x98, SBUF, AUXR1 = 0xa2,
        IE = 0xa8, SADDR, IPH = 0xb7, IP, SADEN, T2CON = 0xc8, T2MOD, RCAP2L, RCAP2H, TL2, TH2, PSW = 0xd0,
        ACC = 0xe0, B = 0xf0,
        DP1L = 0x84, DP1H, CKCON = 0x8f, WDTRST = 0xa6, WDTPRG, CCON = 0xd8, CMOD, CCAPM0, CL = 0xe9, CCAP0L,
        CH = 0xf9, CCAP0H
    };
    bool has(unsigned e) const { return kind_.extras & e; }
    bool x2() { return sfr(CKCON) & 1; }
    static constexpr int C = 0x80, AC = 0x40, OV = 0x04;

    std::uint8_t &sfr(int a) { return sfr_[a - 0x80]; }
    std::uint8_t psw() const {
        return static_cast<std::uint8_t>((sfr_[PSW - 0x80] & 0xfe) | (std::popcount(sfr_[ACC - 0x80]) & 1));
    }
    std::uint16_t dptr() { return static_cast<std::uint16_t>(sfr(DPH) << 8 | sfr(DPL)); }

    // ------------------------------------------------------------ reset and power-down

    void clear() {
        const std::uint8_t power = sfr(PCON) & 0x10;
        sfr_.fill(0);
        sfr(0x80) = sfr(0x90) = sfr(0xa0) = sfr(0xb0) = 0xff;
        sfr(SP) = 7;
        sfr(PCON) = power;
        sfr(CKCON) = x2_fuse_;
        other_dptr_ = 0;
        dog_on_ = false;
        dog_ = dog_step_ = 0;
        pca_out_ = 0xff;
        pc_ = 0;
        phase_ = 7;
        cycle_ = 0;
        cycles_ = 1;
        kind_of_bus_ = Code;
        call_ = -1;
        serving_ = asked_ = 0;
        idle_ = blocked_ = false;
        sm0_ = error_ = false;
        tx_bits_ = rx_bits_ = shift_out_ = shift_in_ = 0;
        alternate_ = 0xff;
        clock_out_ = true;
        pins_ = old_pins_ = 0xff;
        old_p1_ = p1_ = 3;
    }

    void hold() {
        const bool again = held_;
        held_ = reset_ = true;
        if (asleep_) {
            asleep_ = false;
            sensitive(XTAL1, echo_ || has(kX2) ? Edge::Both : Edge::Rise);
            sensitive(P3 + 2, 2, Edge::None);
        }
        if (again)
            return;
        clear();
        drive(ALE, true, control_);
        drive(PSEN, true, control_);
        show_all();
    }

    void sleep() {
        asleep_ = true;
        sensitive(XTAL1, Edge::None);
        sensitive(P3 + 2, 2, Edge::Both);
        drive(XTAL2, true, control_);
        drive(ALE, false, control_);
        drive(PSEN, false, control_);
        release_bus();
        show_all();
        wake();
    }

    // The oscillator of a real chip needs milliseconds to start again. Here it continues at once.
    void wake() {
        if (!kind_.wakes && !(sfr(AUXR1) & 8))
            return;
        const int ie = sfr(IE);
        for (int i = 0; i < 2; i++)
            if ((ie & 0x80) && (ie >> (2 * i) & 1) && !bit(P3 + 2 + i)) {
                asleep_ = false;
                sfr(PCON) &= 0xfd;
                sensitive(XTAL1, echo_ || has(kX2) ? Edge::Both : Edge::Rise);
                sensitive(P3 + 2, 2, Edge::None);
                drive(ALE, true, control_);
                drive(PSEN, true, control_);
                asked_ |= 1 << (2 * i);
                poll();
                return;
            }
    }

    // ------------------------------------------------------------ ports

    void show(int port) {
        std::uint8_t v = sfr(0x80 + 16 * port);
        if (port == 3)
            v &= alternate_;
        if (port == 1 && !clock_out_)
            v &= 0xfe;
        if (port == 1)
            v &= pca_out_;
        const int first = 8 * port;
        for (unsigned change = all_[port] ? 0xff : v ^ shown_[port]; change; change &= change - 1) {
            const int i = std::countr_zero(change);
            if (!(v >> i & 1))
                drive(first + i, Level::Low, port_, Strength::Strong, DelayMode::Transport);
            else if (port == 0)
                drive(first + i, Level::Z, port_, Strength::Strong, DelayMode::Transport);
            else
                drive(first + i, Level::High, port_, Strength::Weak, DelayMode::Transport);
        }
        shown_[port] = v;
        all_[port] = false;
    }
    void show_all() {
        for (int i = 0; i < 4; i++) {
            all_[i] = true;
            show(i);
        }
        dirty_ = 0;
    }
    void alternate(int bit, bool v) {
        const auto n = static_cast<std::uint8_t>(v ? alternate_ | 1 << bit : alternate_ & ~(1 << bit));
        if (n != alternate_) {
            alternate_ = n;
            show(3);
        }
    }

    // The two bytes of an address go out with strong drivers, whatever the ports hold.
    void address(int high, int low) {
        drive_bus(P0, 8, low, address_);
        if (!all_[2] || high != high_)
            drive_bus(P2, 8, high, address_);
        high_ = high;
        all_[0] = all_[2] = true;
        sfr(0x80) = 0xff;
    }
    void float_bus() { fill_bus(P0, 8, Level::Z, control_); }
    void release_bus() {
        for (const int port : {0, 2})
            if (all_[port])
                show(port);
    }

    // ------------------------------------------------------------ the twelve clocks

    bool inside(std::uint16_t a) const { return a < kind_.rom && bit(EA); }

    void clock() {
        phase_ = phase_ == 11 ? 0 : phase_ + 1;
        if (phase_ & 1)
            state();
        if (has(kPca) && phase_ % 4 == 1 && (sfr(CMOD) & 6) == 2 && !reset_)
            pca_count();
        switch (phase_) {
        case 0:
            if (reset_)
                break;
            if (cycle_ + 1 < cycles_) {
                cycle_++;
            } else {
                cycle_ = 0;
                cycles_ = 1;
                kind_of_bus_ = Code;
            }
            for (; dirty_; dirty_ &= dirty_ - 1)
                if (const int p = std::countr_zero(dirty_); p == 1 || p == 3 || !all_[p])
                    show(p);
            if (kind_of_bus_ == Read && cycle_ == 1)
                alternate(7, false);
            if (kind_of_bus_ == Write && cycle_ == 1)
                alternate(6, false);
            if ((shift_out_ || shift_in_))
                shift_clock(0);
            break;
        case 1:
            if (!reset_)
                first_byte();
            break;
        case 2:
            if (running() && !second_of_data())
                send(pc_);
            break;
        case 3:
        case 9:
            if (phase_ == 9) {
                look();
                if (phase_ != 9)
                    break; // the reset has just ended
            }
            if (running() && !(phase_ == 3 && second_of_data()))
                drive(ALE, false, control_);
            break;
        case 4:
            if (reset_)
                break;
            timers();
            if (shift_out_ || shift_in_)
                shift_clock(4);
            if (running() && !second_of_data())
                strobe();
            break;
        case 6:
            if (second_of_data()) {
                if (kind_of_bus_ == Read)
                    data_ = static_cast<std::uint8_t>(sample(P0, 8, setup_, "data-late", "data was not ready when it was read"));
                alternate(6, true);
                alternate(7, true);
            }
            break;
        case 7:
            if (!reset_)
                second_byte();
            break;
        case 8:
            if (!running())
                break;
            if (cycle_ == 0 && (kind_of_bus_ == Read || kind_of_bus_ == Write))
                address(target_ >> 8, target_ & 0xff);
            else
                send(cycle_ == 0 && kind_of_bus_ == Table ? target_ : pc_);
            break;
        case 10:
            if (reset_)
                break;
            if (shift_out_ || shift_in_)
                shift_clock(10);
            if (running() && !(cycle_ == 0 && (kind_of_bus_ == Read || kind_of_bus_ == Write)))
                strobe();
            break;
        case 11:
            if (running() && cycle_ == 0 && kind_of_bus_ == Read)
                float_bus();
            if (running() && cycle_ == 0 && kind_of_bus_ == Write)
                drive_bus(P0, 8, data_, address_);
            break;
        }
    }

    bool running() const { return !reset_ && !idle_; }
    // The cycle of a MOVX in which data moves: no code is read in its first half.
    bool second_of_data() const { return cycle_ == 1 && (kind_of_bus_ == Read || kind_of_bus_ == Write); }

    void send(std::uint16_t a) {
        fetching_ = a;
        outside_ = !inside(a);
        if (outside_)
            address(a >> 8, a & 0xff);
        else
            release_bus();
    }
    void strobe() {
        if (!outside_)
            return;
        float_bus();
        drive(PSEN, false, control_);
        strobed_ = true;
    }
    std::uint8_t take() {
        std::uint8_t v;
        if (strobed_) {
            v = static_cast<std::uint8_t>(sample(P0, 8, setup_, "code-late", "the program memory was too slow"));
            seen_[fetching_] = v;
            drive(PSEN, true, control_);
        } else {
            v = fetching_ < kind_.rom ? rom_[fetching_] : 0xff;
        }
        strobed_ = false;
        return v;
    }
    void raise_ale() {
        if (!(sfr(AUXR) & 1) || outside_ || kind_of_bus_ != Code)
            drive(ALE, true, control_);
    }

    void first_byte() {
        if (idle_) {
            if (strobed_)
                take();
            drive(ALE, true, control_);
            return;
        }
        if (second_of_data())
            return;
        const std::uint8_t v = take();
        if (cycle_ == 0) {
            count_++;
            at_ = pc_;
            used_ = 1;
            if (call_ >= 0) {
                cycles_ = 2;
                length_ = 0;
            } else {
                code_[0] = v;
                pc_++;
                length_ = length(v);
                cycles_ = cycles(v);
                starting(at_, count_); // before what MOVX does, so that a watchpoint stops after it
                prepare(v);
            }
        } else if (kind_of_bus_ == Table) {
            data_ = v;
        } else {
            more(v);
        }
        raise_ale();
    }
    void second_byte() {
        if (!idle_) {
            if (!second_of_data())
                more(take());
            raise_ale();
            if (cycle_ + 1 < cycles_)
                return;
            if (call_ >= 0) {
                push(pc_ & 0xff);
                push(pc_ >> 8);
                pc_ = static_cast<std::uint16_t>(call_);
                call_ = -1;
                blocked_ = true; // the first instruction of the routine always runs
            } else {
                execute(code_[0]);
            }
            if (reset_)
                return;
        } else {
            drive(ALE, true, control_);
        }
        if (!blocked_)
            poll();
        blocked_ = false;
        if (call_ >= 0) {
            idle_ = false;
            sfr(PCON) &= 0xfe;
            return;
        }
        if (sfr(PCON) & 2)
            sleep();
        else if (sfr(PCON) & 1 && !idle_) {
            idle_ = true;
            float_bus();
            if (!outside_)
                show_all();
        }
    }
    void more(std::uint8_t v) {
        if (used_ < length_) {
            code_[used_++] = v;
            pc_++;
        }
    }

    // Instructions that use the bus for something else than their own bytes.
    void prepare(std::uint8_t op) {
        const std::uint8_t a = sfr(ACC);
        kind_of_bus_ = Code;
        switch (op) {
        case 0x83: target_ = static_cast<std::uint16_t>(pc_ + a); kind_of_bus_ = Table; break;
        case 0x93: target_ = static_cast<std::uint16_t>(dptr() + a); kind_of_bus_ = Table; break;
        case 0xe0: target_ = dptr(); kind_of_bus_ = Read; break;
        case 0xf0: target_ = dptr(); kind_of_bus_ = Write; break;
        case 0xe2: case 0xe3: target_ = static_cast<std::uint16_t>(sfr(0xa0) << 8 | r(op & 1)); kind_of_bus_ = Read; break;
        case 0xf2: case 0xf3: target_ = static_cast<std::uint16_t>(sfr(0xa0) << 8 | r(op & 1)); kind_of_bus_ = Write; break;
        default: return;
        }
        if (kind_of_bus_ != Table)
            touching(2, target_, 1, kind_of_bus_ == Write,
                     kind_of_bus_ == Write ? a : inner(op) ? xram_[target_] : -1);
        if (inner(op)) { // no bus cycle: the byte moves at once
            if (kind_of_bus_ == Read)
                data_ = xram_[target_];
            else
                xram_[target_] = a;
            kind_of_bus_ = Code;
            return;
        }
        if (kind_of_bus_ == Write)
            data_ = a;
    }
    // Whether a MOVX reaches the RAM inside; then `target_` becomes its address there. AUXR chooses how much of it
    // is used, 256 bytes after a reset, and EXTRAM turns it off.
    bool inner(std::uint8_t op) {
        if (xram_.empty() || (sfr(AUXR) & 2))
            return false;
        const int size = 256 << (sfr(AUXR) >> 2 & 3);
        if (op & 2)
            target_ &= 0xff; // MOVX @Ri: P2 is not used
        return target_ < size;
    }

    static int length(std::uint8_t op) {
        static constexpr char kFirst[5][17] = {"1333222223222211", "2222222222222222", "3311222222222211",
                                               "1111333111111111", "1122222212131111"};
        const int lo = op & 15, hi = op >> 4;
        if (op == 0xd5)
            return 3;
        if (op == 0xa5)
            return 1;
        if (lo == 5)
            return hi == 7 || hi == 8 || hi == 0xb ? 3 : 2;
        if (lo < 5)
            return kFirst[lo][hi] - '0';
        return hi == 0xb ? 3 : hi == 7 || hi == 8 || hi == 0xa || (hi == 0xd && lo >= 8) ? 2 : 1;
    }
    static int cycles(std::uint8_t op) {
        static constexpr char kFirst[4][17] = {"1222222222222222", "2222222222222222", "2222111222111122",
                                               "1111222222211122"};
        const int lo = op & 15, hi = op >> 4;
        if (lo == 4)
            return op == 0x84 || op == 0xa4 ? 4 : op == 0xb4 ? 2 : 1;
        if (lo == 5)
            return hi == 7 || hi == 8 || hi == 0xb || hi == 0xd ? 2 : 1;
        if (lo < 4)
            return kFirst[lo][hi] - '0';
        return hi == 8 || hi == 0xa || hi == 0xb || (hi == 0xd && lo >= 8) ? 2 : 1;
    }

    // ------------------------------------------------------------ interrupts

    void look() { // S5P2: inputs and requests are sampled
        if (reset_ && bitten_)
            bitten_--;
        const bool high = bit(RST) || bitten_;
        if (reset_) {
            if (!high) {
                reset_ = held_ = strobed_ = false;
                was_reset_ = true;
                clear(); // goes on with the address 0
            }
            return;
        }
        if (!was_reset_) {
            was_reset_ = true;
            warn("no-reset", "runs without having been reset");
        }
        old_pins_ = pins_;
        old_p1_ = p1_;
        pins_ = static_cast<std::uint8_t>(bus(P3, 8));
        std::uint8_t &t = sfr(TCON);
        for (int i = 0; i < 2; i++) {
            const int it = 1 << (2 * i), ie = 2 << (2 * i), pin = 4 << i;
            if (!(t & it))
                t = static_cast<std::uint8_t>(pins_ & pin ? t & ~ie : t | ie);
            else if ((old_pins_ & pin) && !(pins_ & pin))
                t |= ie;
        }
        asked_ = (t >> 1 & 1) | (t >> 5 & 1) << 1 | (t >> 3 & 1) << 2 | (t >> 7 & 1) << 3 | ((sfr(SCON) & 3) != 0) << 4;
        if (kind_.timer2) {
            p1_ = static_cast<std::uint8_t>(bus(P1, 2));
            const int flags = sfr(T2CON) & ((sfr(T2MOD) & 1) ? 0x80 : 0xc0);
            asked_ |= (flags != 0) << 5;
        }
        if (has(kPca))
            pca_look();
        if (shift_in_)
            shift_clock(9);
    }

    void poll() {
        const int ie = sfr(IE);
        const int sources = has(kPca) ? 7 : 6;
        const int wanted = ie & 0x80 ? asked_ & ie & ((1 << sources) - 1) : 0;
        if (!wanted || call_ >= 0)
            return;
        for (int level = 3; level >= 0; level--) {
            if (serving_ >> level)
                return; // this one or a more important one is at work
            for (int i = 0; i < sources; i++) {
                if (!(wanted >> i & 1) || (sfr(IP) >> i & 1) + 2 * (sfr(IPH) >> i & 1) != level)
                    continue;
                serving_ |= 1 << level;
                call_ = 3 + 8 * i;
                std::uint8_t &t = sfr(TCON);
                if (i == 1 || i == 3)
                    t &= i == 1 ? 0xdf : 0x7f;
                if ((i == 0 || i == 2) && (t & (1 << i)))
                    t &= static_cast<std::uint8_t>(~(2 << i));
                return;
            }
        }
    }

    // ------------------------------------------------------------ timers

    void timers() { // S3P1
        const int mode = sfr(TMOD);
        const std::uint8_t t = sfr(TCON);
        auto counts = [&](int i) {
            const int m = mode >> (4 * i);
            if ((m & 8) && !(pins_ >> (2 + i) & 1))
                return false;
            return !(m & 4) || ((old_pins_ >> (4 + i) & 1) && !(pins_ >> (4 + i) & 1));
        };
        const bool split = (mode & 3) == 3;
        if ((t & 0x10) && counts(0)) {
            bool over;
            if (split)
                over = ++sfr(TL0) == 0;
            else
                over = advance(mode & 3, TL0, TH0);
            if (over) {
                sfr(TCON) |= 0x20;
                if (has(kPca) && (sfr(CMOD) & 6) == 4)
                    pca_count();
            }
        }
        if (split && (t & 0x40) && ++sfr(TH0) == 0)
            sfr(TCON) |= 0x80;
        if ((split || (t & 0x40)) && (mode >> 4 & 3) != 3 && counts(1) && advance(mode >> 4 & 3, TL1, TH1)) {
            if (!split)
                sfr(TCON) |= 0x80;
            half_ = !half_;
            if (half_ || (sfr(PCON) & 0x80)) {
                if (!(sfr(T2CON) & 0x10))
                    tx_tick();
                if (!(sfr(T2CON) & 0x20))
                    rx_tick();
            }
        }
        if (kind_.timer2)
            timer2();
        if (dog_on_ && !(idle_ && has(kDp1) && (sfr(AUXR) & 0x10)) && ++dog_ >> (14 + (sfr(WDTPRG) & 7))) {
            bite();
            return;
        }
        if (has(kPca) && (sfr(CMOD) & 6) == 0)
            pca_count();
    }

    // The watchdog resets the chip, and holds it for eight cycles.
    void bite() {
        hold();
        bitten_ = 8;
    }
    bool advance(int mode, int low, int high) {
        std::uint8_t &l = sfr(low), &h = sfr(high);
        if (mode == 2) {
            if (++l)
                return false;
            l = h;
            return true;
        }
        if (mode == 0) { // thirteen bits
            const int n = (l & 0x1f) + 1;
            l = static_cast<std::uint8_t>((l & 0xe0) | (n & 0x1f));
            return n == 32 && ++h == 0;
        }
        return ++l == 0 && ++h == 0;
    }

    void timer2() {
        const int c = sfr(T2CON);
        const bool baud = c & 0x30;
        if ((c & 8) && (old_p1_ & 2) && !(p1_ & 2)) {
            if (baud) {
                sfr(T2CON) |= 0x40;
            } else if (c & 1) {
                sfr(RCAP2L) = sfr(TL2);
                sfr(RCAP2H) = sfr(TH2);
                sfr(T2CON) |= 0x40;
            } else if (!(sfr(T2MOD) & 1)) {
                sfr(TL2) = sfr(RCAP2L);
                sfr(TH2) = sfr(RCAP2H);
                sfr(T2CON) |= 0x40;
            }
        }
        if (!(c & 4) || fast2())
            return;
        if ((c & 2) && !((old_p1_ & 1) && !(p1_ & 1)))
            return;
        step2();
    }
    // As a source of clocks it counts every state, not every cycle.
    bool fast2() {
        const int c = sfr(T2CON);
        return !(c & 2) && ((c & 0x30) || (sfr(T2MOD) & 2));
    }
    void step2() {
        const int c = sfr(T2CON);
        auto n = static_cast<std::uint16_t>(sfr(TH2) << 8 | sfr(TL2));
        const auto reload = static_cast<std::uint16_t>(sfr(RCAP2H) << 8 | sfr(RCAP2L));
        const bool baud = c & 0x30, plain = !baud && !(c & 1);
        bool over = false;
        if (plain && (sfr(T2MOD) & 1)) { // up or down
            if (p1_ & 2) {
                over = ++n == 0;
                n = over ? reload : n;
            } else {
                over = n == reload;
                n = over ? 0xffff : n - 1;
            }
            if (over)
                sfr(T2CON) ^= 0x40;
        } else {
            over = ++n == 0;
            if (over && (baud || plain))
                n = reload;
        }
        sfr(TL2) = n & 0xff;
        sfr(TH2) = n >> 8;
        if (!over)
            return;
        if (sfr(T2MOD) & 2 && !(c & 2)) {
            clock_out_ = !clock_out_;
            show(1);
        } else if (!baud) {
            sfr(T2CON) |= 0x80;
        }
        if (c & 0x10)
            tx_tick();
        if (c & 0x20)
            rx_tick();
    }

    void state() { // every second clock
        if (reset_)
            return;
        if (kind_.timer2 && (sfr(T2CON) & 4) && fast2())
            step2();
        if ((sfr(SCON) >> 6 | sm0_ << 1) == 2 || (sm0_ && !(sfr(SCON) & 0x40))) { // mode 2 has a fixed rate
            half_ = !half_;
            if (half_ || (sfr(PCON) & 0x80)) {
                tx_tick();
                rx_tick();
            }
        }
    }

    // ------------------------------------------------------------ serial port

    int mode() { return sm0_ << 1 | (sfr(SCON) >> 6 & 1); }

    void send_byte(std::uint8_t v) {
        if (mode() == 0) {
            shift_out_ = 9;
            tx_ = v;
            return;
        }
        if (tx_bits_)
            warn("overrun", "a byte was sent before the last one was finished");
        const bool nine = mode() != 1;
        // Start, eight or nine bits, stop.
        tx_ = static_cast<unsigned>(v) << 1 | (nine ? (sfr(SCON) >> 3 & 1) << 9 | 1 << 10 : 1 << 9);
        tx_bits_ = nine ? 11 : 10;
    }
    void tx_tick() { // sixteen of these make a bit
        tx_div_ = (tx_div_ + 1) & 15;
        if (tx_div_ || !tx_bits_)
            return;
        alternate(1, tx_ & 1);
        tx_ >>= 1;
        if (--tx_bits_ == 0)
            sfr(SCON) |= 2;
    }
    void rx_tick() {
        const int m = mode();
        if (!(sfr(SCON) & 0x10) || m == 0) {
            rx_bits_ = 0;
            rx_last_ = true;
            return;
        }
        const bool pin = bit(P3);
        if (!rx_bits_) {
            if (rx_last_ && !pin) {
                rx_bits_ = 1;
                rx_div_ = 0;
                rx_ = 0;
            }
            rx_last_ = pin;
            return;
        }
        rx_div_ = (rx_div_ + 1) & 15;
        rx_last_ = pin;
        if (rx_div_ == 7 || rx_div_ == 8)
            rx_votes_ = (rx_div_ == 7 ? 0 : rx_votes_) + pin;
        if (rx_div_ != 9)
            return;
        const bool v = rx_votes_ + pin >= 2;
        if (rx_bits_ == 1 && v) { // no start bit
            rx_bits_ = 0;
            return;
        }
        const int last = m == 1 ? 10 : 11;
        rx_ |= unsigned(v) << (rx_bits_ - 1);
        if (rx_bits_++ < last)
            return;
        rx_bits_ = 0;
        const auto byte = static_cast<std::uint8_t>(rx_ >> 1);
        const bool ninth = rx_ >> 9 & 1; // the stop bit in mode 1
        if (!v)
            error_ = true;
        if (sfr(SCON) & 1) {
            warn("receive-overrun", "a byte arrived before the last one was read");
            return;
        }
        const int mask = sfr(SADEN), given = (byte ^ sfr(SADDR)) & mask, all = sfr(SADDR) | mask;
        if ((sfr(SCON) & 0x20) && (!ninth || (given && (byte & all) != all)))
            return;
        received_ = byte;
        sfr(SCON) = static_cast<std::uint8_t>((sfr(SCON) & 0xfa) | 1 | ninth << 2);
    }

    // Mode 0: data at RXD, a clock at TXD, one bit in each machine cycle.
    void shift_clock(int at) {
        if (shift_out_) {
            if (at == 0) {
                if (--shift_out_ == 0) {
                    alternate(0, true);
                    sfr(SCON) |= 2;
                } else {
                    alternate(0, tx_ & 1);
                    tx_ >>= 1;
                }
            } else if (at == 4 || at == 10) {
                alternate(1, at == 10);
            }
            return;
        }
        if (at == 4 || at == 10)
            alternate(1, at == 10);
        else if (at == 9)
            rx_ = (rx_ >> 1 | unsigned(bit(P3)) << 7) & 0xff;
        else if (at == 0 && --shift_in_ == 0) {
            received_ = static_cast<std::uint8_t>(rx_);
            sfr(SCON) |= 1;
        }
    }

    // ------------------------------------------------------------ registers and memory

    int bank() { return sfr(PSW) & 0x18; }
    std::uint8_t &r(int i) { return ram_[bank() + i]; }

    std::uint8_t indirect(int a) {
        touching(0, std::uint64_t(a), 1, false, a < kind_.ram ? ram_[a] : 0xff);
        if (a < kind_.ram)
            return ram_[a];
        warn("no-ram", "reads RAM that this chip does not have");
        return 0xff;
    }
    void indirect(int a, std::uint8_t v) {
        touching(0, std::uint64_t(a), 1, true, v);
        if (a < kind_.ram)
            ram_[a] = v;
        else
            warn("no-ram", "writes to RAM that this chip does not have");
    }
    void push(int v) { indirect(++sfr(SP), static_cast<std::uint8_t>(v)); }
    std::uint8_t pop() { return indirect(sfr(SP)--); }

    bool exists(int a) const {
        switch (a) {
        case T2CON: case T2MOD: case RCAP2L: case RCAP2H: case TL2: case TH2:
            return kind_.timer2;
        case AUXR: case AUXR1: return has(kAuxr);
        case SADDR: case SADEN: return has(kAddressing);
        case IPH: return has(kIph);
        case DP1L: case DP1H: return has(kDp1);
        case WDTRST: return has(kWatchdog);
        case WDTPRG: return has(kWdtPrescaler);
        case CKCON: return has(kX2);
        case 0x80: case 0x90: case 0xa0: case 0xb0: case SP: case DPL: case DPH: case PCON: case TCON: case TMOD:
        case TL0: case TL1: case TH0: case TH1: case SCON: case SBUF: case IE: case IP: case PSW: case ACC: case B:
            return true;
        }
        if (has(kPca) && (a == CCON || a == CMOD || a == CL || a == CH || (a >= CCAPM0 && a < CCAPM0 + 5) ||
                          (a >= CCAP0L && a < CCAP0L + 5) || (a >= CCAP0H && a < CCAP0H + 5)))
            return true;
        return false;
    }
    // `latch`: instructions that read, change and write a port use what it holds, not its pins.
    // A direct address as the instructions read it, which the watchpoints see.
    std::uint8_t read(int a, bool latch = false) {
        const std::uint8_t v = read_unwatched(a, latch);
        touching(a < 0x80 ? 0 : 1, std::uint64_t(a), 1, false, v);
        return v;
    }
    std::uint8_t read_unwatched(int a, bool latch) {
        if (a < 0x80)
            return ram_[a];
        switch (a) {
        case 0x80: case 0x90: case 0xa0: case 0xb0:
            return latch ? sfr(a) : static_cast<std::uint8_t>(bus((a - 0x80) / 2, 8));
        case PSW: return psw();
        case SBUF: return received_;
        case SCON: return static_cast<std::uint8_t>((sfr(SCON) & 0x7f) | (smod0() ? error_ : sm0_) << 7);
        case DPL: case DPH: case DP1L: case DP1H:
            if (has(kDp1))
                return pointer(a);
            break;
        }
        if (!exists(a)) {
            warn("no-register", "reads a register that this chip does not have");
            return 0xff;
        }
        return sfr(a);
    }
    void write(int a, std::uint8_t v) {
        touching(a < 0x80 ? 0 : 1, std::uint64_t(a), 1, true, v);
        if (a < 0x80) {
            ram_[a] = v;
            return;
        }
        if (!exists(a)) {
            warn("no-register", "writes to a register that this chip does not have");
            return;
        }
        const std::uint8_t old = sfr(a);
        if (has(kDp1) && a >= DPL && a <= DP1H) {
            pointer(a) = v;
            return;
        }
        if (a != SBUF)
            sfr(a) = v;
        if (has(kPca) && a >= CCAP0L && a < CCAP0L + 5)
            sfr(CCAPM0 + a - CCAP0L) &= 0xbf; // writing the low byte stops the comparison, the high one starts it
        if (has(kPca) && a >= CCAP0H && a < CCAP0H + 5)
            sfr(CCAPM0 + a - CCAP0H) |= 0x40;
        if (has(kPca) && a >= CCAPM0 && a < CCAPM0 + 5) {
            sfr(a) = v & 0x7f;
            if (!(v & 6)) // neither PWM nor toggling: the pin is the port's again
                cex(a - CCAPM0, true);
        }
        switch (a) {
        case 0x80: case 0x90: case 0xa0: case 0xb0: dirty_ |= 1u << ((a - 0x80) / 16); break;
        case SBUF: send_byte(v); break;
        case IE: case IP: case IPH: blocked_ = true; break;
        case T2MOD:
            if (!(v & 2) && !clock_out_) {
                clock_out_ = true;
                dirty_ |= 2;
            }
            break;
        case CMOD: sfr(CMOD) = v & 0xc7; break;
        case WDTPRG: sfr(WDTPRG) = v & 7; break;
        case WDTRST:
            if (v == 0xe1 && dog_step_) {
                dog_on_ = true; // only a reset ends it
                dog_ = 0;
            }
            dog_step_ = v == 0x1e;
            break;
        case AUXR1:
            sfr(a) = has(kDp1) ? v & 1 : v & 9;
            if ((old ^ v) & 1) {
                const std::uint16_t d = dptr();
                sfr(DPL) = other_dptr_ & 0xff;
                sfr(DPH) = other_dptr_ >> 8;
                other_dptr_ = d;
            }
            break;
        case SCON:
            (smod0() ? error_ : sm0_) = v & 0x80;
            if (mode() == 0 && (v & 0x11) == 0x10 && !shift_in_ && !shift_out_) {
                shift_in_ = 9;
                rx_ = 0;
            }
            break;
        }
    }
    bool smod0() { return has(kAddressing) && (sfr(PCON) & 0x40); }
    // With two pointers at their own addresses the one in use is in DPL and DPH, the other in `other_dptr_`.
    std::uint8_t &pointer(int a) {
        const bool second = a >= DP1L, high = a & 1;
        if (second == bool(sfr(AUXR1) & 1))
            return sfr(high ? DPH : DPL);
        return reinterpret_cast<std::uint8_t *>(&other_dptr_)[std::endian::native == std::endian::little ? high : !high];
    }

    // ------------------------------------------------------------ programmable counter array

    void pca_count() {
        if (!(sfr(CCON) & 0x40) || (idle_ && (sfr(CMOD) & 0x80)))
            return;
        const auto n = static_cast<std::uint16_t>((sfr(CH) << 8 | sfr(CL)) + 1);
        sfr(CL) = n & 0xff;
        sfr(CH) = n >> 8;
        if (!n)
            sfr(CCON) |= 0x80;
        for (int m = 0; m < 5; m++) {
            const int mode = sfr(CCAPM0 + m);
            if (!(mode & 0x40))
                continue;
            if (mode & 2) { // 8-bit PWM: high from CCAPnL on; CCAPnH comes at the end of a period
                if (!(n & 0xff))
                    sfr(CCAP0L + m) = sfr(CCAP0H + m);
                cex(m, sfr(CL) >= sfr(CCAP0L + m));
                continue;
            }
            if (!(mode & 0x0c) || n != (sfr(CCAP0H + m) << 8 | sfr(CCAP0L + m)))
                continue;
            if (m == 4 && (sfr(CMOD) & 0x40) && (mode & 8)) {
                bite();
                return;
            }
            if (mode & 8)
                sfr(CCON) |= 1 << m;
            if (mode & 4)
                cex(m, !(pca_out_ >> (3 + m) & 1));
        }
    }
    void cex(int m, bool v) {
        const auto n = static_cast<std::uint8_t>(v ? pca_out_ | 8 << m : pca_out_ & ~(8 << m));
        if (n != pca_out_) {
            pca_out_ = n;
            show(1);
        }
    }
    // Once in each cycle: ECI counts falling edges, and edges at CEXn are captured.
    void pca_look() {
        const int pins = static_cast<int>(bus(P1, 8)), fell = pca_pins_ & ~pins, rose = pins & ~pca_pins_;
        pca_pins_ = static_cast<std::uint8_t>(pins);
        if ((sfr(CMOD) & 6) == 6 && (fell & 4))
            pca_count();
        for (int m = 0; m < 5; m++) {
            const int mode = sfr(CCAPM0 + m);
            if (!(((mode & 0x20) && (rose >> (3 + m) & 1)) || ((mode & 0x10) && (fell >> (3 + m) & 1))))
                continue;
            sfr(CCAP0L + m) = sfr(CL);
            sfr(CCAP0H + m) = sfr(CH);
            sfr(CCON) |= 1 << m;
        }
        bool want = (sfr(CCON) & 0x80) && (sfr(CMOD) & 1);
        for (int m = 0; m < 5; m++)
            want |= (sfr(CCON) >> m & 1) && (sfr(CCAPM0 + m) & 1);
        asked_ |= want << 6;
    }

    bool get_bit(int b, bool latch = false) {
        return read(b < 0x80 ? 0x20 + (b >> 3) : b & 0xf8, latch) >> (b & 7) & 1;
    }
    void set_bit(int b, bool v) {
        const int a = b < 0x80 ? 0x20 + (b >> 3) : b & 0xf8;
        const std::uint8_t old = read(a, true);
        write(a, static_cast<std::uint8_t>(v ? old | 1 << (b & 7) : old & ~(1 << (b & 7))));
    }

    // ------------------------------------------------------------ instructions

    bool carry() { return sfr(PSW) & C; }
    void carry(bool v) { sfr(PSW) = static_cast<std::uint8_t>(v ? sfr(PSW) | C : sfr(PSW) & ~C); }
    void flags(bool c, bool half, bool overflow) {
        sfr(PSW) = static_cast<std::uint8_t>((sfr(PSW) & ~(C | AC | OV)) | (c ? C : 0) | (half ? AC : 0) | (overflow ? OV : 0));
    }
    void add(int v, int c) {
        const int a = sfr(ACC), sum = a + v + c;
        flags(sum > 0xff, (a & 15) + (v & 15) + c > 15, ~(a ^ v) & (a ^ sum) & 0x80);
        sfr(ACC) = static_cast<std::uint8_t>(sum);
    }
    void subtract(int v) {
        const int a = sfr(ACC), c = carry(), d = a - v - c;
        flags(d < 0, (a & 15) - (v & 15) - c < 0, (a ^ v) & (a ^ d) & 0x80);
        sfr(ACC) = static_cast<std::uint8_t>(d);
    }
    void jump(int distance) { pc_ = static_cast<std::uint16_t>(pc_ + static_cast<std::int8_t>(distance)); }

    // The operand that the low half of an opcode names: @Ri, Rn or a direct address.
    std::uint8_t operand(int lo, bool latch = false) {
        return lo == 4 ? code_[1] : lo == 5 ? read(code_[1], latch) : lo < 8 ? indirect(r(lo & 1)) : r(lo & 7);
    }
    void operand(int lo, int v) {
        const auto b = static_cast<std::uint8_t>(v);
        if (lo == 5)
            write(code_[1], b);
        else if (lo < 8)
            indirect(r(lo & 1), b);
        else
            r(lo & 7) = b;
    }

    void execute(std::uint8_t op) {
        std::uint8_t &a = sfr(ACC);
        const int lo = op & 15, hi = op >> 4, b1 = code_[1], b2 = code_[2];
        if (lo == 1) { // AJMP and ACALL
            if (hi & 1) {
                push(pc_ & 0xff);
                push(pc_ >> 8);
            }
            pc_ = static_cast<std::uint16_t>((pc_ & 0xf800) | (op & 0xe0) << 3 | b1);
            return;
        }
        if (lo >= 6 || (lo >= 4 && hi != 0 && hi != 1 && hi < 7) || (lo == 5 && op != 0xa5) || op == 0x94 || op == 0xb4) {
            switch (hi) {
            case 0x0: operand(lo, operand(lo, true) + 1); return;
            case 0x1: operand(lo, operand(lo, true) - 1); return;
            case 0x2: add(operand(lo), 0); return;
            case 0x3: add(operand(lo), carry()); return;
            case 0x4: a |= operand(lo); return;
            case 0x5: a &= operand(lo); return;
            case 0x6: a ^= operand(lo); return;
            case 0x7: operand(lo, lo == 5 ? b2 : b1); return;
            case 0x8:
                if (lo == 5)
                    write(b2, read(b1));
                else
                    write(b1, operand(lo));
                return;
            case 0x9: subtract(operand(lo)); return;
            case 0xa: operand(lo, read(b1)); return;
            case 0xb: {
                const int left = lo < 6 ? a : operand(lo), right = lo == 5 ? read(b1) : b1;
                carry(left < right);
                if (left != right)
                    jump(b2);
                return;
            }
            case 0xc: { // XCH is not one of the read-modify-write instructions: it reads the pins of a port
                const std::uint8_t v = operand(lo);
                operand(lo, a);
                a = v;
                return;
            }
            case 0xd:
                if (lo == 6 || lo == 7) { // XCHD
                    const std::uint8_t v = operand(lo);
                    operand(lo, (v & 0xf0) | (a & 15));
                    a = static_cast<std::uint8_t>((a & 0xf0) | (v & 15));
                    return;
                }
                {
                    const auto v = static_cast<std::uint8_t>(operand(lo, true) - 1);
                    operand(lo, v);
                    if (v)
                        jump(lo == 5 ? b2 : b1);
                }
                return;
            case 0xe: a = operand(lo); return;
            case 0xf: operand(lo, a); return;
            }
        }
        switch (op) {
        case 0x00: return;
        case 0x10:
            if (get_bit(b1, true)) {
                set_bit(b1, false);
                jump(b2);
            }
            return;
        case 0x20: if (get_bit(b1)) jump(b2); return;
        case 0x30: if (!get_bit(b1)) jump(b2); return;
        case 0x40: if (carry()) jump(b1); return;
        case 0x50: if (!carry()) jump(b1); return;
        case 0x60: if (!a) jump(b1); return;
        case 0x70: if (a) jump(b1); return;
        case 0x80: jump(b1); return;
        case 0x90:
            sfr(DPH) = static_cast<std::uint8_t>(b1);
            sfr(DPL) = static_cast<std::uint8_t>(b2);
            return;
        case 0xa0: carry(carry() | !get_bit(b1)); return;
        case 0xb0: carry(carry() & !get_bit(b1)); return;
        case 0xc0: {
            const auto sp = ++sfr(SP);
            indirect(sp, read(b1));
            return;
        }
        case 0xd0: write(b1, pop()); return;
        case 0xe0: case 0xe2: case 0xe3: a = data_; return;
        case 0xf0: case 0xf2: case 0xf3: return;
        case 0x02: pc_ = static_cast<std::uint16_t>(b1 << 8 | b2); return;
        case 0x12:
            push(pc_ & 0xff);
            push(pc_ >> 8);
            pc_ = static_cast<std::uint16_t>(b1 << 8 | b2);
            return;
        case 0x22: case 0x32: {
            const int high = pop();
            pc_ = static_cast<std::uint16_t>(high << 8 | pop());
            if (op == 0x32) {
                serving_ &= static_cast<int>(~std::bit_floor(static_cast<unsigned>(serving_)));
                blocked_ = true;
            }
            return;
        }
        case 0x42: write(b1, read(b1, true) | a); return;
        case 0x52: write(b1, read(b1, true) & a); return;
        case 0x62: write(b1, read(b1, true) ^ a); return;
        case 0x72: carry(carry() | get_bit(b1)); return;
        case 0x82: carry(carry() & get_bit(b1)); return;
        case 0x92: set_bit(b1, carry()); return;
        case 0xa2: carry(get_bit(b1)); return;
        case 0xb2: set_bit(b1, !get_bit(b1, true)); return;
        case 0xc2: set_bit(b1, false); return;
        case 0xd2: set_bit(b1, true); return;
        case 0x03: a = std::rotr(a, 1); return;
        case 0x13: {
            const bool c = a & 1;
            a = static_cast<std::uint8_t>(a >> 1 | carry() << 7);
            carry(c);
            return;
        }
        case 0x23: a = std::rotl(a, 1); return;
        case 0x33: {
            const bool c = a & 0x80;
            a = static_cast<std::uint8_t>(a << 1 | carry());
            carry(c);
            return;
        }
        case 0x43: write(b1, read(b1, true) | code_[2]); return;
        case 0x53: write(b1, read(b1, true) & code_[2]); return;
        case 0x63: write(b1, read(b1, true) ^ code_[2]); return;
        case 0x73: pc_ = static_cast<std::uint16_t>(dptr() + a); return;
        case 0x83: case 0x93: a = data_; return;
        case 0xa3:
            if (++sfr(DPL) == 0)
                sfr(DPH)++;
            return;
        case 0xb3: carry(!carry()); return;
        case 0xc3: carry(false); return;
        case 0xd3: carry(true); return;
        case 0x04: a++; return;
        case 0x14: a--; return;
        case 0x74: a = static_cast<std::uint8_t>(b1); return;
        case 0x84: {
            std::uint8_t &b = sfr(B);
            sfr(PSW) &= static_cast<std::uint8_t>(~(C | OV));
            if (!b) { // what is in A and B afterwards is undefined
                sfr(PSW) |= OV;
                return;
            }
            const std::uint8_t rest = a % b;
            a /= b;
            b = rest;
            return;
        }
        case 0xa4: {
            const int product = a * sfr(B);
            a = product & 0xff;
            sfr(B) = static_cast<std::uint8_t>(product >> 8);
            sfr(PSW) = static_cast<std::uint8_t>((sfr(PSW) & ~(C | OV)) | (product > 0xff ? OV : 0));
            return;
        }
        case 0xc4: a = std::rotl(a, 4); return;
        case 0xd4: {
            int v = a;
            if ((v & 15) > 9 || (sfr(PSW) & AC))
                v += 6;
            if (v > 0x9f || carry())
                v += 0x60;
            if (v > 0xff)
                carry(true);
            a = static_cast<std::uint8_t>(v);
            return;
        }
        case 0xe4: a = 0; return;
        case 0xf4: a = ~a; return;
        default: warn("illegal", "instruction A5 does not exist"); return;
        }
    }

    // ------------------------------------------------------------ state

    enum Bus { Code, Table, Read, Write };

    Kind kind_;
    std::vector<std::uint8_t> rom_, ram_, xram_;
    std::vector<std::int16_t> seen_ = std::vector<std::int16_t>(0x10000, -1); // program outside, as read
    std::array<std::uint8_t, 128> sfr_{};
    std::uint8_t code_[3] = {};
    std::uint16_t pc_ = 0, at_ = 0, target_ = 0, fetching_ = 0, other_dptr_ = 0;
    std::uint64_t count_ = 0;
    int phase_ = 0, cycle_ = 0, cycles_ = 1, length_ = 1, used_ = 0;
    Bus kind_of_bus_ = Code;
    std::uint8_t data_ = 0;
    bool outside_ = true, strobed_ = false, echo_ = false;
    bool reset_ = false, held_ = false, was_reset_ = false, idle_ = false, asleep_ = false;

    std::uint8_t shown_[4] = {};
    bool all_[4] = {true, true, true, true}; // the bus has used these pins
    unsigned dirty_ = 0;
    int high_ = 0;
    std::uint8_t alternate_ = 0xff; // what the functions of port 3 put on its pins
    bool clock_out_ = true;

    std::uint8_t pins_ = 0xff, old_pins_ = 0xff, p1_ = 3, old_p1_ = 3;
    int asked_ = 0, serving_ = 0, call_ = -1;
    bool blocked_ = false;

    bool sm0_ = false, error_ = false, half_ = false, rx_last_ = true;
    unsigned tx_ = 0, rx_ = 0;
    int tx_bits_ = 0, tx_div_ = 0, rx_bits_ = 0, rx_div_ = 0, rx_votes_ = 0, shift_out_ = 0, shift_in_ = 0;
    std::uint8_t received_ = 0;

    bool x2_fuse_ = false, dog_on_ = false, dog_step_ = false;
    std::uint32_t dog_ = 0;
    int bitten_ = 0;
    std::uint8_t pca_out_ = 0xff, pca_pins_ = 0xff;

    Time period_ = 0, edge_ = -kSec, control_ = 0, address_ = 0, port_ = 0, setup_ = 0;
};

inline constexpr const char *kMcs51Pins[] = {
    "P0.0", "P0.1", "P0.2", "P0.3", "P0.4", "P0.5", "P0.6", "P0.7", "P1.0", "P1.1", "P1.2", "P1.3", "P1.4", "P1.5",
    "P1.6", "P1.7", "P2.0", "P2.1", "P2.2", "P2.3", "P2.4", "P2.5", "P2.6", "P2.7", "P3.0", "P3.1", "P3.2", "P3.3",
    "P3.4", "P3.5", "P3.6", "P3.7", "RST",  "ALE",  "PSEN", "EA",   "XTAL1", "XTAL2", "VCC", "VSS"};

} // namespace theseus
