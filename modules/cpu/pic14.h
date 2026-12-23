// PIC16F873, 16F873A and 16F84A microcontrollers, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Sources: Microchip PIC16F87XA datasheet, DS39582B, and PIC16F84A datasheet, DS35007C.
//
// An instruction cycle has four clocks, Q1 to Q4. Ports are read at Q2, results are written at Q4, and pins change
// after the Q1 that follows. Peripherals count instruction cycles; the PWM and the I2C clock also use its parts.
//
// Left out: the synchronous modes of the USART, I2C slaves with 10-bit addresses, the output of the voltage
// reference at RA2, code protection, the debugger and programming through the pins.
//
// The 16F84A is the same core with fewer parts: its registers are mapped onto those of the 16F873, and the pins it
// does not have are internal ones that nothing uses.
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus::pic14 {

// The pins of the 16F84A come first, so it has the same numbers for them.
enum { RA = 0, RB = 5, MCLR = 13, OSC1, OSC2, VDD, VSS1, RA5, RC, VSS2 = RC + 8, kPinCount };
inline constexpr const char *kPins873[] = {"RA0", "RA1", "RA2", "RA3", "RA4", "RB0", "RB1", "RB2", "RB3", "RB4",
                                           "RB5", "RB6", "RB7", "MCLR", "OSC1", "OSC2", "VDD", "VSS1", "RA5", "RC0",
                                           "RC1", "RC2", "RC3", "RC4", "RC5", "RC6", "RC7", "VSS2"};
inline constexpr const char *kPins84[] = {"RA0", "RA1", "RA2", "RA3", "RA4", "RB0", "RB1", "RB2", "RB3", "RB4",
                                          "RB5", "RB6", "RB7", "MCLR", "OSC1", "OSC2", "VDD", "VSS", "RA5", "RC0",
                                          "RC1", "RC2", "RC3", "RC4", "RC5", "RC6", "RC7", "VSS2"};
inline int ra(int i) { return i < 5 ? RA + i : RA5; }

enum Register {
    INDF, TMR0, PCL, STATUS, FSR, PORTA, PORTB, PORTC, PCLATH = 0x0a, INTCON, PIR1, PIR2, TMR1L, TMR1H, T1CON, TMR2, T2CON,
    SSPBUF, SSPCON, CCPR1L, CCPR1H, CCP1CON, RCSTA, TXREG, RCREG, CCPR2L, CCPR2H, CCP2CON, ADRESH, ADCON0,
    OPTION = 0x81, TRISA = 0x85, TRISB, TRISC, PIE1 = 0x8c, PIE2, PCON, SSPCON2 = 0x91, PR2, SSPADD, SSPSTAT,
    TXSTA = 0x98, SPBRG, CMCON = 0x9c, CVRCON, ADRESL, ADCON1,
    EEDATA = 0x10c, EEADR, EEDATH, EEADRH, EECON1 = 0x18c, EECON2
};
enum { C = 1, DC = 2, Z = 4, PD = 8, TO = 16 };                                 // STATUS
enum { TMR1IF = 1, TMR2IF = 2, CCP1IF = 4, SSPIF = 8, TXIF = 16, RCIF = 32, ADIF = 64 }; // PIR1
enum { CCP2IF = 1, BCLIF = 8, EEIF = 16, CMIF = 64 };                           // PIR2

// Which inputs ADCON1 makes analog: bit 0 is RA0, and bit 4 is AN4 at RA5.
constexpr std::uint8_t kAnalog[] = {31, 31, 31, 31, 11, 11, 0, 0, 31, 31, 31, 31, 31, 15, 1, 13};
constexpr std::uint16_t kPlus = 0xbd2a, kMinus = 0xb900; // the settings with a reference at RA3, and at RA2

// An instruction of the 14-bit PIC core, as gpasm takes it.
inline std::string pic14_text(unsigned w) {
    char s[40];
    const unsigned f = w & 0x7f, k = w & 0xff, b = w >> 7 & 7;
    const char *d = w & 0x80 ? "f" : "w";
    static const char *const files[16] = {nullptr, nullptr, "subwf", "decf", "iorwf", "andwf", "xorwf", "addwf",
                                          "movf", "comf", "incf", "decfsz", "rrf", "rlf", "swapf", "incfsz"};
    static const char *const bits[4] = {"bcf", "bsf", "btfsc", "btfss"};
    static const char *const literals[8] = {"movlw", "movlw", "movlw", "movlw", "retlw", "retlw", "retlw", "retlw"};
    switch (w >> 12) {
    case 0: {
        const unsigned op = w >> 8 & 15;
        if (op == 0) {
            if (w & 0x80)
                std::snprintf(s, sizeof s, "movwf 0x%02x", f);
            else
                switch (w) {
                case 0x0008: return "return";
                case 0x0009: return "retfie";
                case 0x0063: return "sleep";
                case 0x0064: return "clrwdt";
                case 0x0062: return "option";
                case 0x0065: case 0x0066: case 0x0067: std::snprintf(s, sizeof s, "tris 0x%x", w & 7); break;
                default:
                    if (!(w & 0x9f))
                        return "nop";
                    std::snprintf(s, sizeof s, "dw 0x%04x", w);
                }
        } else if (op == 1) {
            if (w & 0x80)
                std::snprintf(s, sizeof s, "clrf 0x%02x", f);
            else
                return "clrw";
        } else {
            std::snprintf(s, sizeof s, "%s 0x%02x, %s", files[op], f, d);
        }
        break;
    }
    case 1: std::snprintf(s, sizeof s, "%s 0x%02x, %u", bits[w >> 10 & 3], f, b); break;
    case 2: std::snprintf(s, sizeof s, "%s 0x%03x", w & 0x800 ? "goto" : "call", w & 0x7ff); break;
    default: {
        const unsigned op = w >> 8 & 15;
        const char *name = op < 8 ? literals[op] : op == 8 ? "iorlw" : op == 9 ? "andlw" : op == 10 ? "xorlw"
                         : op >= 14 ? "addlw" : "sublw";
        std::snprintf(s, sizeof s, "%s 0x%02x", name, k);
    }
    }
    return s;
}

class Pic : public Module, public CpuDebug {
  public:
    // `small`: a 16F84A, with 1K words of flash, 64 bytes of EEPROM and 68 of RAM.
    Pic(const Params &p, bool small)
        : small_(small), newer_(!small && p.str("type") != "16F873"), words_(small ? 1024 : 4096),
          period_(static_cast<Time>(1e6 / p.num("grade", 20) * 0.99) * (kNs / 1000)) {
        // HEX files for these chips have two bytes for a word, the configuration at 2007h and the EEPROM at 2100h.
        std::vector<std::uint8_t> bytes(0x4300, 0xff);
        if (const std::string f = p.str("image"); !f.empty())
            load_image(f, bytes);
        auto word = [&](int a) { return static_cast<std::uint16_t>((bytes[2 * a] | bytes[2 * a + 1] << 8) & 0x3fff); };
        for (int i = 0; i < 4096; i++)
            flash_[i] = word(i & (words_ - 1));
        config_ = word(0x2007);
        for (int i = 0; i < 128; i++)
            eeprom_[i] = bytes[0x4200 + 2 * i];
        if (const std::string f = p.str("eeprom"); !f.empty())
            load_image(f, eeprom_);
    }

    void start() override {
        port_ = Delay{40, 100, 255}.at(corner());
        dog_ = Delay{7e6, 18e6, 33e6}.at(corner());
        wait_ = Delay{28e6, 72e6, 132e6}.at(corner());
        for (std::uint8_t &b : ram_)
            b = static_cast<std::uint8_t>(random());
        for (const int a : {TMR0, FSR, PORTA, PORTB, PORTC, TMR1L, TMR1H, SSPBUF, CCPR1L, CCPR1H, CCPR2L, CCPR2H, ADRESH, ADRESL,
                            EEDATA, EEADR, EEDATH, EEADRH, EECON1})
            r_[a] = static_cast<std::uint8_t>(random()) & mask(a);
        r_[PORTA] &= 0x10;
        r_[STATUS] = (random() & 7) | TO | PD;
        r_[PCON] = random() & 1;
        w_ = static_cast<std::uint8_t>(random());
        shown_.fill(Unknown);
        rc_ = (config_ & 3) == 3;
        drains_ = rc_ && is_analog(OSC1);
        echo_ = !rc_ && (is_analog(OSC1) || is_analog(OSC2));
        drive(OSC1, Level::Z, 0);
        drive(OSC2, rc_ ? false : !bit(OSC1), 0);
        clear(false);
        // Both waits start with the supply. The clocks are counted after the fixed time.
        const bool brown_out = !small_ && config_ & 0x40;
        ready_ = config_ & 8 && !brown_out ? 0 : wait_; // a brown-out reset brings its power-up timer
        starting_ = rc_ ? 0 : 1024;
        osc_ = bit(OSC1) && (echo_ || drains_);
        held_ = !bit(MCLR);
        sensitive(OSC1, echo_ || drains_ ? Edge::Both : Edge::Rise);
        sensitive(MCLR, Edge::Both);
        for (const int pin : {RA + 4, RA5 + 0, RB + 0, RB + 4, RB + 5, RB + 6, RB + 7, RC + 0, RC + 1, RC + 2, RC + 3, RC + 4})
            sensitive(pin, Edge::Both);
        before_ = look();
        rb_ = static_cast<std::uint8_t>(bus(RB, 8));
    }

    void on_change() override {
        if (changed(MCLR)) {
            held_ = !bit(MCLR);
            if (held_) {
                const bool slept = asleep_;
                if (slept)
                    r_[STATUS] = (r_[STATUS] & 7) | TO;
                if (write_until_ > now())
                    r_[EECON1] |= 8, write_until_ = 0;
                clear(true);
                if (slept)
                    starting_ = 0, listen();
            }
        }
        if (const std::uint32_t pins = look(); pins != before_) {
            const std::uint32_t moved = pins ^ before_;
            before_ = pins;
            if (!held_)
                edges(pins, moved);
        }
        if (changed(OSC1)) {
            const bool v = bit(OSC1);
            if (echo_ && !asleep_)
                drive(OSC2, !v, ns(10));
            if (v && !osc_) {
                require(now() - edge_, period_, "clock-fast", "the clock is faster than this speed grade allows");
                length_ = now() - edge_;
                edge_ = now();
                if (!asleep_)
                    clock();
            }
            osc_ = v && (echo_ || drains_); // otherwise only rising edges are reported
            if (drains_) // the resistor charges the capacitor, the chip empties it
                drive(OSC1, v ? Level::Low : Level::Z, ns(50));
        }
    }

    void on_event(std::uint32_t tag) override {
        if (tag != naps_ || !asleep_)
            return;
        if (now() - dog_fed_ >= dog_time() && config_ & 4) { // the watchdog wakes it
            r_[STATUS] &= ~TO & ~PD;
            dog_fed_ = now();
            wake();
            return;
        }
        slow();
        nap();
    }

    std::vector<MemoryView> memories() override {
        if (small_)
            return {{"EEPROM", std::span(eeprom_).first(64)}, {"RAM", std::span(ram_).first(68)}};
        return {{"EEPROM", eeprom_}, {"RAM", ram_}};
    }
    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return at_; }
    std::uint64_t instructions() const override { return count_; }
    std::int64_t code(std::uint64_t a) const override { return a < 0x2000 ? flash_[a & (words_ - 1)] : -1; }
    std::uint64_t code_size() const override { return words_; }
    int code_digits() const override { return 4; }
    std::vector<std::string> spaces() const override { return {"file registers"}; } // with the bank: 0A0h is bank 1
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over({pic14_text(code(a) < 0 ? 0 : flash_[a]), 1}, {"call"});
    }
    std::vector<RegisterView> registers() const override {
        std::vector<RegisterView> out{{"PC", at_, 13}, {"W", w_, 8}};
        if (small_) {
            for (const auto &[name, a] : std::initializer_list<std::pair<const char *, int>>{
                     {"STATUS", STATUS}, {"FSR", FSR}, {"PCLATH", PCLATH}, {"INTCON", INTCON}, {"PORTA", PORTA},
                     {"PORTB", PORTB}, {"TRISA", TRISA}, {"TRISB", TRISB}, {"TMR0", TMR0}, {"OPTION", OPTION},
                     {"EECON1", EECON1}, {"EEDATA", EEDATA}, {"EEADR", EEADR}})
                out.push_back({name, static_cast<std::uint64_t>(r_[a] & mask(a)), 8});
            return out;
        }
        for (const auto &[name, a] : std::initializer_list<std::pair<const char *, int>>{
                 {"STATUS", STATUS}, {"FSR", FSR}, {"PCLATH", PCLATH}, {"INTCON", INTCON}, {"PIR1", PIR1}, {"PIE1", PIE1},
                 {"PORTA", PORTA}, {"PORTB", PORTB}, {"PORTC", PORTC}, {"TRISA", TRISA}, {"TRISB", TRISB}, {"TRISC", TRISC},
                 {"TMR0", TMR0}, {"TMR1L", TMR1L}, {"TMR1H", TMR1H}, {"TMR2", TMR2}, {"OPTION", OPTION}, {"ADCON0", ADCON0},
                 {"ADCON1", ADCON1}})
            out.push_back({name, r_[a], 8});
        return out;
    }

  private:
    // ------------------------------------------------------------ reset, sleep and time

    void clear(bool again) {
        const std::uint8_t status = r_[STATUS], pcon = r_[PCON], t1 = r_[T1CON], ee = r_[EECON1];
        for (const int a : {PCLATH, INTCON, PIR1, PIR2, T1CON, TMR2, T2CON, SSPCON, CCP1CON, RCSTA, TXREG, RCREG, CCP2CON, ADCON0,
                            PIE1, PIE2, SSPCON2, SSPADD, SSPSTAT, TXSTA, SPBRG, CMCON, CVRCON, ADCON1, EECON1})
            r_[a] = 0;
        r_[STATUS] = status & 0x1f;
        r_[PCON] = again ? pcon : pcon & 1;
        r_[T1CON] = again ? t1 : 0;
        r_[EECON1] = ee & 0x88;
        r_[OPTION] = r_[TRISB] = r_[TRISC] = r_[PR2] = 0xff;
        r_[TRISA] = 0x3f;
        r_[TXSTA] = 2;
        r_[CMCON] = newer_ ? 7 : 0;
        r_[PORTA] &= 0x10;
        pc_ = 0, q_ = 3, depth_ = 0;
        skip_ = 1; // nothing has been fetched yet
        asleep_ = pending_ = halted_ = false;
        pre0_ = pre1_ = pre2_ = post2_ = still0_ = 0;
        tx_bits_ = rx_left_ = 0, received_ = 0, tx_full_ = false;
        convert_ = 0, convert_until_ = 0;
        spi_left_ = 0, step_ = Idle, slave_ = Quiet, scl_ = sda_ = sdo_ = true, sck_ = false;
        high_[0] = high_[1] = false;
        unlock_ = 0;
        dog_fed_ = now();
        switched_ = now();
        dirty_ = true;
        show();
    }

    void listen() { sensitive(OSC1, asleep_ ? Edge::None : echo_ || drains_ ? Edge::Both : Edge::Rise); }

    void sleep() {
        if (requests())
            return; // works like a NOP
        dog_fed_ = now();
        pre_dog_clear();
        r_[STATUS] = (r_[STATUS] | TO) & ~PD;
        asleep_ = true;
        listen();
        if (convert_)
            convert_ = 0, r_[ADCON0] &= ~4; // needs its own clock here
        nap();
    }
    // While it sleeps only a few things go on, and each has its time.
    void nap() {
        Time next = config_ & 4 ? dog_fed_ + dog_time() : kSec * 3600;
        if (write_until_)
            next = std::min(next, write_until_);
        if (convert_until_)
            next = std::min(next, convert_until_);
        if (comparing())
            next = std::min(next, now() + 10 * kUs);
        schedule(std::max<Time>(next - now(), kNs), ++naps_);
        if (requests())
            wake();
    }
    void wake() {
        asleep_ = false;
        naps_++;
        starting_ = rc_ ? 0 : 1024; // the crystal has to start again
        pending_ = false;
        osc_ = bit(OSC1) && (echo_ || drains_);
        listen();
        if (drains_ && osc_)
            drive(OSC1, Level::Low, ns(40));
    }

    Time dog_time() const { return dog_ << (r_[OPTION] & 8 ? r_[OPTION] & 7 : 0); }
    void pre_dog_clear() {
        if (r_[OPTION] & 8)
            pre0_ = 0;
    }

    bool requests() const {
        const int i = r_[INTCON];
        if (small_) // INTCON has EEIE where the others have PEIE
            return (i >> 3 & i & 7) || (i & 0x40 && r_[EECON1] & 0x10);
        return (i >> 3 & i & 7) || (i & 0x40 && (r_[PIR1] & r_[PIE1] || r_[PIR2] & r_[PIE2]));
    }

    // ------------------------------------------------------------ clock

    void clock() {
        if (now() < ready_)
            return;
        if (starting_ > 0) {
            starting_--;
            return;
        }
        if (held_)
            return;
        q_ = (q_ + 1) & 3;
        switch (q_) {
        case 0:
            if (rc_)
                drive(OSC2, true, ns(50));
            if (dirty_)
                show();
            begin();
            pending_ = requests();
            break;
        case 1:
            if (!skip_ && !halted_)
                read_ports();
            peripherals();
            break;
        case 2:
            if (rc_)
                drive(OSC2, false, ns(50));
            break;
        case 3:
            if (halted_)
                break;
            if (skip_)
                skip_--;
            else
                execute();
            break;
        }
        if (pwm_[0] || pwm_[1])
            modulate();
        if (q_ & 1) {
            if (step_ != Idle)
                master();
            if (spi_left_ && r_[SSPCON] & 0x20 && (r_[SSPCON] & 15) < 3 && (spi_wait_ += 2) >= 2 << 2 * (r_[SSPCON] & 3)) {
                spi_wait_ = 0;
                spi_half();
            }
        }
    }

    void begin() {
        if (halted_) { // it writes into its own program
            if (now() < write_until_)
                return;
            halted_ = false;
        }
        if (skip_)
            return;
        if (pending_ && r_[INTCON] & 0x80 && requests()) {
            r_[INTCON] &= 0x7f;
            push(pc_);
            pc_ = 4;
            skip_ = 2;
            return;
        }
        at_ = pc_;
        op_ = flash_[pc_ & (words_ - 1)];
        pc_ = (pc_ + 1) & 0x1fff;
        count_++;
        starting(at_, count_);
    }

    void read_ports() {
        const bool file = op_ < 0x2000 && (op_ >> 7) != 1; // a byte or bit instruction that reads
        if (!file)
            return;
        const int a = canonical(address(op_ & 0x7f));
        if (a >= PORTA && a <= PORTC)
            pins_ = port_pins(a);
    }
    std::uint8_t port_pins(int a) {
        if (a == PORTA)
            return static_cast<std::uint8_t>((levels(RA, 5) | unsigned(bit(RA5)) << 5) & ~analog() & mask(TRISA));
        if (a == PORTB) {
            const auto v = static_cast<std::uint8_t>(levels(RB, 8));
            rb_ = v;
            return v;
        }
        return static_cast<std::uint8_t>(levels(RC, 8) & ~(r_[T1CON] & 8 ? 3 : 0));
    }
    unsigned levels(int first, int n) {
        unsigned v = 0;
        for (int i = 0; i < n; i++)
            v |= unsigned(bit(first + i)) << i;
        return v;
    }
    unsigned analog() const { // pins of port A that are analog inputs
        if (small_)
            return 0;
        const unsigned an = kAnalog[r_[ADCON1] & 15];
        unsigned out = (an & 15) | (an & 16) << 1;
        static constexpr std::uint8_t by_comparator[] = {15, 9, 15, 15, 11, 11, 15, 0};
        if (newer_)
            out |= by_comparator[r_[CMCON] & 7];
        return out;
    }

    // ------------------------------------------------------------ registers

    static int canonical(int a) {
        const int low = a & 0x7f;
        switch (low) {
        case INDF: case PCL: case STATUS: case FSR: case PCLATH: case INTCON:
            return low;
        case TMR0: case PORTB:
            return a & 0xff;
        default:
            return a;
        }
    }
    int address(int f) const {
        const int a = f == STATUS ? f : f == INDF ? (r_[STATUS] & 0x80) << 1 | r_[FSR] : (r_[STATUS] & 0x60) << 2 | f;
        return small_ ? fold(a) : a;
    }
    // Where a register of the 16F84A is among those of the 16F873. It has two banks, and 08h, which is not used,
    // stands for the addresses that are not there.
    static int fold(int a) {
        const int low = a & 0x7f, bank = a & 0x80;
        if (low >= 0x50)
            return 0x08;
        if (low >= 0x0c)
            return 0x20 + low - 0x0c; // the RAM, the same in both banks
        if (low == 0x08)
            return bank ? EECON1 : EEDATA;
        if (low == 0x09)
            return bank ? EECON2 : EEADR;
        if (low == PORTC || (bank && low == 0x07))
            return 0x08;
        return bank | low;
    }

    std::uint8_t mask(int a) const { // bits that exist
        if (small_)
            switch (a) {
            case PORTA: case TRISA: return 0x1f;
            case EECON1: return 0x1f;
            case EEADR: return 0xff;
            }
        switch (a) {
        case PORTA: case TRISA: case T1CON: case CCP1CON: case CCP2CON: case EEDATH: return 0x3f;
        case PCLATH: return 0x1f;
        case PIR1: case PIE1: case T2CON: case EEADR: return 0x7f;
        case PIR2: case PIE2: return 0x59;
        case ADCON0: return 0xfd;
        case PCON: return 3;
        case TXSTA: return 0xf7;
        case CVRCON: return 0xef;
        case ADCON1: return 0xcf;
        case EEADRH: return 0x0f;
        case EECON1: return 0x8f;
        case 0x08: case 0x09: case 0x88: case 0x89: case 0x8f: case 0x90: case 0x95: case 0x96: case 0x97: case 0x9a: case 0x9b:
            return 0;
        default:
            return a < 0x100 || (a >= EEDATA && a <= EEADRH) || a == EECON2 ? 0xff : 0;
        }
    }

    // A file register as the instructions read it, with its bank, which the watchpoints see.
    std::uint8_t read(int a) {
        const std::uint8_t v = read_unwatched(a);
        touching(0, std::uint64_t(a), 1, false, v);
        return v;
    }
    std::uint8_t read_unwatched(int a) {
        if ((a & 0x7f) >= 0x20)
            return ram_[(a & 0x80 ? 96 : 0) + (a & 0x7f) - 0x20];
        a = canonical(a);
        switch (a) {
        case INDF: // of itself
            return 0;
        case PCL:
            return static_cast<std::uint8_t>(at_ + 1);
        case PORTA: case PORTB: case PORTC:
            return pins_;
        case RCREG: {
            const std::uint8_t v = fifo_[0];
            if (received_ && --received_) {
                fifo_[0] = fifo_[1];
                r_[RCSTA] = (r_[RCSTA] & ~5) | flags_[1];
                flags_[0] = flags_[1];
            }
            if (!received_)
                r_[PIR1] &= ~RCIF;
            return v;
        }
        case SSPBUF:
            r_[SSPSTAT] &= ~1;
            return r_[SSPBUF];
        case TXREG:
            return r_[TXREG];
        case EECON2:
            return 0;
        case CMCON:
            compared_ = r_[CMCON] & 0xc0;
            return r_[CMCON];
        default:
            return r_[a] & mask(a);
        }
    }

    void write(int a, std::uint8_t v) {
        touching(0, std::uint64_t(a), 1, true, v);
        if ((a & 0x7f) >= 0x20) {
            ram_[(a & 0x80 ? 96 : 0) + (a & 0x7f) - 0x20] = v;
            return;
        }
        a = canonical(a);
        const std::uint8_t was = r_[a & 0x1ff];
        v &= mask(a);
        switch (a) {
        case INDF: case RCREG:
            return;
        case PCL:
            pc_ = static_cast<std::uint16_t>((r_[PCLATH] << 8 | v) & 0x1fff);
            skip_ = 1;
            return;
        case STATUS:
            r_[STATUS] = (v & ~(TO | PD)) | (was & (TO | PD));
            return;
        case TMR0:
            r_[TMR0] = v;
            still0_ = 3;
            if (!(r_[OPTION] & 8))
                pre0_ = 0;
            return;
        case PIR1:
            r_[PIR1] = (v & ~(TXIF | RCIF)) | (was & (TXIF | RCIF));
            return;
        case TMR1L: case TMR1H:
            r_[a] = v;
            pre1_ = 0;
            return;
        case TMR2:
            r_[TMR2] = v;
            pre2_ = post2_ = 0;
            return;
        case T2CON:
            r_[T2CON] = v;
            pre2_ = post2_ = 0;
            return;
        case SSPBUF:
            transmit(v);
            return;
        case SSPCON:
            r_[SSPCON] = v;
            if ((was ^ v) & 0x3f)
                serial_mode(was);
            if (v & 0x10 && !(was & 0x10) && i2c_slave()) // the clock of the bus may go on
                give();
            dirty_ = true;
            return;
        case SSPCON2:
            r_[SSPCON2] = (v & 0xbf) | (was & 0x40);
            if ((r_[SSPCON] & 0x2f) == 0x28 && v & 0x1f)
                command(v & 0x1f);
            return;
        case SSPSTAT:
            r_[SSPSTAT] = (v & 0xc0) | (was & 0x3f);
            return;
        case CCP1CON: case CCP2CON: {
            const int i = a == CCP2CON;
            r_[a] = v;
            if ((v ^ was) & 15) {
                edges_[i] = 0;
                high_[i] = (v & 15) == 9;
                pwm_[i] = (v & 12) == 12;
            }
            dirty_ = true;
            return;
        }
        case RCSTA: {
            r_[RCSTA] = (v & 0xf8) | (was & 7);
            if (!(v & 0x10)) {
                r_[RCSTA] &= ~2;
                rx_left_ = 0;
            }
            if (!(v & 0x80))
                received_ = 0, r_[PIR1] &= ~RCIF;
            if (v & 0x80 && r_[TXSTA] & 0x10)
                warn("not-simulated", "the synchronous modes of the USART are not simulated");
            dirty_ = true;
            return;
        }
        case TXREG:
            r_[TXREG] = v;
            tx_full_ = true;
            r_[PIR1] &= ~TXIF;
            return;
        case TXSTA:
            r_[TXSTA] = (v & ~2) | (was & 2);
            if (v & 0x20 && !(was & 0x20) && !tx_full_)
                r_[PIR1] |= TXIF;
            if (!(v & 0x20)) {
                tx_bits_ = 0, tx_full_ = false;
                r_[PIR1] &= ~TXIF;
                r_[TXSTA] |= 2;
            }
            dirty_ = true;
            return;
        case ADCON0:
            r_[ADCON0] = v;
            if ((v ^ was) & 0x39)
                settle();
            if (v & 1 && v & 4 && !(was & 4))
                convert();
            if (!(v & 4) || !(v & 1))
                convert_ = 0, convert_until_ = 0;
            if (!(v & 1))
                r_[ADCON0] &= ~4;
            return;
        case CMCON:
            if (!newer_)
                return;
            r_[CMCON] = (v & 0x3f) | (was & 0xc0);
            compared_ = r_[CMCON] & 0xc0;
            dirty_ = true;
            return;
        case CVRCON:
            if (!newer_)
                return;
            if (v & 0x40 && v & 0x80)
                warn("not-simulated", "the reference voltage does not come out at RA2");
            break;
        case ADCON1:
            if (!newer_)
                v &= 0x8f;
            break;
        case PORTB:
            rb_ = static_cast<std::uint8_t>(levels(RB, 8));
            break;
        case PCON: case PORTC: case TRISA: case TRISB: case TRISC: case PORTA: case OPTION:
            break;
        case T1CON:
            pre1_ = 0;
            break;
        case EECON1:
            r_[EECON1] = (v & (small_ ? 0x1c : 0x8c)) | (was & 3);
            if (write_until_)
                r_[EECON1] = (r_[EECON1] & 0x7f) | (was & 0x80);
            if (v & 1)
                memory_read();
            if (v & 2 && !(was & 2))
                memory_write();
            unlock_ = 0;
            return;
        case EECON2:
            unlock_ = v == 0x55 ? 1 : v == 0xaa && unlock_ == 1 ? 2 : 0;
            return;
        }
        r_[a] = v;
        dirty_ = true;
    }

    // ------------------------------------------------------------ EEPROM and flash

    void memory_read() {
        if (r_[EECON1] & 0x80) {
            const std::uint16_t v = flash_[(r_[EEADRH] & 15) << 8 | r_[EEADR]];
            r_[EEDATA] = static_cast<std::uint8_t>(v);
            r_[EEDATH] = static_cast<std::uint8_t>(v >> 8);
            pass_by();
        } else {
            r_[EEDATA] = eeprom_[r_[EEADR] & (small_ ? 63 : 127)];
        }
    }
    void memory_write() {
        if (unlock_ != 2 || !(r_[EECON1] & 4)) {
            warn("eeprom-sequence", "a write to the EEPROM without WREN, or without 55h and AAh right before it");
            return;
        }
        const Time long_ = Delay{4e6, 4e6, 8e6}.at(corner());
        if (!(r_[EECON1] & 0x80)) {
            eeprom_[r_[EEADR] & (small_ ? 63 : 127)] = r_[EEDATA];
            r_[EECON1] |= 2;
            write_until_ = now() + long_;
            return;
        }
        const int a = (r_[EEADRH] & 15) << 8 | r_[EEADR];
        const auto v = static_cast<std::uint16_t>((r_[EEDATH] & 0x3f) << 8 | r_[EEDATA]);
        const int allowed[] = {0x800, 0x400, 0x100, 0};
        const bool open = a >= allowed[config_ >> 9 & 3];
        if (newer_) { // blocks of four words, written with the last one
            block_[a & 3] = v;
            if ((a & 3) != 3) {
                pass_by();
                return;
            }
            if (open)
                std::copy(block_.begin(), block_.end(), flash_.begin() + (a & ~3));
        } else if (open) {
            flash_[a] = v;
        }
        r_[EECON1] |= 2;
        write_until_ = now() + long_;
        pass_by();
        halted_ = true;
    }
    void pass_by() { // the two instructions after it are ignored
        pc_ = (pc_ + 2) & 0x1fff;
        skip_ = 2;
    }

    // ------------------------------------------------------------ analog inputs

    double hold_voltage() {
        const int channel = r_[ADCON0] >> 3 & 7;
        if (channel > 4)
            return 0;
        return voltage(ra(channel == 4 ? 5 : channel));
    }
    void settle() { // the capacitor starts to take the voltage of another pin
        switched_ = now();
        from_ = held_volts_;
    }
    void convert() {
        const int which = r_[ADCON0] >> 6 | (r_[ADCON1] >> 4 & 4);
        static constexpr int clocks[] = {2, 8, 32, 0, 4, 16, 64, 0};
        const int tad = clocks[which];
        if (tad) {
            require(tad * length_, ns(1600), "adc-clock", "the clock of the A/D converter is faster than it allows");
            convert_ = std::max(3 * tad, 4);
        } else {
            convert_until_ = now() + 12 * Delay{2000, 4000, 6000}.at(corner());
        }
        const double pin = hold_voltage();
        if (std::isnan(pin)) {
            result_ = static_cast<int>(random() & 1023);
            return;
        }
        const double waited = static_cast<double>(now() - switched_) * 1e-12;
        if (waited < 12e-6 && std::abs(pin - from_) > 0.01)
            warn("acquisition", "the A/D converter was started before its capacitor had the voltage of the pin",
                 now() - switched_, 12 * kUs);
        held_volts_ = pin + (from_ - pin) * std::exp(-std::max(waited - 2e-6, 0.0) / 1.0e-6); // 120 pF through 8k
        const int set = r_[ADCON1] & 15;
        const double low = kMinus >> set & 1 ? voltage(RA + 2) : voltage(VSS1);
        const double high = kPlus >> set & 1 ? voltage(RA + 3) : voltage(VDD);
        const double part = (held_volts_ - low) / std::max(high - low, 1e-3);
        result_ = static_cast<int>(std::clamp(std::floor(part * 1024), 0.0, 1023.0));
    }
    void converted() {
        convert_ = 0, convert_until_ = 0;
        const int v = r_[ADCON1] & 0x80 ? result_ : result_ << 6;
        r_[ADRESH] = static_cast<std::uint8_t>(v >> 8);
        r_[ADRESL] = static_cast<std::uint8_t>(v);
        r_[ADCON0] &= ~4;
        r_[PIR1] |= ADIF;
        settle();
    }
    bool comparing() const { return newer_ && (r_[CMCON] & 7) % 7 != 0; }
    void compare() {
        const int mode = r_[CMCON] & 7, set = r_[CVRCON];
        const double top = voltage(VDD) - voltage(VSS1);
        const double inner = voltage(VSS1) + (set & 0x80 ? top * (set & 0x20 ? (set & 15) / 24.0 : 0.25 + (set & 15) / 32.0) : 0);
        auto pin = [&](int i) { return voltage(RA + i); };
        double plus1 = pin(3), plus2 = pin(2), minus1 = pin(0), minus2 = pin(1);
        if (mode == 4 || mode == 5) {
            plus2 = plus1;
        } else if (mode == 6) {
            plus1 = plus2 = inner;
            if (r_[CMCON] & 8)
                minus1 = pin(3), minus2 = pin(2);
        }
        const bool one = (plus1 > minus1) != bool(r_[CMCON] & 0x10);
        const bool two = mode != 1 && (plus2 > minus2) != bool(r_[CMCON] & 0x20);
        const auto out = static_cast<std::uint8_t>(one << 6 | two << 7);
        if (out == (r_[CMCON] & 0xc0))
            return;
        r_[CMCON] = (r_[CMCON] & 0x3f) | out;
        dirty_ = true;
        if (out != compared_)
            r_[PIR2] |= CMIF;
    }

    // ------------------------------------------------------------ once in each instruction cycle

    void slow() { // what also works while the chip sleeps
        if (write_until_ && now() >= write_until_) {
            write_until_ = 0;
            r_[EECON1] &= ~2;
            if (small_)
                r_[EECON1] |= 0x10;
            else
                r_[PIR2] |= EEIF;
        }
        if (convert_until_ && now() >= convert_until_)
            converted();
        if (comparing())
            compare();
    }

    void peripherals() {
        slow();
        if (config_ & 4 && now() - dog_fed_ >= dog_time()) {
            r_[STATUS] = (r_[STATUS] & 7) | PD;
            clear(true);
            q_ = 1;
            return;
        }
        if (convert_ && --convert_ == 0)
            converted();
        if (still0_)
            still0_--;
        else if (!(r_[OPTION] & 0x20))
            count0();
        if ((r_[T1CON] & 3) == 1)
            count1();
        if (r_[T2CON] & 4)
            count2();
        if (r_[RCSTA] & 0x80)
            usart();
        if ((before_ >> RB ^ rb_) & r_[TRISB] & 0xf0) // goes on until somebody reads the port
            r_[INTCON] |= 1;
    }

    void count0() {
        if (!(r_[OPTION] & 8)) {
            pre0_ = (pre0_ + 1) & ((2 << (r_[OPTION] & 7)) - 1);
            if (pre0_)
                return;
        }
        if (++r_[TMR0] == 0)
            r_[INTCON] |= 4;
    }

    void count1() {
        pre1_ = (pre1_ + 1) & ((1 << (r_[T1CON] >> 4 & 3)) - 1);
        if (pre1_)
            return;
        // After a match with a special event it starts from zero at the next count.
        unsigned v = std::exchange(reset1_, false) ? 0 : (r_[TMR1H] << 8 | r_[TMR1L]) + 1;
        if (v >> 16)
            r_[PIR1] |= TMR1IF;
        v &= 0xffff;
        for (int i = 0; i < 2; i++) {
            const int mode = r_[i ? CCP2CON : CCP1CON] & 15, low = i ? CCPR2L : CCPR1L;
            if (mode < 8 || mode > 11 || v != unsigned(r_[low + 1] << 8 | r_[low]))
                continue;
            i ? r_[PIR2] |= CCP2IF : r_[PIR1] |= CCP1IF;
            if (mode < 10) {
                high_[i] = mode == 8;
                dirty_ = true;
            } else if (mode == 11) {
                reset1_ = true;
                if (i && r_[ADCON0] & 1 && !(r_[ADCON0] & 4)) {
                    r_[ADCON0] |= 4;
                    convert();
                }
            }
        }
        r_[TMR1L] = static_cast<std::uint8_t>(v);
        r_[TMR1H] = static_cast<std::uint8_t>(v >> 8);
    }

    int divide2() const { return r_[T2CON] & 2 ? 16 : r_[T2CON] & 1 ? 4 : 1; }
    void count2() {
        if (++pre2_ < divide2())
            return;
        pre2_ = 0;
        if (r_[TMR2] != r_[PR2]) {
            r_[TMR2]++;
            return;
        }
        r_[TMR2] = 0;
        for (int i = 0; i < 2; i++) // a new period begins
            if (pwm_[i]) {
                duty_[i] = r_[i ? CCPR2L : CCPR1L] << 2 | (r_[i ? CCP2CON : CCP1CON] >> 4 & 3);
                r_[i ? CCPR2H : CCPR1H] = static_cast<std::uint8_t>(duty_[i] >> 2);
                if (duty_[i] && !high_[i])
                    high_[i] = true, show_ccp(i);
            }
        if (post2_++ >= (r_[T2CON] >> 3 & 15)) {
            post2_ = 0;
            r_[PIR1] |= TMR2IF;
        }
        if ((r_[SSPCON] & 0x2f) == 0x23 && spi_left_)
            spi_half();
    }
    // The two lowest bits of the pulse come from the clock itself, or from the prescaler.
    void modulate() {
        if (!(r_[T2CON] & 4))
            return;
        const int fine = divide2() == 1 ? (q_ + 3) & 3 : divide2() == 4 ? pre2_ : pre2_ >> 2;
        if (divide2() != 1 && q_ != 1)
            return;
        for (int i = 0; i < 2; i++)
            if (pwm_[i] && high_[i] && (r_[TMR2] << 2 | fine) >= duty_[i])
                high_[i] = false, show_ccp(i);
    }
    void show_ccp(int i) {
        if (!(r_[TRISC] >> (2 - i) & 1))
            set(RC + 2 - i, high_[i] ? High : Low);
    }

    // ------------------------------------------------------------ USART

    int bit_cycles() const { return (r_[TXSTA] & 4 ? 4 : 16) * (r_[SPBRG] + 1); }

    void usart() {
        if (r_[TXSTA] & 0x10)
            return;
        if (r_[TXSTA] & 0x20) {
            if (tx_bits_ && --tx_wait_ <= 0) {
                tx_shift_ >>= 1;
                tx_wait_ = bit_cycles();
                if (--tx_bits_)
                    set(RC + 6, tx_shift_ & 1 ? High : Low);
            }
            if (!tx_bits_) {
                if (tx_full_) {
                    const bool nine = r_[TXSTA] & 0x40;
                    tx_shift_ = (nine ? 0x400 | (r_[TXSTA] & 1) << 9 : 0x200) | r_[TXREG] << 1;
                    tx_bits_ = nine ? 11 : 10;
                    tx_wait_ = bit_cycles();
                    tx_full_ = false;
                    r_[PIR1] |= TXIF;
                    r_[TXSTA] &= ~2;
                    set(RC + 6, Low);
                } else {
                    r_[TXSTA] |= 2;
                }
            }
        }
        if (!(r_[RCSTA] & 0x10))
            return;
        const bool line = bit(RC + 7), nine = r_[RCSTA] & 0x40;
        if (!rx_left_) {
            if (!line && rx_high_) {
                rx_left_ = nine ? 11 : 10;
                rx_wait_ = bit_cycles() / 2;
                rx_shift_ = 0;
            }
            rx_high_ = line;
            return;
        }
        if (--rx_wait_ > 0)
            return;
        rx_wait_ = bit_cycles();
        const int total = nine ? 11 : 10, at = total - rx_left_;
        if (at == 0 && line) { // only a disturbance
            rx_left_ = 0;
            rx_high_ = true;
            return;
        }
        if (at > 0)
            rx_shift_ |= unsigned(line) << (at - 1);
        if (--rx_left_)
            return;
        rx_high_ = line;
        const bool ninth = nine && rx_shift_ >> 8 & 1;
        if (r_[RCSTA] & 8 && nine && !ninth)
            return; // waits for an address
        if (r_[RCSTA] & 2)
            return;
        if (received_ == 2) {
            r_[RCSTA] |= 2;
            return;
        }
        fifo_[received_] = static_cast<std::uint8_t>(rx_shift_);
        flags_[received_] = static_cast<std::uint8_t>((line ? 0 : 4) | ninth);
        if (!received_)
            r_[RCSTA] = (r_[RCSTA] & ~5) | flags_[0];
        received_++;
        r_[PIR1] |= RCIF;
    }

    // ------------------------------------------------------------ synchronous serial port

    bool spi_slave() const { return (r_[SSPCON] & 0x2e) == 0x24; }
    bool i2c() const { return r_[SSPCON] & 0x20 && (r_[SSPCON] & 15) >= 6; }
    bool i2c_slave() const { return i2c() && !(r_[SSPCON] & 1) && (r_[SSPCON] & 15) != 8; }

    void serial_mode(int was) {
        if (!(r_[SSPCON] & 0x20) || (was ^ r_[SSPCON]) & 15) {
            r_[SSPSTAT] &= 0xc0;
            spi_left_ = 0, step_ = Idle, slave_ = Quiet;
            scl_ = sda_ = true;
        }
        sck_ = r_[SSPCON] & 0x10;
        const int mode = r_[SSPCON] & 15;
        if (r_[SSPCON] & 0x20 && (mode == 7 || mode > 8))
            warn("not-simulated", "this mode of the synchronous serial port is not simulated");
    }

    void transmit(std::uint8_t v) {
        if (!(r_[SSPCON] & 0x20)) {
            r_[SSPBUF] = v;
            return;
        }
        if (i2c()) {
            if ((r_[SSPCON] & 15) == 8) {
                if (step_ != Idle) {
                    r_[SSPCON] |= 0x80;
                    return;
                }
                r_[SSPSTAT] |= 5;
                shift_ = v;
                start_step(Send, 9);
            } else if (slave_ == Giving) {
                r_[SSPSTAT] |= 1;
                shift_ = v;
            }
            return;
        }
        if (spi_left_ && (!spi_slave() || spi_left_ != 16)) {
            r_[SSPCON] |= 0x80; // collision
            return;
        }
        shift_ = v;
        r_[SSPSTAT] &= ~1;
        spi_left_ = 16;
        spi_wait_ = 0;
        if (spi_slave() && !(r_[SSPSTAT] & 0x40))
            return;
        if (r_[SSPSTAT] & 0x40) // the first bit is there before the first edge
            out_bit();
    }
    void out_bit() {
        sdo_ = shift_ & 0x80;
        if (!(r_[TRISC] & 0x20))
            set(RC + 5, sdo_ ? High : Low);
    }
    void spi_half() {
        sck_ = !sck_;
        if (!(r_[TRISC] & 8))
            set(RC + 3, sck_ ? High : Low);
        spi_edge();
    }
    // With CKE = 0 data go out at the first edge of each pulse and come in at the second one.
    void spi_edge() {
        const bool leading = !(spi_left_ & 1), out = leading != bool(r_[SSPSTAT] & 0x40);
        if (out) {
            if (!(r_[SSPSTAT] & 0x40) || spi_left_ > 1)
                out_bit();
        } else {
            in_ = bit(RC + 4);
            shift_ = static_cast<std::uint8_t>(shift_ << 1 | in_);
        }
        if (--spi_left_)
            return;
        if (r_[SSPSTAT] & 1 && spi_slave()) {
            r_[SSPCON] |= 0x40;
        } else {
            r_[SSPBUF] = shift_;
            r_[SSPSTAT] |= 1;
        }
        r_[PIR1] |= SSPIF;
        if (spi_slave())
            spi_left_ = 16;
    }

    // The I2C master. A step has quarter-like parts of half a clock period each.
    enum Step { Idle, Start, Again, Stop, Send, Receive, Acknowledge };
    void start_step(Step s, int bits) {
        step_ = s;
        bits_ = bits;
        part_ = 0;
        i2c_wait_ = 0;
        follows_ = false;
    }
    void command(int v) {
        if (step_ != Idle) {
            r_[SSPCON] |= 0x80;
            return;
        }
        if (v & 1)
            start_step(Start, 0);
        else if (v & 2)
            start_step(Again, 0);
        else if (v & 4)
            start_step(Stop, 0);
        else if (v & 8)
            start_step(Receive, 8);
        else
            start_step(Acknowledge, 1);
    }
    void lines(bool scl, bool sda) {
        if (scl != scl_ || sda != sda_) {
            scl_ = scl, sda_ = sda;
            set(RC + 3, scl ? Open : Low);
            set(RC + 4, sda ? Open : Low);
        }
    }
    void finish(int bit) {
        step_ = Idle;
        r_[SSPCON2] &= ~bit;
        r_[PIR1] |= SSPIF;
    }
    void collide() {
        step_ = Idle;
        r_[SSPCON2] &= 0xe0;
        r_[SSPSTAT] &= ~5;
        r_[PIR2] |= BCLIF;
        lines(true, true);
    }
    void master() { // twice in each instruction cycle
        if (--i2c_wait_ > 0)
            return;
        if (scl_ && part_ && !bit(RC + 3))
            return; // somebody else holds the clock
        i2c_wait_ = (r_[SSPADD] & 0x7f) + 1;
        const int part = part_++;
        if (part == 0 && std::exchange(follows_, false))
            i2c_wait_--; // a bit after another one: the clock is already low
        switch (step_) {
        case Start:
        case Again:
            if (part == 0) {
                lines(step_ == Start, true);
            } else if (part == 1) {
                lines(true, true);
            } else if (part == 2) {
                if (!bit(RC + 4)) {
                    collide();
                    return;
                }
                lines(true, false);
            } else {
                lines(false, false);
                r_[SSPSTAT] = (r_[SSPSTAT] & 0xc7) | 8;
                finish(step_ == Start ? 1 : 2);
            }
            break;
        case Stop:
            if (part == 0) {
                lines(false, false);
            } else if (part == 1) {
                lines(true, false);
            } else if (part == 2) {
                lines(true, true);
            } else {
                r_[SSPSTAT] = (r_[SSPSTAT] & 0xc7) | 16;
                finish(4);
            }
            break;
        case Send:
            if (part == 0) {
                lines(false, bits_ == 1 || shift_ & 0x80);
            } else if (part == 1) {
                lines(true, sda_);
            } else {
                const bool seen = bit(RC + 4);
                if (bits_ == 1) {
                    r_[SSPCON2] = (r_[SSPCON2] & 0xbf) | seen << 6;
                } else if (sda_ && !seen) {
                    collide();
                    return;
                }
                shift_ = static_cast<std::uint8_t>(shift_ << 1);
                lines(false, sda_);
                part_ = 0, i2c_wait_ = 1, follows_ = true;
                if (--bits_ == 1)
                    r_[SSPSTAT] &= ~1;
                if (!bits_) {
                    r_[SSPSTAT] &= ~4;
                    lines(false, true);
                    finish(0);
                }
            }
            break;
        case Receive:
            if (part == 0) {
                lines(false, true);
            } else if (part == 1) {
                lines(true, true);
            } else {
                shift_ = static_cast<std::uint8_t>(shift_ << 1 | bit(RC + 4));
                lines(false, true);
                part_ = 0, i2c_wait_ = 1, follows_ = true;
                if (!--bits_) {
                    if (r_[SSPSTAT] & 1)
                        r_[SSPCON] |= 0x40;
                    else
                        r_[SSPBUF] = shift_, r_[SSPSTAT] |= 1;
                    finish(8);
                }
            }
            break;
        case Acknowledge:
            if (part == 0) {
                lines(false, r_[SSPCON2] & 0x20);
            } else if (part == 1) {
                lines(true, sda_);
            } else {
                lines(false, sda_);
                finish(16);
            }
            break;
        case Idle:
            break;
        }
    }

    // The I2C slave follows the edges of the bus.
    enum Slave { Quiet, Address, Taking, Giving, Deaf };
    void bus_moved(bool scl, bool sda, bool scl_moved) {
        if (!scl_moved) {
            if (!scl)
                return;
            r_[SSPSTAT] = (r_[SSPSTAT] & 0xe7) | (sda ? 16 : 8);
            slave_ = sda ? Quiet : Address;
            bits_ = 0;
            if ((r_[SSPCON] & 15) == 14)
                r_[PIR1] |= SSPIF;
            return;
        }
        if (slave_ == Quiet || slave_ == Deaf)
            return;
        if (scl) {
            if (bits_ < 8 && slave_ != Giving)
                shift_ = static_cast<std::uint8_t>(shift_ << 1 | sda);
            else if (bits_ == 8 && slave_ == Giving)
                nacked_ = sda;
            bits_++;
            return;
        }
        if (bits_ == 0)
            return;
        if (slave_ == Giving) {
            if (bits_ < 8) {
                sda_ = shift_ >> (7 - bits_) & 1;
                set(RC + 4, sda_ ? Open : Low);
            } else if (bits_ == 8) {
                r_[SSPSTAT] &= ~1;
                set(RC + 4, Open), sda_ = true;
            } else {
                bits_ = 0;
                r_[PIR1] |= SSPIF;
                if (nacked_)
                    slave_ = Deaf, r_[SSPSTAT] &= ~4;
                else
                    hold_clock();
            }
            return;
        }
        if (bits_ == 8) {
            const bool general = r_[SSPCON2] & 0x80 && shift_ == 0;
            if (slave_ == Address && shift_ >> 1 != r_[SSPADD] >> 1 && !general) {
                slave_ = Deaf;
                return;
            }
            const bool full = r_[SSPSTAT] & 1 || r_[SSPCON] & 0x40;
            if (full)
                r_[SSPCON] |= 0x40;
            else
                r_[SSPBUF] = shift_, r_[SSPSTAT] |= 1;
            r_[SSPSTAT] = (r_[SSPSTAT] & ~0x20) | (slave_ == Taking ? 0x20 : 0);
            if (slave_ == Address)
                r_[SSPSTAT] = (r_[SSPSTAT] & ~4) | (shift_ & 1) << 2;
            sda_ = full;
            if (!full)
                set(RC + 4, Low);
        } else if (bits_ == 9) {
            bits_ = 0;
            sda_ = true;
            set(RC + 4, Open);
            r_[PIR1] |= SSPIF;
            const bool give_next = slave_ == Address && shift_ & 1;
            slave_ = give_next ? Giving : Taking;
            if (give_next)
                r_[SSPSTAT] &= ~1, hold_clock();
            else if (r_[SSPCON2] & 1) // the slave may ask for time
                hold_clock();
        }
    }
    void hold_clock() {
        r_[SSPCON] &= ~0x10;
        scl_ = false;
        set(RC + 3, Low);
    }
    void give() {
        if (slave_ == Giving)
            sda_ = shift_ & 0x80;
        set(RC + 4, sda_ ? Open : Low);
        scl_ = true;
        set(RC + 3, Open);
    }

    // ------------------------------------------------------------ edges at the pins

    std::uint32_t look() {
        std::uint32_t v = 0;
        for (const int pin : {RA + 4, RA5 + 0, RB + 0, RB + 4, RB + 5, RB + 6, RB + 7, RC + 0, RC + 1, RC + 2, RC + 3, RC + 4})
            v |= std::uint32_t(bit(pin)) << pin;
        return v;
    }

    void edges(std::uint32_t pins, std::uint32_t moved) {
        auto is = [&](int pin) { return moved >> pin & 1; };
        auto high = [&](int pin) { return bool(pins >> pin & 1); };
        if (is(RB) && high(RB) == bool(r_[OPTION] & 0x40))
            r_[INTCON] |= 2;
        if (moved >> (RB + 4) & 15) {
            const unsigned watch = r_[TRISB] & 0xf0;
            if ((pins >> RB ^ rb_) & watch)
                r_[INTCON] |= 1;
        }
        if (is(RA + 4) && r_[OPTION] & 0x20 && high(RA + 4) != bool(r_[OPTION] & 0x10) && !asleep_ && !still0_)
            count0();
        const int clock1 = r_[T1CON] & 8 ? RC + 1 : RC;
        if (is(clock1) && high(clock1) && (r_[T1CON] & 3) == 3 && (!asleep_ || r_[T1CON] & 4))
            count1();
        for (int i = 0; i < 2; i++) {
            const int mode = r_[i ? CCP2CON : CCP1CON] & 15, pin = RC + 2 - i;
            if (mode < 4 || mode > 7 || !is(pin) || high(pin) != (mode > 4) || asleep_)
                continue;
            if (++edges_[i] < (mode == 6 ? 4 : mode == 7 ? 16 : 1))
                continue;
            edges_[i] = 0;
            const int low = i ? CCPR2L : CCPR1L;
            r_[low] = r_[TMR1L], r_[low + 1] = r_[TMR1H];
            i ? r_[PIR2] |= CCP2IF : r_[PIR1] |= CCP1IF;
        }
        if (spi_slave()) {
            const bool chosen = (r_[SSPCON] & 1) || !high(RA5);
            if (is(RA5) && !(r_[SSPCON] & 1)) {
                spi_left_ = 16;
                dirty_ = true;
                if (chosen && r_[SSPSTAT] & 0x40)
                    out_bit();
                show();
            }
            if (is(RC + 3) && chosen) {
                if (!spi_left_)
                    spi_left_ = 16;
                if ((high(RC + 3) != bool(r_[SSPCON] & 0x10)) == !(spi_left_ & 1))
                    spi_edge();
            }
        } else if (i2c_slave()) {
            if (is(RC + 3))
                bus_moved(high(RC + 3), high(RC + 4), true);
            else if (is(RC + 4))
                bus_moved(high(RC + 3), high(RC + 4), false);
        }
        if (asleep_ && requests())
            wake();
    }

    // ------------------------------------------------------------ what the pins show

    enum Out : std::uint8_t { Low, High, Open, Pulled, Unknown };
    void set(int pin, Out v) {
        if (shown_[pin] == v)
            return;
        shown_[pin] = v;
        if (v == Pulled)
            drive(pin, Level::High, port_, Strength::Weak, DelayMode::Transport);
        else
            drive(pin, v == Low ? Level::Low : v == High ? Level::High : Level::Z, port_, Strength::Strong, DelayMode::Transport);
    }
    void show() {
        dirty_ = false;
        const int mode = newer_ ? r_[CMCON] & 7 : 7;
        for (int i = 0; i < 6; i++) {
            bool v = r_[PORTA] >> i & 1;
            if (i == 4 && (mode == 1 || mode == 3 || mode == 5))
                v = r_[CMCON] & 0x40;
            if (i == 5 && (mode == 3 || mode == 5))
                v = r_[CMCON] & 0x80;
            set(ra(i), r_[TRISA] >> i & 1 ? Open : !v ? Low : i == 4 ? Open : High);
        }
        const bool pulled = !(r_[OPTION] & 0x80), programmable = !small_ && config_ & 0x80;
        for (int i = 0; i < 8; i++) {
            const bool in = r_[TRISB] >> i & 1 || (i == 3 && programmable);
            set(RB + i, in ? (pulled && r_[TRISB] >> i & 1 ? Pulled : Open) : r_[PORTB] >> i & 1 ? High : Low);
        }
        if (programmable && !(r_[TRISB] & 8))
            warn("low-voltage-programming",
                 "RB3 is no output while the configuration allows programming with a low voltage (LVP). Switch that off");
        for (int i = 0; i < 8; i++) {
            bool in = r_[TRISC] >> i & 1, v = r_[PORTC] >> i & 1;
            if (i < 2 && r_[T1CON] & 8)
                in = true;
            const int ccp = r_[i == 1 ? CCP2CON : CCP1CON] & 15;
            if ((i == 1 || i == 2) && (ccp == 8 || ccp == 9 || ccp >= 12))
                v = high_[2 - i];
            if (r_[SSPCON] & 0x20 && !i2c()) {
                if (i == 3)
                    v = sck_, in |= spi_slave();
                else if (i == 4)
                    in = true;
                else if (i == 5)
                    v = sdo_, in |= (r_[SSPCON] & 15) == 4 && bit(RA5);
            }
            if (i2c() && (i == 3 || i == 4)) {
                set(RC + i, (i == 3 ? scl_ : sda_) ? Open : Low);
                continue;
            }
            if (r_[RCSTA] & 0x80 && i == 7)
                in = true;
            if (r_[RCSTA] & 0x80 && i == 6 && r_[TXSTA] & 0x20)
                in = false, v = !tx_bits_ || tx_shift_ & 1;
            set(RC + i, in ? Open : v ? High : Low);
        }
    }

    // ------------------------------------------------------------ instructions

    void push(std::uint16_t a) {
        stack_[depth_++ & 7] = a;
        if (depth_ > 8)
            warn("stack", "more than eight calls inside each other: the oldest return address is lost");
    }
    void pop() {
        if (depth_ <= 0)
            warn("stack", "a return without a call");
        pc_ = stack_[(depth_ > 0 ? --depth_ : 7) & 7];
        skip_ = 1;
    }
    void flags(int which, int v) { r_[STATUS] = static_cast<std::uint8_t>((r_[STATUS] & ~which) | v); }
    static int zero(int v) { return v & 0xff ? 0 : Z; }

    int add(int a, int b) {
        const int v = a + b;
        sums_ = zero(v) | (v > 0xff ? C : 0) | ((a & 15) + (b & 15) > 15 ? DC : 0);
        return v & 0xff;
    }
    int minus(int a, int b) { // carry means: no borrow
        const int v = a - b;
        sums_ = zero(v) | (v >= 0 ? C : 0) | ((a & 15) >= (b & 15) ? DC : 0);
        return v & 0xff;
    }

    void execute() {
        const int op = op_, f = op & 0x7f, k = op & 0xff;
        switch (op >> 12) {
        case 0: {
            if (op >> 7 == 0) {
                control(op);
                return;
            }
            const int what = op >> 8 & 15, a = address(f);
            if (what == 0) { // MOVWF
                write(a, w_);
                return;
            }
            const int v = what == 1 ? 0 : read(a);
            int out = 0, which = Z;
            sums_ = 0;
            switch (what) {
            case 1: out = 0; break;                                            // CLRF, CLRW
            case 2: out = minus(v, w_), which = Z | C | DC; break;             // SUBWF
            case 3: out = (v - 1) & 0xff; break;                               // DECF
            case 4: out = v | w_; break;                                       // IORWF
            case 5: out = v & w_; break;                                       // ANDWF
            case 6: out = v ^ w_; break;                                       // XORWF
            case 7: out = add(v, w_), which = Z | C | DC; break;               // ADDWF
            case 8: out = v; break;                                            // MOVF
            case 9: out = ~v & 0xff; break;                                    // COMF
            case 10: out = (v + 1) & 0xff; break;                              // INCF
            case 11: out = (v - 1) & 0xff, which = 0; break;                   // DECFSZ
            case 12: out = v >> 1 | (r_[STATUS] & C) << 7, which = C, sums_ = v & 1; break;           // RRF
            case 13: out = (v << 1 | (r_[STATUS] & C)) & 0xff, which = C, sums_ = v >> 7 & 1; break;  // RLF
            case 14: out = (v << 4 | v >> 4) & 0xff, which = 0; break;         // SWAPF
            case 15: out = (v + 1) & 0xff, which = 0; break;                   // INCFSZ
            }
            if (which == Z)
                sums_ = zero(out);
            if (a == STATUS && which && op & 0x80) // it cannot write these bits, only set them by its result
                out = (out & ~7) | (r_[STATUS] & 7);
            if (op & 0x80)
                write(a, static_cast<std::uint8_t>(out));
            else
                w_ = static_cast<std::uint8_t>(out);
            flags(which, sums_ & which);
            if ((what == 11 || what == 15) && !out)
                jump_over();
            return;
        }
        case 1: {
            const int a = address(f), b = 1 << (op >> 7 & 7), what = op >> 10 & 3;
            const int v = read(a);
            if (what == 0)
                write(a, static_cast<std::uint8_t>(v & ~b));
            else if (what == 1)
                write(a, static_cast<std::uint8_t>(v | b));
            else if (bool(v & b) == (what == 3))
                jump_over();
            return;
        }
        case 2:
            if (!(op & 0x800))
                push(pc_);
            pc_ = static_cast<std::uint16_t>((r_[PCLATH] & 0x18) << 8 | (op & 0x7ff));
            skip_ = 1;
            return;
        default:
            switch (op >> 8 & 15) {
            case 0: case 1: case 2: case 3:
                w_ = static_cast<std::uint8_t>(k);
                return;
            case 4: case 5: case 6: case 7:
                w_ = static_cast<std::uint8_t>(k);
                pop();
                return;
            case 8:
                w_ |= k;
                break;
            case 9:
                w_ &= k;
                break;
            case 10:
                w_ ^= k;
                break;
            case 12: case 13:
                w_ = static_cast<std::uint8_t>(minus(k, w_));
                flags(Z | C | DC, sums_);
                return;
            case 14: case 15:
                w_ = static_cast<std::uint8_t>(add(k, w_));
                flags(Z | C | DC, sums_);
                return;
            default:
                warn("opcode", "an instruction that does not exist");
                return;
            }
            flags(Z, zero(w_));
        }
    }

    void control(int op) {
        switch (op) {
        case 0x08: // RETURN
            pop();
            break;
        case 0x09: // RETFIE
            pop();
            r_[INTCON] |= 0x80;
            break;
        case 0x62: // OPTION, TRIS: from older chips
            write(OPTION, w_);
            break;
        case 0x63:
            sleep();
            break;
        case 0x64: // CLRWDT
            dog_fed_ = now();
            pre_dog_clear();
            r_[STATUS] |= TO | PD;
            break;
        case 0x65: case 0x66: case 0x67:
            write(TRISA + op - 0x65, w_);
            break;
        default:
            if (op & 0x1f)
                warn("opcode", "an instruction that does not exist");
        }
    }
    void jump_over() {
        pc_ = (pc_ + 1) & 0x1fff;
        skip_ = 1;
    }

    const bool small_; // a 16F84A
    const bool newer_; // the A type, with comparators
    const int words_;  // of flash
    const Time period_;
    std::array<std::uint16_t, 4096> flash_{};
    std::array<std::uint16_t, 4> block_{};
    std::array<std::uint8_t, 128> eeprom_{};
    std::array<std::uint8_t, 192> ram_{};
    std::array<std::uint8_t, 0x200> r_{};
    std::uint16_t config_ = 0x3fff;

    std::uint8_t w_ = 0, pins_ = 0, rb_ = 0;
    std::uint16_t pc_ = 0, at_ = 0, op_ = 0;
    std::array<std::uint16_t, 8> stack_{};
    int depth_ = 0, q_ = 0, skip_ = 0, sums_ = 0, starting_ = 0, unlock_ = 0;
    std::uint64_t count_ = 0;
    std::uint32_t naps_ = 0, before_ = 0;
    bool held_ = false, asleep_ = false, pending_ = false, halted_ = false, dirty_ = false;
    bool rc_ = false, drains_ = false, echo_ = false, osc_ = false;
    Time port_ = 0, dog_ = 0, wait_ = 0, ready_ = 0, edge_ = -kSec, length_ = kUs, dog_fed_ = 0, write_until_ = 0;

    int pre0_ = 0, still0_ = 0, pre1_ = 0, pre2_ = 0, post2_ = 0;
    bool reset1_ = false;
    int edges_[2] = {}, duty_[2] = {};
    bool high_[2] = {}, pwm_[2] = {};

    int convert_ = 0, result_ = 0;
    Time convert_until_ = 0, switched_ = 0;
    double held_volts_ = 0, from_ = 0;
    std::uint8_t compared_ = 0;

    unsigned tx_shift_ = 1, rx_shift_ = 0;
    int tx_bits_ = 0, tx_wait_ = 0, rx_left_ = 0, rx_wait_ = 0, received_ = 0;
    bool tx_full_ = false, rx_high_ = true;
    std::uint8_t fifo_[2] = {}, flags_[2] = {};

    std::uint8_t shift_ = 0;
    int spi_left_ = 0, spi_wait_ = 0, bits_ = 0, part_ = 0, i2c_wait_ = 0;
    Step step_ = Idle;
    Slave slave_ = Quiet;
    bool scl_ = true, sda_ = true, sdo_ = true, sck_ = false, in_ = false, nacked_ = false, follows_ = false;

    std::array<Out, kPinCount> shown_{};
};

} // namespace theseus::pic14
