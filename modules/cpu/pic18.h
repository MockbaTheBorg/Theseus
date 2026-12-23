// PIC18F4550 and PIC18LF4550 microcontrollers, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Source: Microchip PIC18F2455/2550/4455/4550 datasheet, DS39632E.
//
// One call of cycle() is one instruction cycle of four clocks, Q1 to Q4, and it comes at Q2, where the ports are
// read. An instruction does all its work there; what it writes to a port reaches the pin after the Q1 that follows
// the cycle of the write. The clock comes from edges at OSC1 or at RC1 (the Timer1 oscillator), counted, or from the
// internal oscillator or the PLL, in time. What needs less than a cycle, as the edges of a PWM output, SPI at FOSC/4
// or the clock of I2C, is put in time with delays and events.
//
// Left out: USB and the streaming parallel port (RC4 and RC5 stay inputs), the synchronous modes of the EUSART and its
// auto-baud detection, I2C slaves with 10-bit addresses, brown-out, the output of CVREF at RA2, OSCTUNE, code and
// write protection, writes to the configuration, and the debugger and programming through the pins.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "disassemble/pic18.h"
#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus::pic18 {

enum : int {
    RA0 = 0, OSC2 = 6, OSC1 = 7, RB0 = 8, RC0 = 16, RC1, RC2, RC4, RC5, RC6, RC7, RD0 = 23, RE0 = 31, RE1, RE2,
    MCLR, VUSB, VDD, VSS, VDD2, VSS2, kPinCount
};
inline constexpr const char *kPins[] = {
    "RA0", "RA1", "RA2", "RA3", "RA4", "RA5", "OSC2", "OSC1", "RB0", "RB1", "RB2", "RB3", "RB4", "RB5", "RB6", "RB7",
    "RC0", "RC1", "RC2", "RC4", "RC5", "RC6", "RC7", "RD0", "RD1", "RD2", "RD3", "RD4", "RD5", "RD6", "RD7",
    "RE0", "RE1", "RE2", "MCLR", "VUSB", "VDD", "VSS", "VDD2", "VSS2"};
// The pin of each bit of the ports A to E, or -1. RA6 is OSC2, and RE3 is MCLR.
inline constexpr int kPortPin[5][8] = {{0, 1, 2, 3, 4, 5, 6, -1},
                                       {8, 9, 10, 11, 12, 13, 14, 15},
                                       {16, 17, 18, -1, 19, 20, 21, 22},
                                       {23, 24, 25, 26, 27, 28, 29, 30},
                                       {31, 32, 33, 34, -1, -1, -1, -1}};
// The pins of AN0 to AN12.
inline constexpr int kAnalogPin[13] = {0, 1, 2, 3, 5, RE0, RE1, RE2, RB0 + 2, RB0 + 3, RB0 + 1, RB0 + 4, RB0};

// Special function registers, by their address.
enum : int {
    UCON = 0xf6d, SPPCON = 0xf65,
    PORTA = 0xf80, PORTB, PORTC, PORTD, PORTE, LATA = 0xf89, LATB, LATC, LATD, LATE,
    TRISA = 0xf92, TRISB, TRISC, TRISD, TRISE, OSCTUNE = 0xf9b, PIE1 = 0xf9d, PIR1, IPR1, PIE2, PIR2, IPR2,
    EECON1 = 0xfa6, EECON2, EEDATA, EEADR, RCSTA = 0xfab, TXSTA, TXREG, RCREG, SPBRG, SPBRGH, T3CON, TMR3L, TMR3H,
    CMCON, CVRCON, ECCP1AS, ECCP1DEL, BAUDCON, CCP2CON = 0xfba, CCPR2L, CCPR2H, CCP1CON, CCPR1L, CCPR1H,
    ADCON2, ADCON1, ADCON0, ADRESL, ADRESH, SSPCON2, SSPCON1, SSPSTAT, SSPADD, SSPBUF, T2CON, PR2, TMR2, T1CON,
    TMR1L, TMR1H, RCON, WDTCON, HLVDCON, OSCCON, T0CON = 0xfd5, TMR0L, TMR0H, STATUS, FSR2L, FSR2H, PLUSW2,
    PREINC2, POSTDEC2, POSTINC2, INDF2, BSR, FSR1L, FSR1H, PLUSW1, PREINC1, POSTDEC1, POSTINC1, INDF1, WREG, FSR0L,
    FSR0H, PLUSW0, PREINC0, POSTDEC0, POSTINC0, INDF0, INTCON3, INTCON2, INTCON, PRODL, PRODH, TABLAT, TBLPTRL,
    TBLPTRH, TBLPTRU, PCL, PCLATH, PCLATU, STKPTR, TOSL, TOSH, TOSU
};
enum { C = 1, DC = 2, Z = 4, OV = 8, N = 16 }; // STATUS
// Interrupt flags of PIR1 and PIR2.
enum { TMR1IF = 1, TMR2IF = 2, CCP1IF = 4, SSPIF = 8, TXIF = 16, RCIF = 32, ADIF = 64 };
enum { CCP2IF = 1, TMR3IF = 2, HLVDIF = 4, BCLIF = 8, EEIF = 16, CMIF = 64, OSCFIF = 128 };

class Pic18 : public Module, public CpuDebug {
  public:
    explicit Pic18(const Params &p) : low_voltage_(p.str("type") == "18LF4550") {
        // The HEX file of a PIC18 has bytes at their addresses: the configuration at 300000h, the ID at 200000h and the
        // EEPROM at F00000h. Bytes that it does not give keep the values of a new chip.
        config_ = {0x00, 0x05, 0x1f, 0x1f, 0x00, 0x83, 0x85, 0x00, 0x0f, 0xc0, 0x0f, 0xe0, 0x0f, 0x40};
        flash_.fill(0xff);
        id_.fill(0xff);
        eeprom_.fill(0xff);
        if (const std::string f = p.str("image"); !f.empty()) {
            load_image(f, flash_, Piece{0, 1, 0});
            load_image(f, id_, Piece{0x200000, 1, 0});
            load_image(f, config_, Piece{0x300000, 1, 0});
            load_image(f, eeprom_, Piece{0xf00000, 1, 0});
        }
        if (const std::string f = p.str("eeprom"); !f.empty())
            load_image(f, eeprom_);
    }

    void start() override {
        port_ = Delay{25, 50, 150}.at(corner());
        dog_ = Delay{3.5e6, 4.1e6, 4.8e6}.at(corner());
        pwrt_ = Delay{57e6, 65.5e6, 77.1e6}.at(corner());
        frc_ = Delay{0.6e3, 0.8e3, 1.0e3}.at(corner());
        for (std::uint8_t &b : ram_)
            b = static_cast<std::uint8_t>(random());
        for (std::uint8_t &b : sfr_)
            b = static_cast<std::uint8_t>(random());
        decode_config();
        shown_.fill(Unknown);
        echo_ = is_analog(OSC1) || is_analog(OSC2);
        drive(OSC1, Level::Z, 0);
        if (osc2_crystal())
            drive(OSC2, !bit(OSC1), 0);
        sensitive(MCLR, Edge::Both);
        for (int pin : kWatched)
            sensitive(pin, Edge::Both);
        sfr_[RCON & 0xff] = 0x1c; // RI, TO and PD set: a power-on reset
        stkptr_ = 0;
        held_ = mclre_ && !bit(MCLR);
        clear();
        // The power-up timer, then the oscillator start-up timer counts 1024 clocks of a crystal, then the PLL locks.
        ready_ = pwrten_ ? pwrt_ : 0;
        power_up();
        before_ = look();
        if (!(config_[6] & 0x80))
            warn("not-simulated", "DEBUG is on in the configuration: the debugger is not simulated");
    }

    void on_change() override {
        if (changed(OSC1)) {
            const bool v = bit(OSC1);
            if (echo_ && osc2_crystal() && !stopped_)
                drive(OSC2, !v, ns(10));
            if (v)
                osc_edge();
        }
        if (changed(MCLR) && mclre_) {
            const bool low = !bit(MCLR);
            if (low && !held_) {
                if (asleep_ || idle_)
                    sfr_[RCON & 0xff] = (sfr_[RCON & 0xff] & ~0x04) | 0x08; // TO set, PD clear
                clear();
            } else if (!low && held_) {
                ready_ = now();
                if (stopped_)
                    restart_clock();
            }
            held_ = low;
        }
        if (const std::uint64_t pins = look(); pins != before_) {
            const std::uint64_t moved = pins ^ before_;
            before_ = pins;
            if (!held_)
                edges(pins, moved);
        }
    }

    void on_event(std::uint32_t tag) override {
        // Events of a clock, a nap or a transfer that has been given up carry an old number and are ignored.
        const std::uint32_t base = tag & ~0xffffu, n = tag & 0xffff;
        if (base == kTickBase && n == (gen_ & 0xffff) && use_ != None)
            timed_tick();
        else if (base == kNapBase && n == (naps_ & 0xffff) && asleep_)
            nap();
        else if (base == kSpiBase && n == (mssp_gen_ & 0xffff))
            spi_timed();
        else if (base == kI2cBase && n == (mssp_gen_ & 0xffff))
            i2c_timed();
        else if (base == kMeasureBase && n == (measure_gen_ & 0xffff))
            measure_event();
        else if (base == kFailBase && n == (fail_gen_ & 0xffff))
            fail_safe();
    }

    std::vector<MemoryView> memories() override {
        return {{"EEPROM", eeprom_, true, true}, {"RAM", ram_}, {"Flash", flash_, false, true}};
    }
    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return at_; }
    std::uint64_t instructions() const override { return count_; }
    std::int64_t code(std::uint64_t a) const override { return a & 1 || a >= flash_.size() ? -1 : word(static_cast<std::uint32_t>(a)); }
    std::uint64_t code_size() const override { return flash_.size(); }
    int code_digits() const override { return 4; }
    std::vector<std::string> spaces() const override { return {"data"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(
            pic18_text([this](std::uint32_t at) -> long { return at < flash_.size() ? long(word(at)) : -1; },
                       static_cast<std::uint32_t>(a), xinst_),
            {"call", "rcall", "callw"});
    }
    std::vector<RegisterView> registers() const override {
        std::vector<RegisterView> out{{"PC", at_, 24}, {"WREG", r(WREG), 8}, {"STATUS", r(STATUS), 8},
                                      {"BSR", r(BSR), 8}, {"FSR0", fsr(0), 16}, {"FSR1", fsr(1), 16},
                                      {"FSR2", fsr(2), 16}, {"STKPTR", stkptr_, 8},
                                      {"TOS", stkptr_ & 31 ? stack_[stkptr_ & 31] : 0, 24},
                                      {"TBLPTR", tblptr(), 24}, {"PROD", static_cast<std::uint64_t>(r(PRODH) << 8 | r(PRODL)), 16}};
        for (const auto &[name, a] : std::initializer_list<std::pair<const char *, int>>{
                 {"INTCON", INTCON}, {"PIR1", PIR1}, {"PIE1", PIE1}, {"PIR2", PIR2}, {"PIE2", PIE2}, {"RCON", RCON},
                 {"OSCCON", OSCCON}, {"PORTA", PORTA}, {"PORTB", PORTB}, {"PORTC", PORTC}, {"PORTD", PORTD},
                 {"LATA", LATA}, {"LATB", LATB}, {"LATC", LATC}, {"LATD", LATD}, {"TRISA", TRISA}, {"TRISB", TRISB},
                 {"TRISC", TRISC}, {"TRISD", TRISD}, {"T0CON", T0CON}, {"T1CON", T1CON}, {"T2CON", T2CON}})
            out.push_back({name, r(a), 8});
        out.push_back({"TMR0", t0_, 16});
        out.push_back({"TMR1", t1_, 16});
        out.push_back({"TMR3", t3_, 16});
        return out;
    }

  private:

    // Pins with edges that matter: T0CKI, SS, port B, T13CKI, T1OSI and CCP2, CCP1, RX.
    static constexpr int kWatched[] = {4, 5, 8, 9, 10, 11, 12, 13, 14, 15, RC0, RC1, RC2, RC7};

    std::uint8_t &r(int a) { return sfr_[a & 0xff]; }
    std::uint8_t r(int a) const { return sfr_[a & 0xff]; }
    std::uint16_t word(std::uint32_t a) const {
        return a + 1 < flash_.size() ? static_cast<std::uint16_t>(flash_[a] | flash_[a + 1] << 8) : 0;
    }
    std::uint32_t fsr(int n) const {
        static constexpr int low[3] = {FSR0L, FSR1L, FSR2L};
        return static_cast<std::uint32_t>((r(low[n] + 1) & 15) << 8 | r(low[n]));
    }
    void set_fsr(int n, std::uint32_t v) {
        static constexpr int low[3] = {FSR0L, FSR1L, FSR2L};
        r(low[n]) = static_cast<std::uint8_t>(v);
        r(low[n] + 1) = static_cast<std::uint8_t>(v >> 8 & 15);
    }
    std::uint32_t tblptr() const { return static_cast<std::uint32_t>((r(TBLPTRU) & 0x3f) << 16 | r(TBLPTRH) << 8 | r(TBLPTRL)); }
    void set_tblptr(std::uint32_t v) {
        r(TBLPTRL) = static_cast<std::uint8_t>(v);
        r(TBLPTRH) = static_cast<std::uint8_t>(v >> 8);
        r(TBLPTRU) = static_cast<std::uint8_t>(v >> 16 & 0x3f);
    }

    // ------------------------------------------------------------ configuration and clocks

    void decode_config() {
        static constexpr int plldivs[8] = {1, 2, 3, 4, 5, 6, 10, 12}, plls[4] = {2, 3, 4, 6};
        fosc_ = config_[1] & 15;
        plldiv_ = plldivs[config_[0] & 7];
        const int cpudiv = config_[0] >> 3 & 3;
        pll_ = fosc_ == 2 || fosc_ == 3 || fosc_ == 6 || fosc_ == 7 || fosc_ >= 14;
        postdiv_ = pll_ ? plls[cpudiv] : cpudiv + 1;
        internal_ = fosc_ >= 8 && fosc_ <= 11;
        ra6_port_ = fosc_ == 4 || fosc_ == 6 || fosc_ == 8;
        clko_ = fosc_ == 5 || fosc_ == 7 || fosc_ == 9;
        ieso_ = config_[1] & 0x80;
        fcmen_ = config_[1] & 0x40;
        pwrten_ = !(config_[2] & 1);
        wdten_ = config_[3] & 1;
        wdtps_ = config_[3] >> 1 & 15;
        mclre_ = config_[5] & 0x80;
        pbaden_ = config_[5] & 2;
        ccp2mx_ = config_[5] & 1;
        stvren_ = config_[6] & 1;
        lvp_ = config_[6] & 4;
        xinst_ = config_[6] & 0x40;
    }
    // A crystal at OSC1 and OSC2 that needs the start-up timer: XT, HS and their PLL modes.
    bool crystal() const { return fosc_ <= 3 || fosc_ >= 12; }
    // OSC2 is the other side of a crystal, also when the crystal is there only for USB.
    bool osc2_crystal() const { return crystal() || fosc_ == 10 || fosc_ == 11; }

    enum Clock { Primary, Secondary, Internal, None };

    // The clock the CPU runs on now, by OSCCON and the configuration.
    Clock wanted() const {
        const int scs = r(OSCCON) & 3;
        if (scs & 2 || internal_ || failed_)
            return Internal;
        if (scs == 1)
            return r(T1CON) & 8 ? Secondary : Primary;
        if (!primary_ok_ && ieso_ && crystal())
            return Internal; // two-speed start-up: the internal oscillator runs while the crystal starts
        return Primary;
    }

    void choose_clock() {
        const Clock want = stopped_ ? None : wanted();
        const double period = want == Internal ? internal_period() : want == Primary && pll_ ? pll_period() : 0;
        const bool ok = want == Primary && primary_ok_;
        if (want == use_ && period == period_ && ok == use_ok_)
            return;
        use_ = want;
        use_ok_ = ok;
        edges_ = 0;
        gen_++;
        period_ = period;
        // OSTS: the primary clock runs the device. IOFS: the internal oscillator is stable.
        r(OSCCON) = static_cast<std::uint8_t>((r(OSCCON) & ~0x0c) | (want == Primary && primary_ok_ ? 8 : 0) |
                                              (want == Internal && (r(OSCCON) & 0x70) ? 4 : 0));
        r(T1CON) = static_cast<std::uint8_t>((r(T1CON) & ~0x40) | (want == Secondary ? 0x40 : 0));
        listen();
        if (period_ > 0 && (want == Internal || primary_ok_)) {
            next_ = static_cast<double>(now()) + period_;
            schedule(static_cast<Time>(period_), kTickBase + (gen_ & 0xffff));
            tq_ = static_cast<Time>(period_ / 4);
        }
        if (fcmen_ && want == Primary)
            schedule(kMs, kFailBase + (++fail_gen_ & 0xffff));
    }
    // When OSC1 has to be heard: to count it for the CPU, for the start-up timer, to measure it for the PLL, or to
    // answer it at OSC2.
    void listen() {
        const bool pll_measure = pll_ && measuring_ > 0;
        const bool need = echo_ ? osc2_crystal() && !stopped_
                                : !stopped_ && (ost_ > 0 || pll_measure || (use_ == Primary && !pll_) || fcmen_);
        sensitive(OSC1, need ? (echo_ ? Edge::Both : Edge::Rise) : Edge::None);
    }
    double internal_period() const {
        const int ircf = r(OSCCON) >> 4 & 7;
        const double hz = ircf ? 125e3 * (1 << (ircf - 1)) : 31.25e3;
        return 4e12 / hz;
    }
    // FOSC from the PLL: 96 MHz from the input divided by PLLDIV, then by the postscaler.
    double pll_period() const {
        if (in_period_ <= 0)
            return 0;
        return static_cast<double>(in_period_) * plldiv_ * postdiv_ / 6.0;
    }

    void osc_edge() {
        const Time t = now();
        const Time period = t - last_osc_;
        last_osc_ = t;
        if (stopped_ || t < ready_)
            return;
        if (ost_ > 0) {
            if (--ost_ == 0)
                started();
            return;
        }
        if (pll_) {
            if (measuring_ > 0 && !std::exchange(fresh_, false)) {
                sum_ += period;
                if (--measuring_ == 0)
                    measured();
            }
            return;
        }
        if (use_ != Primary)
            return;
        require(period, fastest_, "clock-fast", "the clock is faster than this chip allows (48 MHz)");
        if (++edges_ < 4 * postdiv_)
            return;
        edges_ = 0;
        tq_ = period * postdiv_;
        if (clko_)
            clock_out();
        cycle();
    }
    void pll_check() {
        const double input = 1e12 / static_cast<double>(std::max<Time>(in_period_, 1)) / plldiv_;
        if (std::abs(input - 4e6) > 0.4e6 && !pll_warned_) {
            pll_warned_ = true;
            char s[120];
            std::snprintf(s, sizeof s, "the PLL needs 4 MHz from PLLDIV but gets %.2f MHz", input / 1e6);
            warn("pll-input", s);
        }
    }
    // The crystal has run for 1024 clocks. The PLL locks within 2 ms after.
    void started() {
        if (pll_) {
            lock_until_ = now() + 2 * kMs;
            measure_begin();
        } else {
            primary_ok_ = true;
            choose_clock();
        }
        listen();
    }
    // The PLL follows the input: its period is measured over 32 edges now and then, and OSC1 is not heard between.
    void measure_begin() {
        measuring_ = 32;
        sum_ = 0;
        fresh_ = true;
        listen();
        schedule(100 * kUs, kMeasureBase + (++measure_gen_ & 0xffff));
    }
    void measured() {
        in_period_ = sum_ / 32;
        pll_check();
        if (!primary_ok_ && now() >= lock_until_)
            primary_ok_ = true;
        choose_clock();
        listen();
        const Time next = primary_ok_ ? kMs : lock_until_ - now();
        schedule(std::max<Time>(next, kUs), kMeasureBase + (++measure_gen_ & 0xffff));
    }
    void measure_event() {
        if (stopped_ || !pll_)
            return;
        if (measuring_ > 0) { // the input has stopped: so does the PLL
            in_period_ = 0;
            primary_ok_ = false;
            choose_clock();
            schedule(kMs, kMeasureBase + (++measure_gen_ & 0xffff));
            return;
        }
        measure_begin();
    }
    // The fail-safe clock monitor: without OSC1 for a while the device runs from the internal oscillator.
    void fail_safe() {
        if (!fcmen_ || use_ != Primary || stopped_ || failed_)
            return;
        if (now() - last_osc_ > 2 * kMs) {
            failed_ = true;
            r(PIR2) |= OSCFIF;
            choose_clock();
            return;
        }
        schedule(kMs, kFailBase + (++fail_gen_ & 0xffff));
    }
    void timed_tick() {
        next_ += period_;
        // Rounded by hand: next_ is never negative, and llround() is slow in WebAssembly.
        schedule(std::max<Time>(static_cast<Time>(next_ + 0.5) - now(), 1), kTickBase + (gen_ & 0xffff));
        if (clko_)
            clock_out();
        cycle();
    }
    // FOSC/4 at RA6 in the EC modes and INTCKO: high from Q3 to Q4... low in the first half of the cycle.
    void clock_out() {
        if (held_)
            return;
        drive(OSC2, Level::High, 2 * tq_ + port_);
        drive(OSC2, Level::Low, 4 * tq_ + port_);
    }

    // After a power-on reset, or a wake-up from Sleep: what the oscillator needs before the CPU runs.
    void power_up() {
        primary_ok_ = !crystal() && !pll_;
        ost_ = crystal() ? 1024 : 0;
        measuring_ = 0;
        stopped_ = false;
        measure_gen_++;
        if (pll_ && !crystal()) { // EC with the PLL: it locks to the clock
            lock_until_ = std::max(now(), ready_) + 2 * kMs;
            measure_begin();
        }
        use_ = None;
        choose_clock();
    }
    void restart_clock() {
        stopped_ = false;
        if (internal_ || (r(OSCCON) & 2) || ((r(OSCCON) & 3) == 1 && r(T1CON) & 8)) {
            choose_clock();
            return;
        }
        power_up();
    }

    // ------------------------------------------------------------ resets

    // What every reset does. RCON and STKPTR are set by its caller.
    void clear() {
        pc_ = 0;
        busy_ = 0;
        asleep_ = idle_ = false;
        stall_until_ = 0;
        failed_ = false;
        for (const int a : {INTCON, INTCON3, PIR1, PIE1, PIR2, PIE2, T1CON, TMR2, T2CON, SSPCON1, SSPCON2, SSPSTAT,
                            SSPADD, ADCON0, ADCON2, CCP1CON, CCP2CON, ECCP1AS, ECCP1DEL, CVRCON, T3CON, SPBRG,
                            SPBRGH, RCSTA, TXREG, RCREG, EECON2, OSCTUNE, WDTCON, PCLATH, PCLATU, PCL, TBLPTRL,
                            TBLPTRH, TBLPTRU, TABLAT, BSR, FSR0H, FSR1H, FSR2H, UCON, SPPCON, EEADR, EEDATA, TMR0H})
            r(a) = 0;
        r(INTCON2) = 0xf5;
        r(INTCON3) = 0xc0;
        r(IPR1) = r(IPR2) = 0xff;
        r(TRISA) = 0x7f;
        r(TRISB) = r(TRISC) = r(TRISD) = 0xff;
        r(TRISE) = 0x07;
        r(PR2) = 0xff;
        r(T0CON) = 0xff;
        r(CMCON) = 0x07;
        r(TXSTA) = 0x02;
        r(BAUDCON) = 0x40;
        r(HLVDCON) = 0x05;
        r(ADCON1) = pbaden_ ? 0x00 : 0x07;
        r(OSCCON) = 0x40; // 1 MHz from the internal oscillator when it is used
        r(EECON1) &= 0xc8;
        r(PORTE) = 0;
        r(PORTA) &= 0x40;
        t0_ &= 0xff;
        pre0_ = still0_ = pre1_ = pre3_ = pre2_ = post2_ = 0;
        fast_ = {};
        tx_bits_ = rx_left_ = received_ = 0, tx_full_ = false, rx_high_ = true, break_ = false;
        adc_ = Off;
        spi_left_ = 0, step_ = Idle, slave_ = Quiet, scl_ = sda_ = sdo_ = true, sck_ = false;
        for (Ccp &c : ccp_)
            c = {};
        pwm_owned_ = 0;
        shutdown_ = false;
        unlock_ = 0;
        hold_.fill(0xff);
        dog_fed_ = now();
        compared_ = 0, next_compare_ = 0, hlvd_ready_ = 0;
        switched_ = now();
        irq_dirty_ = true;
        dirty_ = true;
        out_delay_ = 0;
        show();
    }
    // A reset from inside: the watchdog, the RESET instruction, the stack.
    void reset_inside() {
        clear();
        ready_ = now();
        if (stopped_)
            restart_clock();
    }

    // ------------------------------------------------------------ power-managed modes and the watchdog

    bool dog_on() const { return wdten_ || (r(WDTCON) & 1); }
    Time dog_time() const { return dog_ << wdtps_; }

    void sleep() {
        dog_fed_ = now();
        r(RCON) = (r(RCON) | 0x08) & ~0x04; // TO set, PD clear
        if (r(OSCCON) & 0x80) { // IDLEN: the clock goes on for the peripherals
            idle_ = true;
            return;
        }
        asleep_ = true;
        stopped_ = true;
        gen_++;
        use_ = None;
        listen();
        if (adc_ != Off && (r(ADCON2) & 7) % 4 != 3)
            adc_ = Off, r(ADCON0) &= ~2; // only its RC clock goes on in Sleep
        nap();
    }
    // While it sleeps only a few things go on, and each has its time.
    void nap() {
        Time next = dog_on() ? dog_fed_ + dog_time() : now() + kSec * 3600;
        if (ee_until_)
            next = std::min(next, ee_until_);
        if (adc_ != Off)
            next = std::min(next, adc_until_);
        if (comparing() || (r(HLVDCON) & 0x10))
            next = std::min(next, now() + 10 * kUs);
        schedule(std::max<Time>(next - now(), kNs), kNapBase + (++naps_ & 0xffff));
        if (dog_on() && now() - dog_fed_ >= dog_time()) {
            r(RCON) &= ~0x0c; // TO and PD clear
            wake(false);
            return;
        }
        slow();
        if (dirty_)
            show();
        if (wakes())
            wake(true);
    }
    void wake(bool by_interrupt) {
        (void)by_interrupt;
        if (idle_) {
            idle_ = false;
            return;
        }
        if (!asleep_)
            return;
        asleep_ = false;
        naps_++;
        dog_fed_ = now();
        restart_clock();
    }

    // ------------------------------------------------------------ one instruction cycle

    void cycle() {
        if (held_ || now() < ready_)
            return;
        out_delay_ = 3 * tq_ + port_;
        peripherals();
        if (asleep_ || idle_)
            return;
        if (busy_ > 0) {
            busy_--;
            if (dirty_)
                show();
            return;
        }
        if (stall_until_) { // a long write into the flash
            if (now() < stall_until_)
                return;
            stall_until_ = 0;
        }
        if (const int v = interrupt()) {
            enter(v);
            return;
        }
        if (!count_ && !low_voltage_ && voltage(VDD) - voltage(VSS) < 4.15)
            warn("supply", "the PIC18F4550 needs at least 4.2 V; the PIC18LF4550 runs from 2 V");
        at_ = pc_;
        if (at_ >= flash_.size() && !past_end_) {
            past_end_ = true;
            warn("past-end", "the program ran past the end of the flash");
        }
        if (stop_before(at_, count_)) // the debugger looks first; the next clock begins it again
            return;
        const std::uint16_t op = word(pc_);
        pc_ = (pc_ + 2) & 0x1fffff;
        count_++;
        busy_ = execute(op) - 1;
        if (stack_fault_) {
            stack_fault_ = false;
            reset_inside();
            busy_ = 0;
        }
        if (dirty_)
            show();
    }

    // ------------------------------------------------------------ interrupts

    // The vector of the interrupt to take now: 08h for high priority, 18h for low, or 0.
    int interrupt() const {
        const int i = r(INTCON), i2 = r(INTCON2), i3 = r(INTCON3);
        if (!(i & 0x80))
            return 0;
        const bool ipen = r(RCON) & 0x80;
        bool high = false, low = false;
        auto source = [&](bool on, bool priority) {
            if (on)
                (priority || !ipen ? high : low) = true;
        };
        source(i & 0x20 && i & 4, i2 & 4);
        source(i & 0x10 && i & 2, true);
        source(i & 8 && i & 1, i2 & 1);
        source(i3 & 8 && i3 & 1, i3 & 0x40);
        source(i3 & 0x10 && i3 & 2, i3 & 0x80);
        const int p1 = r(PIR1) & r(PIE1), p2 = r(PIR2) & r(PIE2);
        if (!ipen)
            return high || (i & 0x40 && (p1 | p2)) ? 0x08 : 0;
        if (high || p1 & r(IPR1) || p2 & r(IPR2))
            return 0x08;
        if (i & 0x40 && (low || p1 & ~r(IPR1) || p2 & ~r(IPR2)))
            return 0x18;
        return 0;
    }
    // Whether an enabled interrupt wakes the device, whatever GIE says.
    bool wakes() const {
        const int i = r(INTCON), i3 = r(INTCON3);
        return (i >> 3 & i & 7) || (i3 >> 3 & i3 & 3) || (r(PIR1) & r(PIE1)) || (r(PIR2) & r(PIE2));
    }
    void enter(int vector) {
        push(pc_);
        fast_ = {r(WREG), r(STATUS), r(BSR)};
        if (!(r(RCON) & 0x80) || vector == 0x08)
            r(INTCON) &= 0x7f;
        else
            r(INTCON) &= ~0x40;
        pc_ = static_cast<std::uint32_t>(vector);
        busy_ = 1; // with this one, two cycles before the first instruction of the handler
    }

    // ------------------------------------------------------------ the return stack

    void push(std::uint32_t a) {
        int sp = stkptr_ & 31;
        if (sp == 31) { // full: with STVREN clear nothing more goes on it
            stkptr_ |= 0x80;
            return;
        }
        stack_[++sp] = a & 0x1fffff;
        stkptr_ = static_cast<std::uint8_t>((stkptr_ & 0xc0) | sp);
        if (sp == 31) {
            stkptr_ |= 0x80;
            warn("stack", "the return stack is full: 31 calls and interrupts inside each other");
            if (stvren_)
                stack_reset();
        }
    }
    std::uint32_t pop() {
        int sp = stkptr_ & 31;
        if (sp == 0) {
            stkptr_ |= 0x40;
            warn("stack", "a return with nothing on the return stack");
            if (stvren_)
                stack_reset();
            return 0;
        }
        const std::uint32_t a = stack_[sp--];
        stkptr_ = static_cast<std::uint8_t>((stkptr_ & 0xc0) | sp);
        return a;
    }
    // With STVREN the device resets when the instruction ends.
    void stack_reset() {
        stkptr_ &= 0xc0;
        stack_fault_ = true;
    }

    // ------------------------------------------------------------ data memory

    // The address of the file register in a byte or bit instruction: the access bank or the bank in BSR.
    int file(unsigned op) const {
        const int f = static_cast<int>(op & 0xff);
        if (op & 0x100)
            return (r(BSR) & 15) << 8 | f;
        if (f >= 0x60)
            return 0xf00 | f;
        return xinst_ ? static_cast<int>((fsr(2) + static_cast<unsigned>(f)) & 0xfff) : f; // indexed with FSR2
    }
    static bool indirect(int a) {
        return (a >= PLUSW2 && a <= INDF2) || (a >= PLUSW1 && a <= INDF1) || (a >= PLUSW0 && a <= INDF0);
    }
    // Where an access through INDF, POSTINC, POSTDEC, PREINC or PLUSW goes, with what it does to the FSR. Once in
    // each instruction. -1: through an FSR to one of these again, which reads 0 and writes nothing.
    int resolve(int a) {
        if (!indirect(a))
            return a;
        const int n = a >= PLUSW0 ? 0 : a >= PLUSW1 ? 1 : 2;
        const int kind = a - (n == 0 ? PLUSW0 : n == 1 ? PLUSW1 : PLUSW2);
        std::uint32_t v = fsr(n), t = v;
        switch (kind) {
        case 0: t = v + static_cast<std::uint32_t>(static_cast<std::int8_t>(r(WREG))); break;
        case 1: t = ++v; break;
        case 2: t = v--; break;
        case 3: t = v++; break;
        default: break;
        }
        set_fsr(n, v & 0xfff);
        t &= 0xfff;
        return indirect(static_cast<int>(t)) ? -1 : static_cast<int>(t);
    }

    // Data memory and the SFRs as the instructions read them, which the watchpoints see.
    std::uint8_t load(int a) {
        const std::uint8_t v = load_unwatched(a);
        if (a >= 0)
            touching(0, std::uint64_t(a), 1, false, v);
        return v;
    }
    std::uint8_t load_unwatched(int a) {
        if (a < 0)
            return 0;
        if (a < 0x800)
            return ram_[static_cast<std::size_t>(a)];
        if (a < 0xf60)
            return 0;
        const int sp = stkptr_ & 31;
        switch (a) {
        case PORTA: case PORTB: case PORTC: case PORTD: case PORTE:
            return port_read(a - PORTA);
        case TMR0L:
            if (!(r(T0CON) & 0x40))
                r(TMR0H) = static_cast<std::uint8_t>(t0_ >> 8);
            return static_cast<std::uint8_t>(t0_);
        case TMR1L:
            if (r(T1CON) & 0x80)
                r(TMR1H) = static_cast<std::uint8_t>(t1_ >> 8);
            return static_cast<std::uint8_t>(t1_);
        case TMR1H:
            return r(T1CON) & 0x80 ? r(TMR1H) : static_cast<std::uint8_t>(t1_ >> 8);
        case TMR3L:
            if (r(T3CON) & 0x80)
                r(TMR3H) = static_cast<std::uint8_t>(t3_ >> 8);
            return static_cast<std::uint8_t>(t3_);
        case TMR3H:
            return r(T3CON) & 0x80 ? r(TMR3H) : static_cast<std::uint8_t>(t3_ >> 8);
        case PCL:
            r(PCLATH) = static_cast<std::uint8_t>(pc_ >> 8);
            r(PCLATU) = static_cast<std::uint8_t>(pc_ >> 16 & 0x1f);
            return static_cast<std::uint8_t>(pc_);
        case TOSL: return static_cast<std::uint8_t>(stack_[sp]);
        case TOSH: return static_cast<std::uint8_t>(stack_[sp] >> 8);
        case TOSU: return static_cast<std::uint8_t>(stack_[sp] >> 16 & 0x1f);
        case STKPTR: return stkptr_;
        case RCREG: return receive();
        case SSPBUF:
            r(SSPSTAT) &= ~1;
            return r(SSPBUF);
        case EECON2:
            return 0;
        case CMCON:
            compared_ = r(CMCON) & 0xc0;
            return r(CMCON);
        default:
            return r(a);
        }
    }

    void store(int a, std::uint8_t v) {
        if (a < 0)
            return;
        touching(0, std::uint64_t(a), 1, true, v);
        if (a < 0x800) {
            ram_[static_cast<std::size_t>(a)] = v;
            return;
        }
        if (a < 0xf60)
            return;
        const std::uint8_t was = r(a);
        const int sp = stkptr_ & 31;
        switch (a) {
        case PORTA: case PORTB: case PORTC: case PORTD:
            r(a - PORTA + LATA) = v & port_mask(a - PORTA);
            dirty_ = true;
            return;
        case PORTE:
            r(LATE) = v & 7;
            r(PORTE) = v & 0x80; // RDPU: the pull-ups of port D
            dirty_ = true;
            return;
        case LATA: case LATB: case LATC: case LATD: case LATE:
            r(a) = v & port_mask(a - LATA);
            dirty_ = true;
            return;
        case TRISA: case TRISB: case TRISC: case TRISD: case TRISE:
            r(a) = static_cast<std::uint8_t>(v & port_mask(a - TRISA));
            dirty_ = true;
            return;
        case TMR0L:
            t0_ = static_cast<std::uint16_t>(r(T0CON) & 0x40 ? (t0_ & 0xff00) | v : r(TMR0H) << 8 | v);
            still0_ = 2;
            pre0_ = 0;
            return;
        case TMR1L: case TMR1H: case TMR3L: case TMR3H: {
            const bool three = a == TMR3L || a == TMR3H, high = a == TMR1H || a == TMR3H;
            std::uint16_t &t = three ? t3_ : t1_;
            const bool rd16 = r(three ? T3CON : T1CON) & 0x80;
            if (high && rd16)
                r(a) = v;
            else if (high)
                t = static_cast<std::uint16_t>(v << 8 | (t & 0xff));
            else
                t = static_cast<std::uint16_t>(rd16 ? r(a + 1) << 8 | v : (t & 0xff00) | v);
            (three ? pre3_ : pre1_) = 0;
            return;
        }
        case T1CON:
            r(T1CON) = static_cast<std::uint8_t>((v & 0xbf) | (was & 0x40));
            if ((was ^ v) & 8) {
                dirty_ = true;
                if ((r(OSCCON) & 3) == 1)
                    choose_clock();
            }
            return;
        case T3CON:
            r(T3CON) = v;
            return;
        case TMR2: case T2CON:
            r(a) = a == T2CON ? v & 0x7f : v;
            pre2_ = post2_ = 0;
            return;
        case PCL:
            pc_ = static_cast<std::uint32_t>((r(PCLATU) & 0x1f) << 16 | r(PCLATH) << 8 | (v & 0xfe));
            jumped_ = true;
            return;
        case PCLATU: r(a) = v & 0x1f; return;
        case TOSL: stack_[sp] = (stack_[sp] & ~0xffu) | v; return;
        case TOSH: stack_[sp] = (stack_[sp] & ~0xff00u) | static_cast<unsigned>(v) << 8; return;
        case TOSU: stack_[sp] = (stack_[sp] & 0xffffu) | static_cast<unsigned>(v & 0x1f) << 16; return;
        case STKPTR:
            stkptr_ = static_cast<std::uint8_t>((stkptr_ & v & 0xc0) | (v & 31));
            return;
        case STATUS: r(a) = v & 0x1f; return;
        case BSR: case FSR0H: case FSR1H: case FSR2H: r(a) = v & 15; return;
        case TBLPTRU: r(a) = v & 0x3f; return;
        case INTCON2: r(a) = v & 0xf5; dirty_ = true; return;
        case INTCON3: r(a) = v & 0xdb; return;
        case PIR1: r(a) = static_cast<std::uint8_t>((v & ~(TXIF | RCIF)) | (was & (TXIF | RCIF))); return;
        case RCON: r(a) = static_cast<std::uint8_t>((v & 0x93) | (was & 0x0c)); return;
        case OSCCON:
            r(a) = static_cast<std::uint8_t>((v & 0xf3) | (was & 0x0c));
            if (failed_ && now() - last_osc_ < kMs)
                failed_ = false;
            choose_clock();
            return;
        case OSCTUNE: r(a) = v & 0x9f; return;
        case WDTCON: r(a) = v & 1; return;
        case HLVDCON:
            r(a) = static_cast<std::uint8_t>((v & 0x9f) | (was & 0x20));
            if (v & 0x10 && !(was & 0x10))
                hlvd_ready_ = now() + 20 * kUs, r(a) &= ~0x20;
            if (!(v & 0x10))
                r(a) &= ~0x20;
            return;
        case EECON1: memory_control(v); return;
        case EECON2:
            unlock_ = v == 0x55 ? 1 : v == 0xaa && unlock_ == 1 ? 2 : 0;
            return;
        case RCSTA: case TXSTA: case TXREG: case BAUDCON: case SPBRG: case SPBRGH:
            usart_write(a, v, was);
            return;
        case SSPBUF: case SSPCON1: case SSPCON2: case SSPSTAT:
            mssp_write(a, v, was);
            return;
        case CCP1CON: case CCP2CON: case ECCP1AS: case ECCP1DEL:
            ccp_write(a, v, was);
            return;
        case ADCON0: case ADCON1: case ADCON2:
            adc_write(a, v, was);
            return;
        case CMCON:
            r(a) = static_cast<std::uint8_t>((v & 0x3f) | (was & 0xc0));
            if ((v ^ was) & 0x37)
                compare();
            compared_ = r(a) & 0xc0;
            dirty_ = true;
            return;
        case CVRCON:
            r(a) = v;
            if (v & 0xc0 && !(was & 0x40) && v & 0x40)
                warn("not-simulated", "CVREF does not come out at RA2");
            return;
        case UCON:
            r(a) = v;
            if (v & 8)
                warn("not-simulated", "USB is not simulated");
            return;
        case SPPCON:
            r(a) = v;
            if (v & 1)
                warn("not-simulated", "the streaming parallel port is not simulated");
            return;
        case RCREG:
            return;
        default:
            r(a) = v;
            return;
        }
    }
    static unsigned port_mask(int port) {
        static constexpr std::uint8_t masks[5] = {0x7f, 0xff, 0xc7, 0xff, 0x07};
        return masks[port];
    }

    // ------------------------------------------------------------ instructions

    std::uint8_t &status() { return r(STATUS); }
    void flags(int which, int v) { status() = static_cast<std::uint8_t>((status() & ~which) | (v & which)); }
    static int zn(int v) { return (v & 0xff ? 0 : Z) | (v & 0x80 ? N : 0); }
    // a + b + carry, with all five flags.
    int add(int a, int b, int carry) {
        const int v = a + b + carry;
        sums_ = zn(v) | (v > 0xff ? C : 0) | ((a & 15) + (b & 15) + carry > 15 ? DC : 0) |
                ((a ^ v) & (b ^ v) & 0x80 ? OV : 0);
        return v & 0xff;
    }
    int subtract(int a, int b, int carry) { return add(a, ~b & 0xff, carry); } // a - b - !carry

    // The next word: the second word of an instruction.
    std::uint16_t second() {
        const std::uint16_t w = word(pc_);
        pc_ = (pc_ + 2) & 0x1fffff;
        return w;
    }
    // Skips the next instruction, and both words of one with two. Gives the cycles of the skipping instruction.
    int skip() {
        const bool two = pic18_two_words(word(pc_));
        pc_ = (pc_ + (two ? 4 : 2)) & 0x1fffff;
        return two ? 3 : 2;
    }
    int jump(std::uint32_t to) {
        pc_ = to & 0x1fffff;
        return 2;
    }

    // Executes an instruction; gives the cycles it takes.
    int execute(unsigned op) {
        jumped_ = false;
        int cycles = 1;
        switch (op >> 12) {
        case 0x0:
            cycles = control(op);
            break;
        case 0x1: case 0x2: case 0x3: case 0x4: case 0x5:
            cycles = byte_op(op);
            break;
        case 0x6:
            cycles = compare_op(op);
            break;
        case 0x7: case 0x8: case 0x9: case 0xa: case 0xb:
            cycles = bit_op(op);
            break;
        case 0xc: { // MOVFF: read in the first cycle, written in the second
            const int from = resolve(static_cast<int>(op & 0xfff));
            const std::uint8_t v = load(from);
            const int to = static_cast<int>(second() & 0xfff);
            if (to == PCL || to == TOSL || to == TOSH || to == TOSU)
                warn("movff", "MOVFF cannot write PCL, TOSU, TOSH or TOSL");
            out_delay_ += 4 * tq_;
            store(resolve(to), v);
            cycles = 2;
            break;
        }
        case 0xd: {
            const int n = static_cast<int>(op & 0x7ff) - (op & 0x400 ? 0x800 : 0);
            if (op & 0x800)
                push(pc_);
            cycles = jump(pc_ + static_cast<std::uint32_t>(2 * n));
            break;
        }
        case 0xe:
            cycles = long_op(op);
            break;
        default: // the second word of an instruction, alone: a NOP
            break;
        }
        if (jumped_ && cycles < 2)
            cycles = 2; // a write to PCL
        return cycles;
    }

    int control(unsigned op) {
        if (op >= 0x0800) { // literals
            const int k = static_cast<int>(op & 0xff), w = r(WREG);
            switch (op >> 8 & 15) {
            case 0x8: r(WREG) = static_cast<std::uint8_t>(subtract(k, w, 1)), flags(0x1f, sums_); break; // SUBLW
            case 0x9: r(WREG) = static_cast<std::uint8_t>(w | k), flags(Z | N, zn(w | k)); break;
            case 0xa: r(WREG) = static_cast<std::uint8_t>(w ^ k), flags(Z | N, zn(w ^ k)); break;
            case 0xb: r(WREG) = static_cast<std::uint8_t>(w & k), flags(Z | N, zn(w & k)); break;
            case 0xc: // RETLW
                r(WREG) = static_cast<std::uint8_t>(k);
                return jump(pop());
            case 0xd: product(w * k); break; // MULLW
            case 0xe: r(WREG) = static_cast<std::uint8_t>(k); break;
            case 0xf: r(WREG) = static_cast<std::uint8_t>(add(w, k, 0)), flags(0x1f, sums_); break;
            }
            return 1;
        }
        if (op >= 0x0400) { // DECF
            const int a = resolve(file(op));
            const int v = add(load(a), 0xff, 0);
            result(op, a, v, 0x1f);
            return 1;
        }
        if (op >= 0x0200) { // MULWF
            product(r(WREG) * load(resolve(file(op))));
            return 1;
        }
        if ((op & 0xff00) == 0x0100) {
            if (op & 0xf0)
                warn("opcode", "an instruction that does not exist");
            r(BSR) = op & 15; // MOVLB
            return 1;
        }
        switch (op) {
        case 0x0000: return 1;
        case 0x0003: sleep(); return 1;
        case 0x0004: // CLRWDT
            dog_fed_ = now();
            r(RCON) |= 0x0c;
            return 1;
        case 0x0005: push(pc_); return 1; // PUSH
        case 0x0006: pop(); return 1;     // POP
        case 0x0007: {                    // DAW
            int w = r(WREG);
            const int st = status();
            if ((w & 15) > 9 || st & DC)
                w += 6;
            if ((w >> 4 & 31) > 9 || st & C)
                w += 0x60;
            r(WREG) = static_cast<std::uint8_t>(w);
            flags(C, st & C || w > 0xff ? C : 0);
            return 1;
        }
        case 0x0008: case 0x0009: case 0x000a: case 0x000b: table_read(op & 3); return 2;
        case 0x000c: case 0x000d: case 0x000e: case 0x000f: table_write(op & 3); return 2;
        case 0x0010: case 0x0011: { // RETFIE
            const int i = r(INTCON);
            r(INTCON) = static_cast<std::uint8_t>(!(r(RCON) & 0x80) || !(i & 0x80) ? i | 0x80 : i | 0x40);
            if (op & 1)
                restore_fast();
            return jump(pop());
        }
        case 0x0012: case 0x0013: // RETURN
            if (op & 1)
                restore_fast();
            return jump(pop());
        case 0x0014: // CALLW
            if (!xinst_)
                break;
            push(pc_);
            r(PCL) = r(WREG);
            return jump(static_cast<std::uint32_t>((r(PCLATU) & 0x1f) << 16 | r(PCLATH) << 8 | r(WREG)));
        case 0x00ff: // RESET
            r(RCON) &= ~0x10;
            reset_inside();
            busy_ = 0;
            return 1;
        }
        warn("opcode", "an instruction that does not exist");
        return 1;
    }
    void product(int v) {
        r(PRODL) = static_cast<std::uint8_t>(v);
        r(PRODH) = static_cast<std::uint8_t>(v >> 8);
    }
    void restore_fast() {
        r(WREG) = fast_[0];
        r(STATUS) = fast_[1];
        r(BSR) = fast_[2];
    }
    // Writes the result to W or to the file, then sets the flags. An instruction that sets flags does not write
    // its result into STATUS: only the flags change (section 5.3.4 of the PIC18F4550 datasheet).
    void result(unsigned op, int a, int v, int which) {
        if (op & 0x200) {
            if (!which || a != STATUS)
                store(a, static_cast<std::uint8_t>(v));
        } else
            r(WREG) = static_cast<std::uint8_t>(v);
        if (which)
            flags(which, sums_);
    }

    int byte_op(unsigned op) {
        const int a = resolve(file(op)), v = load(a), w = r(WREG), c = status() & C;
        int out = 0, which = Z | N;
        switch ((op >> 12) << 2 | (op >> 10 & 3)) {
        case 0x4: out = v | w; break;                                       // IORWF
        case 0x5: out = v & w; break;                                       // ANDWF
        case 0x6: out = v ^ w; break;                                       // XORWF
        case 0x7: out = ~v & 0xff; break;                                   // COMF
        case 0x8: out = add(v, w, c), which = 0x1f; break;                  // ADDWFC
        case 0x9: out = add(v, w, 0), which = 0x1f; break;                  // ADDWF
        case 0xa: out = add(v, 1, 0), which = 0x1f; break;                  // INCF
        case 0xb: out = (v - 1) & 0xff, which = 0; break;                   // DECFSZ
        case 0xc: out = v >> 1 | c << 7, which = Z | N | C; break;          // RRCF
        case 0xd: out = (v << 1 | c) & 0xff, which = Z | N | C; break;      // RLCF
        case 0xe: out = (v << 4 | v >> 4) & 0xff, which = 0; break;         // SWAPF
        case 0xf: out = (v + 1) & 0xff, which = 0; break;                   // INCFSZ
        case 0x10: out = (v >> 1 | v << 7) & 0xff; break;                   // RRNCF
        case 0x11: out = (v << 1 | v >> 7) & 0xff; break;                   // RLNCF
        case 0x12: out = (v + 1) & 0xff, which = 0; break;                  // INFSNZ
        case 0x13: out = (v - 1) & 0xff, which = 0; break;                  // DCFSNZ
        case 0x14: out = v; break;                                          // MOVF
        case 0x15: out = subtract(w, v, c), which = 0x1f; break;            // SUBFWB
        case 0x16: out = subtract(v, w, c), which = 0x1f; break;            // SUBWFB
        case 0x17: out = subtract(v, w, 1), which = 0x1f; break;            // SUBWF
        }
        if (which == (Z | N))
            sums_ = zn(out);
        else if (which == (Z | N | C))
            sums_ = zn(out) | ((op >> 10 & 3) == 0 ? v & 1 : v >> 7 & 1);
        result(op, a, out, which);
        const int kind = (op >> 12) << 2 | (op >> 10 & 3);
        if (((kind == 0xb || kind == 0xf) && !out) || ((kind == 0x12 || kind == 0x13) && out))
            return skip();
        return 1;
    }

    int compare_op(unsigned op) {
        const int kind = op >> 9 & 7, a = resolve(file(op));
        switch (kind) {
        case 0: case 1: case 2: case 3: { // CPFSLT, CPFSEQ, CPFSGT, TSTFSZ
            const int v = load(a), w = r(WREG);
            const bool yes = kind == 0 ? v < w : kind == 1 ? v == w : kind == 2 ? v > w : v == 0;
            return yes ? skip() : 1;
        }
        case 4: store(a, 0xff); return 1;                       // SETF
        case 5: // CLRF; of STATUS it only sets Z
            if (a != STATUS)
                store(a, 0);
            flags(Z, Z);
            return 1;
        case 6: {                                               // NEGF
            const int v = subtract(0, load(a), 1);
            if (a != STATUS)
                store(a, static_cast<std::uint8_t>(v));
            flags(0x1f, sums_);
            return 1;
        }
        default: store(a, r(WREG)); return 1;                   // MOVWF
        }
    }

    int bit_op(unsigned op) {
        const int a = resolve(file(op)), b = 1 << (op >> 9 & 7);
        switch (op >> 12) {
        case 0x7: store(a, static_cast<std::uint8_t>(load(a) ^ b)); return 1; // BTG
        case 0x8: store(a, static_cast<std::uint8_t>(load(a) | b)); return 1; // BSF
        case 0x9: store(a, static_cast<std::uint8_t>(load(a) & ~b)); return 1; // BCF
        case 0xa: return load(a) & b ? skip() : 1;                            // BTFSS
        default: return load(a) & b ? 1 : skip();                             // BTFSC
        }
    }

    int long_op(unsigned op) {
        const int k = static_cast<int>(op & 0xff);
        switch (op >> 8 & 15) {
        case 0x0: case 0x1: case 0x2: case 0x3: case 0x4: case 0x5: case 0x6: case 0x7: {
            static constexpr int bits[4] = {Z, C, OV, N};
            const bool set = status() & bits[op >> 9 & 3], want = !(op & 0x100);
            if (set != want)
                return 1;
            return jump(pc_ + static_cast<std::uint32_t>(2 * static_cast<std::int8_t>(k)));
        }
        case 0xc: case 0xd: { // CALL
            const std::uint32_t to = static_cast<std::uint32_t>((second() & 0xfff) << 8 | k) << 1;
            push(pc_);
            if (op & 0x100)
                fast_ = {r(WREG), r(STATUS), r(BSR)};
            return jump(to);
        }
        case 0xe:
            if (!(op & 0xc0)) { // LFSR
                set_fsr(static_cast<int>(op >> 4 & 3), static_cast<std::uint32_t>((op & 15) << 8 | (second() & 0xff)));
                return 2;
            }
            break;
        case 0xf: // GOTO
            return jump(static_cast<std::uint32_t>((second() & 0xfff) << 8 | k) << 1);
        case 0x8: case 0x9: // ADDFSR, SUBFSR, ADDULNK, SUBULNK
            if (!xinst_)
                break;
            {
                const int n = op >> 6 & 3, d = static_cast<int>(op & 0x3f);
                const std::uint32_t v = fsr(n == 3 ? 2 : n);
                set_fsr(n == 3 ? 2 : n, (op & 0x100 ? v - static_cast<std::uint32_t>(d) : v + static_cast<std::uint32_t>(d)) & 0xfff);
                if (n == 3) // and return
                    return jump(pop());
                return 1;
            }
        case 0xa: // PUSHL
            if (!xinst_)
                break;
            store(static_cast<int>(fsr(2)), static_cast<std::uint8_t>(k));
            set_fsr(2, (fsr(2) - 1) & 0xfff);
            return 1;
        case 0xb: { // MOVSF, MOVSS
            if (!xinst_)
                break;
            const std::uint8_t v = load(resolve(static_cast<int>((fsr(2) + (op & 0x7f)) & 0xfff)));
            const unsigned w2 = second();
            out_delay_ += 4 * tq_;
            store(resolve(op & 0x80 ? static_cast<int>((fsr(2) + (w2 & 0x7f)) & 0xfff) : static_cast<int>(w2 & 0xfff)), v);
            return 2;
        }
        default:
            break;
        }
        warn("opcode", "an instruction that does not exist");
        return 1;
    }

    // ------------------------------------------------------------ program memory, EEPROM and the configuration

    // 0: TBLxT*, 1: *+, 2: *-, 3: +*
    void table_step(int mode, bool before) {
        const std::uint32_t p = tblptr();
        if (before && mode == 3)
            set_tblptr((p + 1) & 0x3fffff);
        else if (!before && mode == 1)
            set_tblptr((p + 1) & 0x3fffff);
        else if (!before && mode == 2)
            set_tblptr((p - 1) & 0x3fffff);
    }
    std::uint8_t program_byte(std::uint32_t a) const {
        if (a < flash_.size())
            return flash_[a];
        if (a >= 0x200000 && a < 0x200008)
            return id_[a - 0x200000];
        if (a >= 0x300000 && a < 0x30000e)
            return config_[a - 0x300000];
        if (a == 0x3ffffe)
            return 0x00; // DEVID1: device 4550, revision 0
        if (a == 0x3fffff)
            return 0x12;
        return 0;
    }
    void table_read(int mode) {
        table_step(mode, true);
        r(TABLAT) = program_byte(tblptr());
        table_step(mode, false);
    }
    // Into the 32 holding registers; EECON1 writes them into the flash.
    void table_write(int mode) {
        table_step(mode, true);
        hold_[tblptr() & 31] = r(TABLAT);
        table_step(mode, false);
    }

    void memory_control(std::uint8_t v) {
        const std::uint8_t was = r(EECON1);
        r(EECON1) = static_cast<std::uint8_t>((v & 0xd4) | (was & 0x0b));
        if (!(v & 8))
            r(EECON1) &= ~8; // WRERR is cleared by software
        if (v & 1 && !(v & 0xc0)) // RD of the EEPROM
            r(EEDATA) = eeprom_[r(EEADR)];
        if (v & 2 && !(was & 2))
            memory_write();
        unlock_ = 0;
    }
    void memory_write() {
        const std::uint8_t c = r(EECON1);
        if (unlock_ != 2 || !(c & 4)) {
            warn("eeprom-sequence", "a write without WREN, or without 55h and AAh in EECON2 right before it");
            return;
        }
        if (c & 0x40) {
            warn("not-simulated", "writes to the configuration are not simulated");
            return;
        }
        if (!(c & 0x80)) { // the EEPROM: the CPU goes on
            eeprom_[r(EEADR)] = r(EEDATA);
            r(EECON1) |= 2;
            ee_until_ = now() + Delay{3e6, 4e6, 5e6}.at(corner());
            return;
        }
        // The flash: the CPU stops for the write. FREE erases 64 bytes; else the 32 holding registers are written.
        const std::uint32_t p = tblptr();
        if (p < flash_.size()) {
            if (c & 0x10) {
                std::fill_n(flash_.begin() + (p & ~63u), 64, 0xff);
            } else {
                for (std::uint32_t i = 0; i < 32; i++)
                    flash_[(p & ~31u) + i] &= hold_[i]; // a write only clears bits
                hold_.fill(0xff);
            }
        }
        stall_until_ = now() + Delay{1.5e6, 2e6, 2.8e6}.at(corner());
    }

    // ------------------------------------------------------------ what goes on in every cycle

    void slow() { // also in Sleep
        if (ee_until_ && now() >= ee_until_) {
            ee_until_ = 0;
            r(EECON1) &= ~2;
            r(PIR2) |= EEIF;
        }
        if (adc_ != Off && now() >= adc_until_)
            adc_step();
        if (now() >= next_compare_) {
            next_compare_ = now() + kUs;
            if (comparing())
                compare();
            if (r(HLVDCON) & 0x10)
                hlvd();
        }
    }

    void peripherals() {
        slow();
        if (dog_on() && now() - dog_fed_ >= dog_time()) {
            if (asleep_ || idle_) {
                r(RCON) &= ~0x0c;
                dog_fed_ = now();
                wake(false);
            } else {
                r(RCON) = (r(RCON) & ~0x08) | 0x04; // TO clear, PD set
                reset_inside();
                return;
            }
        }
        const int t0 = r(T0CON);
        if (still0_)
            still0_--;
        else if (t0 & 0x80 && !(t0 & 0x20))
            count0();
        if ((r(T1CON) & 3) == 1)
            count13(false);
        if ((r(T3CON) & 3) == 1)
            count13(true);
        if (r(T2CON) & 4)
            count2();
        if (r(RCSTA) & 0x80)
            usart();
        if (shutdown_ || r(ECCP1AS) & 0x70)
            watch_shutdown();
        if ((before_ >> RB0 >> 4 ^ rb_) & r(TRISB) >> 4 & 15) // goes on until somebody reads the port
            r(INTCON) |= 1;
    }

    void count0() {
        const int t = r(T0CON);
        if (!(t & 8)) {
            pre0_ = (pre0_ + 1) & ((2 << (t & 7)) - 1);
            if (pre0_)
                return;
        }
        if (t & 0x40) {
            const auto low = static_cast<std::uint8_t>(t0_ + 1);
            t0_ = static_cast<std::uint16_t>((t0_ & 0xff00) | low);
            if (!low)
                r(INTCON) |= 4;
        } else if (++t0_ == 0) {
            r(INTCON) |= 4;
        }
    }

    // Timer1 or Timer3, by one count of its clock.
    void count13(bool three) {
        const int con = r(three ? T3CON : T1CON);
        int &pre = three ? pre3_ : pre1_;
        pre = (pre + 1) & ((1 << (con >> 4 & 3)) - 1);
        if (pre)
            return;
        std::uint16_t &t = three ? t3_ : t1_;
        if (std::exchange(three ? reset3_ : reset1_, false))
            t = 0;
        else if (++t == 0)
            r(three ? PIR2 : PIR1) |= static_cast<std::uint8_t>(three ? int(TMR3IF) : int(TMR1IF));
        for (int i = 0; i < 2; i++)
            if (ccp_timer(i) == (three ? 3 : 1))
                compare_match(i, t);
    }
    // Which timer a CCP uses for capture and compare: 1 or 3.
    int ccp_timer(int i) const {
        const int t = r(T3CON);
        if (t & 0x40)
            return 3;
        return t & 8 && i == 1 ? 3 : 1;
    }

    int divide2() const { return r(T2CON) & 2 ? 16 : r(T2CON) & 1 ? 4 : 1; }
    void count2() {
        if (++pre2_ < divide2())
            return;
        pre2_ = 0;
        if (r(TMR2) != r(PR2)) {
            r(TMR2)++;
            return;
        }
        r(TMR2) = 0;
        if ((r(SSPCON1) & 0x2f) == 0x23 && spi_left_)
            spi_half();
        pwm_period();
        if (post2_++ >= (r(T2CON) >> 3 & 15)) {
            post2_ = 0;
            r(PIR1) |= TMR2IF;
        }
    }

    // ------------------------------------------------------------ capture, compare and PWM

    struct Ccp {
        int edges = 0;      // counted for a capture
        bool level = false; // of the pin in a compare mode
    };
    int ccp_con(int i) const { return r(i ? CCP2CON : CCP1CON); }
    int ccp_pin(int i) const { return i ? (ccp2mx_ ? RC1 : RB0 + 3) : RC2; }
    bool pwm(int i) const { return (ccp_con(i) & 12) == 12; }

    void ccp_write(int a, std::uint8_t v, std::uint8_t was) {
        switch (a) {
        case CCP1CON: case CCP2CON: {
            const int i = a == CCP2CON;
            r(a) = i ? v & 0x3f : v;
            if ((v ^ was) & 15) {
                ccp_[i].edges = 0;
                const int mode = v & 15;
                if (mode == 8 || mode == 9) // a compare mode starts with the other level
                    ccp_[i].level = mode == 9;
                else if (mode == 2)
                    ccp_[i].level = false;
                if (!pwm(i))
                    pwm_owned_ &= i ? ~(1ull << ccp_pin(1)) : ~(1ull << RC2 | 1ull << (RD0 + 5) | 1ull << (RD0 + 6) | 1ull << (RD0 + 7));
            }
            if (!i && (v ^ was) & 0xc0) // another output mode of the ECCP
                pwm_owned_ &= ~(1ull << RC2 | 1ull << (RD0 + 5) | 1ull << (RD0 + 6) | 1ull << (RD0 + 7));
            dirty_ = true;
            return;
        }
        case ECCP1AS:
            r(a) = v;
            if (v & 0x80 && !(was & 0x80))
                shut_down();
            return;
        default:
            r(a) = v;
            return;
        }
    }

    void compare_match(int i, std::uint16_t t) {
        const int mode = ccp_con(i) & 15, low = i ? CCPR2L : CCPR1L;
        if (mode != 2 && (mode < 8 || mode > 11))
            return;
        if (t != (r(low + 1) << 8 | r(low)))
            return;
        r(i ? PIR2 : PIR1) |= static_cast<std::uint8_t>(i ? int(CCP2IF) : int(CCP1IF));
        if (mode == 2)
            ccp_[i].level = !ccp_[i].level, dirty_ = true;
        else if (mode == 8 || mode == 9)
            ccp_[i].level = mode == 8, dirty_ = true;
        else if (mode == 11) { // the special event: the timer starts again; CCP2 also starts the A/D converter
            (ccp_timer(i) == 3 ? reset3_ : reset1_) = true;
            if (i && r(ADCON0) & 1 && !(r(ADCON0) & 2)) {
                r(ADCON0) |= 2;
                adc_start();
            }
        }
    }
    void capture(int i, bool rising) {
        const int mode = ccp_con(i) & 15;
        if (mode < 4 || mode > 7 || rising != (mode > 4))
            return;
        if (++ccp_[i].edges < (mode == 6 ? 4 : mode == 7 ? 16 : 1))
            return;
        ccp_[i].edges = 0;
        const std::uint16_t t = ccp_timer(i) == 3 ? t3_ : t1_;
        const int low = i ? CCPR2L : CCPR1L;
        r(low) = static_cast<std::uint8_t>(t);
        r(low + 1) = static_cast<std::uint8_t>(t >> 8);
        r(i ? PIR2 : PIR1) |= static_cast<std::uint8_t>(i ? int(CCP2IF) : int(CCP1IF));
    }

    // A new period of Timer2: the PWM outputs get their levels and edges for all of it.
    void pwm_period() {
        const Time q = tq_ * divide2(), length = 4 * q * (r(PR2) + 1);
        for (int i = 0; i < 2; i++) {
            if (!pwm(i))
                continue;
            const int low = i ? CCPR2L : CCPR1L;
            r(low + 1) = r(low);
            const int duty = r(low) << 2 | (ccp_con(i) >> 4 & 3);
            const Time on = duty * q;
            if (i) {
                single(ccp_pin(1), true, on, length);
                continue;
            }
            const int a = r(ECCP1AS);
            if (a & 0x80 && r(ECCP1DEL) & 0x80 && !shutdown_)
                r(ECCP1AS) &= 0x7f; // it starts again by itself
            if (r(ECCP1AS) & 0x80) {
                shut_down();
                continue;
            }
            const int m = ccp_con(0) & 3, outputs = ccp_con(0) >> 6;
            const bool ac = !(m & 2), bd = !(m & 1); // the active levels
            const int pa = RC2, pb = RD0 + 5, pc = RD0 + 6, pd = RD0 + 7;
            switch (outputs) {
            case 0: single(pa, ac, on, length); break;
            case 1: // forward: P1A on, P1D modulated
                steady(pa, ac), steady(pb, !bd), steady(pc, !ac), single(pd, bd, on, length);
                break;
            case 3: // reverse: P1C on, P1B modulated
                steady(pa, !ac), steady(pd, !bd), steady(pc, ac), single(pb, bd, on, length);
                break;
            default: { // half bridge, with the dead band before each output becomes active
                const Time dead = (r(ECCP1DEL) & 0x7f) * tq_;
                if (on > dead && on > 0)
                    edges_of(pa, !ac, dead, ac, on < length ? on : -1, !ac);
                else
                    steady(pa, !ac);
                if (on < length)
                    edges_of(pb, !bd, on + dead < length ? on + dead : -1, bd, -1, bd);
                else
                    steady(pb, !bd);
            }
            }
        }
    }
    // One output: active for `on` of the period.
    void single(int pin, bool active, Time on, Time length) {
        if (on <= 0)
            steady(pin, !active);
        else if (on >= length)
            steady(pin, active);
        else
            edges_of(pin, active, -1, active, on, !active);
    }
    void steady(int pin, bool v) { edges_of(pin, v, -1, v, -1, v); }
    // A level now, another from `t1` on and a third from `t2` on (-1: no change). Only where TRIS lets the pin out.
    void edges_of(int pin, bool now_level, Time t1, bool second, Time t2, bool third) {
        const int port = pin >= RD0 ? 3 : pin >= RC0 ? 2 : 1, b = pin >= RD0 ? pin - RD0 : pin == RC1 ? 1 : pin == RC2 ? 2 : pin - RB0;
        if (r(TRISA + port) >> b & 1) {
            pwm_owned_ &= ~(1ull << pin);
            return;
        }
        pwm_owned_ |= 1ull << pin;
        auto put = [&](bool v, Time at) {
            drive(pin, v ? Level::High : Level::Low, port_ + at, Strength::Strong, DelayMode::Transport);
            shown_[pin] = v ? High : Low;
        };
        put(now_level, 0);
        if (t1 >= 0)
            put(second, t1);
        if (t2 >= 0)
            put(third, t2);
    }
    // Auto-shutdown of the ECCP: its outputs take the levels of PSSAC and PSSBD.
    void shut_down() {
        r(ECCP1AS) |= 0x80;
        const int a = r(ECCP1AS), outputs = ccp_con(0) >> 6;
        if (!pwm(0))
            return;
        auto put = [&](int pin, int how) {
            if (how & 2) {
                pwm_owned_ |= 1ull << pin;
                if (shown_[pin] != Open)
                    shown_[pin] = Open, drive(pin, Level::Z, port_, Strength::Strong, DelayMode::Transport);
            } else {
                steady(pin, how & 1);
            }
        };
        put(RC2, a >> 2 & 3);
        if (outputs) {
            put(RD0 + 5, a & 3);
            put(RD0 + 6, a >> 2 & 3);
            put(RD0 + 7, a & 3);
        }
    }
    void watch_shutdown() {
        const int s = r(ECCP1AS) >> 4 & 7, cm = r(CMCON);
        const bool c1 = s & 1 && cm & 0x40, c2 = s & 2 && cm & 0x80, flt = s & 4 && !(before_ >> RB0 & 1);
        shutdown_ = c1 || c2 || flt;
        if (shutdown_ && !(r(ECCP1AS) & 0x80))
            shut_down();
    }

    // ------------------------------------------------------------ the A/D converter

    enum Adc { Off, Acquire, Convert };

    void adc_write(int a, std::uint8_t v, std::uint8_t was) {
        if (a == ADCON0) {
            r(a) = v & 0x3f;
            if ((v ^ was) & 0x3d)
                settle();
            if (v & 1 && v & 2 && !(was & 2))
                adc_start();
            if (!(v & 1) || !(v & 2))
                adc_ = Off;
            if (!(v & 1))
                r(a) &= ~2;
            return;
        }
        r(a) = a == ADCON1 ? v & 0x3f : v & 0xbf;
        dirty_ = true;
    }
    Time tad() const {
        static constexpr int clocks[8] = {2, 8, 32, 0, 4, 16, 64, 0};
        const int c = clocks[r(ADCON2) & 7];
        return c ? c * tq_ : frc_;
    }
    void adc_start() {
        const Time t = tad();
        if ((r(ADCON2) & 7) % 4 != 3)
            require(t, ns(low_voltage_ ? 1400 : 800), "adc-clock", "the clock of the A/D converter is faster than it allows (TAD)");
        static constexpr int acquire[8] = {0, 2, 4, 6, 8, 12, 16, 20};
        adc_ = Acquire;
        adc_until_ = now() + acquire[r(ADCON2) >> 3 & 7] * t;
        if (adc_until_ == now())
            adc_step();
    }
    void adc_step() {
        if (adc_ == Acquire) {
            sample();
            adc_ = Convert;
            adc_until_ = now() + 11 * tad();
            return;
        }
        adc_ = Off;
        const int v = r(ADCON2) & 0x80 ? result_ : result_ << 6;
        r(ADRESH) = static_cast<std::uint8_t>(v >> 8);
        r(ADRESL) = static_cast<std::uint8_t>(v);
        r(ADCON0) &= ~2;
        r(PIR1) |= ADIF;
        settle();
    }
    void settle() { // the capacitor starts to take the voltage of another pin
        switched_ = now();
        from_ = held_volts_;
    }
    void sample() {
        const int channel = r(ADCON0) >> 2 & 15;
        const double pin = channel < 13 ? voltage(kAnalogPin[channel]) : 0;
        if (std::isnan(pin)) {
            result_ = static_cast<int>(random() & 1023);
            return;
        }
        const double waited = static_cast<double>(now() - switched_) * 1e-12;
        if (waited < 1.4e-6 && std::abs(pin - from_) > 0.01)
            warn("acquisition", "the A/D converter was started before its capacitor had the voltage of the pin",
                 now() - switched_, ns(1400));
        held_volts_ = pin + (from_ - pin) * std::exp(-waited / 0.2e-6); // 25 pF through about 8k
        const int c = r(ADCON1);
        const double low = c & 0x20 ? voltage(2) : voltage(VSS);
        const double high = c & 0x10 ? voltage(3) : voltage(VDD);
        const double part = (held_volts_ - low) / std::max(high - low, 1e-3);
        result_ = static_cast<int>(std::clamp(std::floor(part * 1024), 0.0, 1023.0));
    }

    // Pins that are analog inputs, by ADCON1 and the comparators: their digital inputs read 0.
    std::uint64_t analog_pins() const {
        const int n = r(ADCON1) & 15, count = n <= 2 ? 13 : 15 - n;
        std::uint64_t m = 0;
        for (int i = 0; i < count; i++)
            m |= 1ull << kAnalogPin[i];
        static constexpr std::uint8_t by_mode[8] = {15, 9, 15, 15, 11, 11, 15, 0};
        return m | by_mode[r(CMCON) & 7];
    }

    // ------------------------------------------------------------ comparators and the voltage detector

    bool comparing() const { return (r(CMCON) & 7) % 7 != 0; }
    void compare() {
        const int cm = r(CMCON), mode = cm & 7;
        bool one = false, two = false;
        if (mode % 7 != 0) {
            auto pin = [&](int i) { return voltage(i); };
            double plus1 = pin(3), minus1 = pin(0), plus2 = pin(2), minus2 = pin(1);
            if (mode == 4 || mode == 5) {
                plus2 = plus1;
            } else if (mode == 6) {
                const int set = r(CVRCON);
                const double base = set & 0x10 ? pin(2) : voltage(VSS), top = set & 0x10 ? pin(3) : voltage(VDD);
                const double span = top - base;
                const double ref = set & 0x80 ? base + span * (set & 0x20 ? (set & 15) / 24.0 : 0.25 + (set & 15) / 32.0) : base;
                plus1 = plus2 = ref;
                if (cm & 8)
                    minus1 = pin(3), minus2 = pin(2);
            }
            one = (plus1 > minus1) != bool(cm & 0x10);
            two = mode != 1 && (plus2 > minus2) != bool(cm & 0x20);
        }
        const auto out = static_cast<std::uint8_t>(one << 6 | two << 7);
        if (out == (cm & 0xc0))
            return;
        r(CMCON) = static_cast<std::uint8_t>((cm & 0x3f) | out);
        dirty_ = true;
        if (out != compared_)
            r(PIR2) |= CMIF;
    }
    void hlvd() {
        if (now() < hlvd_ready_)
            return;
        int c = r(HLVDCON) | 0x20; // IRVST: the reference is stable
        r(HLVDCON) = static_cast<std::uint8_t>(c);
        static constexpr double trips[15] = {2.17, 2.23, 2.36, 2.44, 2.60, 2.79, 2.89, 3.12,
                                             3.39, 3.55, 3.71, 3.90, 4.11, 4.33, 4.59};
        const int level = c & 15;
        const double v = level == 15 ? voltage(5) - voltage(VSS) : voltage(VDD) - voltage(VSS);
        const double trip = level == 15 ? 1.20 : trips[level];
        if (c & 0x80 ? v >= trip : v <= trip)
            r(PIR2) |= HLVDIF;
    }

    // ------------------------------------------------------------ EUSART

    int bit_cycles() const {
        const int b = r(BAUDCON), n = b & 8 ? r(SPBRGH) << 8 | r(SPBRG) : r(SPBRG);
        const bool high = r(TXSTA) & 4, sixteen = b & 8;
        return (high && sixteen ? 1 : high || sixteen ? 4 : 16) * (n + 1);
    }
    void usart_write(int a, std::uint8_t v, std::uint8_t was) {
        switch (a) {
        case RCSTA:
            r(a) = static_cast<std::uint8_t>((v & 0xf8) | (was & 7));
            if (!(v & 0x10))
                r(a) &= ~2, rx_left_ = 0;
            if (!(v & 0x80))
                received_ = 0, r(PIR1) &= ~RCIF;
            if (v & 0x80 && r(TXSTA) & 0x10)
                warn("not-simulated", "the synchronous modes of the EUSART are not simulated");
            break;
        case TXSTA:
            r(a) = static_cast<std::uint8_t>((v & ~2) | (was & 2));
            if (v & 0x20 && !(was & 0x20) && !tx_full_)
                r(PIR1) |= TXIF;
            if (!(v & 0x20)) {
                tx_bits_ = 0, tx_full_ = false;
                r(PIR1) &= ~TXIF;
                r(TXSTA) |= 2;
            }
            if (v & 0x10 && r(RCSTA) & 0x80)
                warn("not-simulated", "the synchronous modes of the EUSART are not simulated");
            break;
        case TXREG:
            r(a) = v;
            tx_full_ = true;
            r(PIR1) &= ~TXIF;
            return;
        case BAUDCON:
            r(a) = static_cast<std::uint8_t>((v & 0xba) | (was & 0x40));
            if (v & 1)
                warn("not-simulated", "the auto-baud detection of the EUSART is not simulated");
            break;
        default:
            r(a) = v;
            return;
        }
        dirty_ = true;
    }
    void usart() {
        if (r(TXSTA) & 0x10)
            return;
        if (r(TXSTA) & 0x20) {
            if (tx_bits_ && --tx_wait_ <= 0) {
                tx_shift_ >>= 1;
                tx_wait_ = bit_cycles();
                if (--tx_bits_ == 0 && break_)
                    break_ = false, r(TXSTA) &= ~8; // SENDB ends with the break
                dirty_ = true;
            }
            if (!tx_bits_) {
                if (tx_full_) {
                    const bool nine = r(TXSTA) & 0x40;
                    if (r(TXSTA) & 8) { // a break: a start bit and twelve zeros
                        tx_shift_ = 1u << 13;
                        tx_bits_ = 14;
                        break_ = true;
                    } else {
                        tx_shift_ = (nine ? 0x400 | (r(TXSTA) & 1) << 9 : 0x200) | r(TXREG) << 1;
                        tx_bits_ = nine ? 11 : 10;
                    }
                    tx_wait_ = bit_cycles();
                    tx_full_ = false;
                    r(PIR1) |= TXIF;
                    r(TXSTA) &= ~2;
                    dirty_ = true;
                } else if (!(r(TXSTA) & 2)) {
                    r(TXSTA) |= 2;
                }
            }
        }
        if (!(r(RCSTA) & 0x10))
            return;
        const bool line = bit(RC7) != bool(r(BAUDCON) & 0x20), nine = r(RCSTA) & 0x40;
        if (!rx_left_) {
            if (!line && rx_high_) {
                rx_left_ = nine ? 11 : 10;
                rx_wait_ = bit_cycles() / 2;
                rx_shift_ = 0;
                r(BAUDCON) &= ~0x40; // RCIDL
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
            r(BAUDCON) |= 0x40;
            return;
        }
        if (at > 0)
            rx_shift_ |= unsigned(line) << (at - 1);
        if (--rx_left_)
            return;
        rx_high_ = line;
        r(BAUDCON) |= 0x40;
        const bool ninth = nine && rx_shift_ >> 8 & 1;
        if (r(RCSTA) & 8 && nine && !ninth)
            return; // waits for an address
        if (r(RCSTA) & 2)
            return;
        if (received_ == 2) {
            r(RCSTA) |= 2;
            return;
        }
        fifo_[received_] = static_cast<std::uint8_t>(rx_shift_);
        flags_[received_] = static_cast<std::uint8_t>((line ? 0 : 4) | ninth);
        if (!received_)
            r(RCSTA) = static_cast<std::uint8_t>((r(RCSTA) & ~5) | flags_[0]);
        received_++;
        r(PIR1) |= RCIF;
    }
    std::uint8_t receive() {
        const std::uint8_t v = fifo_[0];
        if (received_ && --received_) {
            fifo_[0] = fifo_[1];
            flags_[0] = flags_[1];
            r(RCSTA) = static_cast<std::uint8_t>((r(RCSTA) & ~5) | flags_[0]);
        }
        if (!received_)
            r(PIR1) &= ~RCIF;
        return v;
    }

    // ------------------------------------------------------------ MSSP: SPI and I2C

    static constexpr int SDI = RB0, SCK = RB0 + 1, SDO = RC7, SS = 5;
    bool spi_slave() const { return (r(SSPCON1) & 0x2e) == 0x24; }
    bool i2c() const { return r(SSPCON1) & 0x20 && (r(SSPCON1) & 15) >= 6; }
    bool i2c_slave() const { return i2c() && !(r(SSPCON1) & 1) && (r(SSPCON1) & 15) != 8; }

    void mssp_write(int a, std::uint8_t v, std::uint8_t was) {
        switch (a) {
        case SSPBUF:
            transmit(v);
            return;
        case SSPCON1:
            r(a) = v;
            if ((was ^ v) & 0x3f)
                serial_mode(was);
            if (v & 0x10 && !(was & 0x10) && i2c_slave()) // the clock of the bus may go on
                give();
            dirty_ = true;
            return;
        case SSPCON2:
            r(a) = static_cast<std::uint8_t>((v & 0xbf) | (was & 0x40));
            if ((r(SSPCON1) & 0x2f) == 0x28 && v & 0x1f)
                command(v & 0x1f);
            return;
        default: // SSPSTAT
            r(a) = static_cast<std::uint8_t>((v & 0xc0) | (was & 0x3f));
            return;
        }
    }
    void serial_mode(int was) {
        if (!(r(SSPCON1) & 0x20) || (was ^ r(SSPCON1)) & 15) {
            r(SSPSTAT) &= 0xc0;
            spi_left_ = 0, step_ = Idle, slave_ = Quiet;
            scl_ = sda_ = true;
            mssp_gen_++;
        }
        sck_ = r(SSPCON1) & 0x10;
        const int mode = r(SSPCON1) & 15;
        if (r(SSPCON1) & 0x20 && (mode == 7 || mode == 15 || mode == 9 || mode == 10 || mode == 12 || mode == 13))
            warn("not-simulated", "this mode of the MSSP is not simulated");
    }

    void transmit(std::uint8_t v) {
        if (!(r(SSPCON1) & 0x20)) {
            r(SSPBUF) = v;
            return;
        }
        if (i2c()) {
            if ((r(SSPCON1) & 15) == 8) {
                if (step_ != Idle) {
                    r(SSPCON1) |= 0x80;
                    return;
                }
                r(SSPSTAT) |= 5;
                shift_ = v;
                start_step(Send, 9);
            } else if (slave_ == Giving) {
                r(SSPSTAT) |= 1;
                shift_ = v;
            }
            return;
        }
        if (spi_left_ && (!spi_slave() || spi_left_ != 16)) {
            r(SSPCON1) |= 0x80; // collision
            return;
        }
        shift_ = v;
        r(SSPSTAT) &= ~1;
        spi_left_ = 16;
        if (spi_slave() && !(r(SSPSTAT) & 0x40))
            return;
        if (r(SSPSTAT) & 0x40) // the first bit is there before the first edge
            out_bit(out_delay_);
        if (!spi_slave() && (r(SSPCON1) & 15) < 3) {
            mssp_gen_++;
            schedule(spi_half_time() + out_delay_ - port_, kSpiBase + (mssp_gen_ & 0xffff));
        }
    }
    Time spi_half_time() const { return tq_ * (2 << 2 * (r(SSPCON1) & 3)); }
    void spi_timed() {
        if (!spi_left_ || spi_slave() || i2c() || (r(SSPCON1) & 15) >= 3)
            return;
        spi_half();
        if (spi_left_)
            schedule(spi_half_time(), kSpiBase + (mssp_gen_ & 0xffff));
    }
    void out_bit(Time delay) {
        sdo_ = shift_ & 0x80;
        if (!(r(TRISC) & 0x80))
            set(SDO, sdo_ ? High : Low, delay);
    }
    void spi_half() {
        sck_ = !sck_;
        if (!(r(TRISB) & 2))
            set(SCK, sck_ ? High : Low, port_);
        spi_edge();
    }
    // With CKE = 0 data go out at the first edge of each pulse and come in at the second one.
    void spi_edge() {
        const bool leading = !(spi_left_ & 1), out = leading != bool(r(SSPSTAT) & 0x40);
        if (out) {
            if (!(r(SSPSTAT) & 0x40) || spi_left_ > 1)
                out_bit(port_);
        } else {
            shift_ = static_cast<std::uint8_t>(shift_ << 1 | bit(SDI));
        }
        if (--spi_left_)
            return;
        if (r(SSPSTAT) & 1 && spi_slave()) {
            r(SSPCON1) |= 0x40;
        } else {
            r(SSPBUF) = shift_;
            r(SSPSTAT) |= 1;
        }
        r(PIR1) |= SSPIF;
        if (spi_slave())
            spi_left_ = 16;
    }

    // The I2C master. A step has parts of half a clock period each, from the baud rate generator.
    enum Step { Idle, Start, Again, Stop, Send, Receive, Acknowledge };
    void start_step(Step s, int bits) {
        step_ = s;
        bits_ = bits;
        part_ = 0;
        follows_ = false;
        mssp_gen_++;
        schedule(2 * tq_, kI2cBase + (mssp_gen_ & 0xffff));
    }
    void command(int v) {
        if (step_ != Idle) {
            r(SSPCON1) |= 0x80;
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
            set(SCK, scl ? Open : Low, port_);
            set(SDI, sda ? Open : Low, port_);
        }
    }
    void finish(int which) {
        step_ = Idle;
        r(SSPCON2) &= ~which;
        r(PIR1) |= SSPIF;
    }
    void collide() {
        step_ = Idle;
        r(SSPCON2) &= 0xe0;
        r(SSPSTAT) &= ~5;
        r(PIR2) |= BCLIF;
        lines(true, true);
    }
    void i2c_timed() {
        if (step_ == Idle)
            return;
        const std::uint32_t tag = kI2cBase + (mssp_gen_ & 0xffff);
        if (scl_ && part_ && !bit(SCK)) { // somebody else holds the clock
            schedule(2 * tq_, tag);
            return;
        }
        i2c_wait_ = (r(SSPADD) & 0x7f) + 1;
        const int part = part_++;
        if (part == 0 && std::exchange(follows_, false))
            i2c_wait_--; // a bit after another one: the clock is already low
        master(part);
        if (step_ != Idle)
            schedule(std::max(i2c_wait_, 1) * 2 * tq_, tag);
    }
    void master(int part) {
        switch (step_) {
        case Start:
        case Again:
            if (part == 0) {
                lines(step_ == Start, true);
            } else if (part == 1) {
                lines(true, true);
            } else if (part == 2) {
                if (!bit(SDI)) {
                    collide();
                    return;
                }
                lines(true, false);
            } else {
                lines(false, false);
                r(SSPSTAT) = static_cast<std::uint8_t>((r(SSPSTAT) & 0xc7) | 8);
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
                r(SSPSTAT) = static_cast<std::uint8_t>((r(SSPSTAT) & 0xc7) | 16);
                finish(4);
            }
            break;
        case Send:
            if (part == 0) {
                lines(false, bits_ == 1 || shift_ & 0x80);
            } else if (part == 1) {
                lines(true, sda_);
            } else {
                const bool seen = bit(SDI);
                if (bits_ == 1) {
                    r(SSPCON2) = static_cast<std::uint8_t>((r(SSPCON2) & 0xbf) | seen << 6);
                } else if (sda_ && !seen) {
                    collide();
                    return;
                }
                shift_ = static_cast<std::uint8_t>(shift_ << 1);
                lines(false, sda_);
                part_ = 0, i2c_wait_ = 1, follows_ = true;
                if (--bits_ == 1)
                    r(SSPSTAT) &= ~1;
                if (!bits_) {
                    r(SSPSTAT) &= ~4;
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
                shift_ = static_cast<std::uint8_t>(shift_ << 1 | bit(SDI));
                lines(false, true);
                part_ = 0, i2c_wait_ = 1, follows_ = true;
                if (!--bits_) {
                    if (r(SSPSTAT) & 1)
                        r(SSPCON1) |= 0x40;
                    else
                        r(SSPBUF) = shift_, r(SSPSTAT) |= 1;
                    finish(8);
                }
            }
            break;
        case Acknowledge:
            if (part == 0) {
                lines(false, r(SSPCON2) & 0x20);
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
            r(SSPSTAT) = static_cast<std::uint8_t>((r(SSPSTAT) & 0xe7) | (sda ? 16 : 8));
            slave_ = sda ? Quiet : Address;
            bits_ = 0;
            if ((r(SSPCON1) & 15) == 14)
                r(PIR1) |= SSPIF;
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
                set(SDI, sda_ ? Open : Low, port_);
            } else if (bits_ == 8) {
                r(SSPSTAT) &= ~1;
                set(SDI, Open, port_), sda_ = true;
            } else {
                bits_ = 0;
                r(PIR1) |= SSPIF;
                if (nacked_)
                    slave_ = Deaf, r(SSPSTAT) &= ~4;
                else
                    hold_clock();
            }
            return;
        }
        if (bits_ == 8) {
            const bool general = r(SSPCON2) & 0x80 && shift_ == 0;
            const int mask = 0xfe & ~(r(SSPCON2) & 0x3e); // ADMSK
            if (slave_ == Address && ((shift_ ^ r(SSPADD)) & mask) && !general) {
                slave_ = Deaf;
                return;
            }
            const bool full = r(SSPSTAT) & 1 || r(SSPCON1) & 0x40;
            if (full)
                r(SSPCON1) |= 0x40;
            else
                r(SSPBUF) = shift_, r(SSPSTAT) |= 1;
            r(SSPSTAT) = static_cast<std::uint8_t>((r(SSPSTAT) & ~0x20) | (slave_ == Taking ? 0x20 : 0));
            if (slave_ == Address)
                r(SSPSTAT) = static_cast<std::uint8_t>((r(SSPSTAT) & ~4) | (shift_ & 1) << 2);
            sda_ = full;
            if (!full)
                set(SDI, Low, port_);
        } else if (bits_ == 9) {
            bits_ = 0;
            sda_ = true;
            set(SDI, Open, port_);
            r(PIR1) |= SSPIF;
            const bool give_next = slave_ == Address && shift_ & 1;
            slave_ = give_next ? Giving : Taking;
            if (give_next)
                r(SSPSTAT) &= ~1, hold_clock();
            else if (r(SSPCON2) & 1) // SEN: the slave may ask for time
                hold_clock();
        }
    }
    void hold_clock() {
        r(SSPCON1) &= ~0x10;
        scl_ = false;
        set(SCK, Low, port_);
    }
    void give() {
        if (slave_ == Giving)
            sda_ = shift_ & 0x80;
        set(SDI, sda_ ? Open : Low, port_);
        scl_ = true;
        set(SCK, Open, port_);
    }

    // ------------------------------------------------------------ edges at the pins

    std::uint64_t look() const {
        std::uint64_t v = 0;
        for (const int pin : kWatched)
            v |= std::uint64_t(bit(pin)) << pin;
        return v;
    }

    void edges(std::uint64_t pins, std::uint64_t moved) {
        auto is = [&](int pin) { return bool(moved >> pin & 1); };
        auto high = [&](int pin) { return bool(pins >> pin & 1); };
        const int i2 = r(INTCON2);
        if (is(RB0) && high(RB0) == bool(i2 & 0x40))
            r(INTCON) |= 2;
        if (is(RB0 + 1) && high(RB0 + 1) == bool(i2 & 0x20))
            r(INTCON3) |= 1;
        if (is(RB0 + 2) && high(RB0 + 2) == bool(i2 & 0x10))
            r(INTCON3) |= 2;
        if (moved >> (RB0 + 4) & 15 && (pins >> (RB0 + 4) ^ rb_) & r(TRISB) >> 4 & 15)
            r(INTCON) |= 1;
        const int t0 = r(T0CON);
        if (is(4) && t0 & 0xa0 && (t0 & 0x80) && high(4) != bool(t0 & 0x10) && !asleep_ && !still0_)
            count0();
        const int clock13 = r(T1CON) & 8 ? RC1 : RC0;
        if (is(clock13) && high(clock13)) {
            if (use_ == Secondary && clock13 == RC1 && !stopped_ && ++edges_ >= 4) {
                edges_ = 0;
                tq_ = now() - last_secondary_;
                cycle();
            }
            if (clock13 == RC1)
                last_secondary_ = now();
            for (const bool three : {false, true}) {
                const int con = r(three ? T3CON : T1CON);
                if ((con & 3) == 3 && (!asleep_ || con & 4))
                    count13(three);
            }
        }
        if (is(RC2))
            capture(0, high(RC2));
        if (is(ccp_pin(1)))
            capture(1, high(ccp_pin(1)));
        if (spi_slave()) {
            const bool chosen = (r(SSPCON1) & 1) || !high(SS);
            if (is(SS) && !(r(SSPCON1) & 1)) {
                spi_left_ = 16;
                dirty_ = true;
                if (chosen && r(SSPSTAT) & 0x40)
                    out_bit(port_);
                show();
            }
            if (is(SCK) && chosen) {
                if (!spi_left_)
                    spi_left_ = 16;
                if ((high(SCK) != bool(r(SSPCON1) & 0x10)) == !(spi_left_ & 1))
                    spi_edge();
            }
        } else if (i2c_slave()) {
            if (is(SCK))
                bus_moved(high(SCK), high(SDI), true);
            else if (is(SDI))
                bus_moved(high(SCK), high(SDI), false);
        }
        if (is(RC7) && !high(RC7) != bool(r(BAUDCON) & 0x20) && r(BAUDCON) & 2 && asleep_) {
            r(BAUDCON) &= ~2; // WUE: a falling edge at RX wakes the device
            r(PIR1) |= RCIF;
        }
        if (is(RB0) && r(ECCP1AS) & 0x40)
            watch_shutdown();
        if ((asleep_ || idle_) && wakes())
            wake(true);
    }

    // ------------------------------------------------------------ the ports

    std::uint8_t port_read(int port) {
        const std::uint64_t analog = analog_pins();
        unsigned v = 0;
        for (int b = 0; b < 8; b++) {
            const int pin = kPortPin[port][b];
            if (pin < 0 || analog >> pin & 1)
                continue;
            if (pin == OSC2 && !ra6_port_)
                continue;
            if (pin == MCLR && mclre_)
                continue;
            v |= unsigned(bit(pin)) << b;
        }
        if (port == 1)
            rb_ = static_cast<std::uint8_t>(v >> 4);
        if (port == 4)
            v |= r(PORTE) & 0x80;
        return static_cast<std::uint8_t>(v);
    }

    enum Out : std::uint8_t { Low, High, Open, Pulled, Unknown };
    void set(int pin, Out v, Time delay) {
        if (shown_[pin] == v)
            return;
        shown_[pin] = v;
        if (v == Pulled)
            drive(pin, Level::High, delay, Strength::Weak, DelayMode::Transport);
        else
            drive(pin, v == Low ? Level::Low : v == High ? Level::High : Level::Z, delay, Strength::Strong,
                  DelayMode::Transport);
    }

    // What each pin shows: its latch where TRIS lets it out, unless a peripheral has it.
    void show() {
        dirty_ = false;
        if (held_) { // in reset all pins are inputs
            for (int port = 0; port < 5; port++)
                for (int b = 0; b < 8; b++)
                    if (const int pin = kPortPin[port][b]; pin >= 0 && (pin != OSC2 || ra6_port_))
                        set(pin, Open, port_);
            return;
        }
        const int cm = r(CMCON) & 7, ssp = r(SSPCON1), sm = ssp & 15;
        const bool spi = ssp & 0x20 && !i2c(), t1osc = r(T1CON) & 8, usart = r(RCSTA) & 0x80;
        for (int port = 0; port < 5; port++) {
            const int tris = r(TRISA + port), lat = r(LATA + port);
            for (int b = 0; b < 8; b++) {
                const int pin = kPortPin[port][b];
                if (pin < 0 || pin == MCLR || (pin == OSC2 && !ra6_port_))
                    continue;
                bool in = tris >> b & 1, v = lat >> b & 1;
                if (pwm_owned_ >> pin & 1) {
                    if (!in)
                        continue;
                    pwm_owned_ &= ~(1ull << pin);
                }
                Out out = Open;
                switch (port) {
                case 0:
                    if (b == 4 && (cm == 1 || cm == 3 || cm == 5))
                        v = r(CMCON) & 0x40;
                    if (b == 5 && (cm == 3 || cm == 5))
                        v = r(CMCON) & 0x80;
                    break;
                case 1:
                    if (i2c() && b < 2) {
                        set(pin, (b ? scl_ : sda_) ? Open : Low, port_);
                        continue;
                    }
                    if (spi && b == 1)
                        v = sck_, in = in && !(sm < 4);
                    if (b == 3 && !ccp2mx_ && ccp_drives(1))
                        v = ccp_[1].level;
                    if (b == 5 && lvp_) {
                        if (!in && !lvp_warned_)
                            lvp_warned_ = true,
                            warn("low-voltage-programming", "RB5 is the PGM pin while LVP is on in the configuration; switch LVP off");
                        in = true;
                    }
                    if (in && !(r(INTCON2) & 0x80))
                        out = Pulled;
                    break;
                case 2:
                    if (b < 2 && t1osc) {
                        in = true;
                        break;
                    }
                    if (b == 1 && ccp2mx_ && ccp_drives(1))
                        v = ccp_[1].level;
                    if (b == 2 && ccp_drives(0))
                        v = ccp_[0].level;
                    if (b == 4 || b == 5)
                        in = true;
                    if (usart && b == 6 && r(TXSTA) & 0x20)
                        in = false, v = (!tx_bits_ || tx_shift_ & 1) != bool(r(BAUDCON) & 0x10);
                    if (b == 7 && spi && sm != 5 && sm != 4)
                        v = sdo_;
                    else if (b == 7 && spi)
                        v = sdo_, in = in || (sm == 4 && bit(SS));
                    if (b == 7 && usart && !spi)
                        in = true;
                    break;
                case 3:
                    if (in && r(PORTE) & 0x80)
                        out = Pulled;
                    break;
                default:
                    break;
                }
                set(pin, in ? out : v ? High : Low, out_delay_);
            }
        }
    }
    // A compare mode that drives its pin.
    bool ccp_drives(int i) const {
        const int m = ccp_con(i) & 15;
        return m == 2 || m == 8 || m == 9;
    }

    // ------------------------------------------------------------ state

    static constexpr std::uint32_t kTickBase = 0x10000, kSpiBase = 0x20000, kI2cBase = 0x30000, kNapBase = 0x40000,
                                  kMeasureBase = 0x50000, kFailBase = 0x60000;
    const bool low_voltage_; // the LF type
    const Time fastest_ = 20'600;
    std::array<std::uint8_t, 0x8000> flash_{};
    std::array<std::uint8_t, 8> id_{};
    std::array<std::uint8_t, 14> config_{};
    std::array<std::uint8_t, 256> eeprom_{};
    std::array<std::uint8_t, 0x800> ram_{};
    std::array<std::uint8_t, 0x100> sfr_{}; // F00h to FFFh; only F60h up are used
    std::array<std::uint8_t, 32> hold_{};
    std::array<std::uint32_t, 32> stack_{};
    std::array<std::uint8_t, 3> fast_{}; // W, STATUS and BSR
    std::uint8_t stkptr_ = 0, rb_ = 0;
    std::uint32_t pc_ = 0, at_ = 0;
    std::uint64_t count_ = 0;
    int busy_ = 0, sums_ = 0, unlock_ = 0;
    bool jumped_ = false, stack_fault_ = false, past_end_ = false, lvp_warned_ = false, pll_warned_ = false;
    bool held_ = false, asleep_ = false, idle_ = false, dirty_ = false, irq_dirty_ = false;
    std::uint64_t before_ = 0, pwm_owned_ = 0;
    Time port_ = 0, dog_ = 0, pwrt_ = 0, frc_ = 0, ready_ = 0, dog_fed_ = 0, ee_until_ = 0, stall_until_ = 0;
    Time out_delay_ = 0;

    // The configuration.
    int fosc_ = 5, plldiv_ = 1, postdiv_ = 1, wdtps_ = 15;
    bool pll_ = false, internal_ = false, ra6_port_ = false, clko_ = false, ieso_ = false, fcmen_ = false;
    bool pwrten_ = false, wdten_ = true, mclre_ = true, pbaden_ = true, ccp2mx_ = true, stvren_ = true, lvp_ = true;
    bool xinst_ = false;

    // The clock.
    Clock use_ = None;
    bool primary_ok_ = false, stopped_ = false, failed_ = false, echo_ = false;
    int ost_ = 0, edges_ = 0, measuring_ = 0;
    std::uint32_t gen_ = 0, mssp_gen_ = 0, naps_ = 0, measure_gen_ = 0, fail_gen_ = 0;
    bool fresh_ = false, use_ok_ = false;
    double period_ = 0, next_ = 0;
    Time tq_ = 250'000, in_period_ = 0, last_osc_ = -kSec, last_secondary_ = 0, sum_ = 0, lock_until_ = 0;

    // Timers and CCP.
    std::uint16_t t0_ = 0, t1_ = 0, t3_ = 0;
    int pre0_ = 0, still0_ = 0, pre1_ = 0, pre3_ = 0, pre2_ = 0, post2_ = 0;
    bool reset1_ = false, reset3_ = false, shutdown_ = false;
    std::array<Ccp, 2> ccp_{};

    // A/D converter, comparators, voltage detector.
    Adc adc_ = Off;
    Time adc_until_ = 0, switched_ = 0, next_compare_ = 0, hlvd_ready_ = 0;
    int result_ = 0;
    double held_volts_ = 0, from_ = 0;
    std::uint8_t compared_ = 0;

    // EUSART.
    unsigned tx_shift_ = 1, rx_shift_ = 0;
    int tx_bits_ = 0, tx_wait_ = 0, rx_left_ = 0, rx_wait_ = 0, received_ = 0;
    bool tx_full_ = false, rx_high_ = true, break_ = false;
    std::uint8_t fifo_[2] = {}, flags_[2] = {};

    // MSSP.
    std::uint8_t shift_ = 0;
    int spi_left_ = 0, bits_ = 0, part_ = 0, i2c_wait_ = 0;
    Step step_ = Idle;
    Slave slave_ = Quiet;
    bool scl_ = true, sda_ = true, sdo_ = true, sck_ = false, nacked_ = false, follows_ = false;

    std::array<Out, kPinCount> shown_{};
};

} // namespace theseus::pic18
