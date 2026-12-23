// MSP430G2231, MSP430G2452, MSP430F1122, MSP430F1222, MSP430F1612 and MSP430F2132 microcontrollers, pin by pin.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Sources: TI MSP430x2xx Family User's Guide (SLAU144K), MSP430x1xx Family User's Guide (SLAU049F), and the
// datasheets SLAS694J (G2x31), SLAS722G (G2x52), SLAS361D (F11x2, F12x2), SLAS368G (F16x) and SLAS578J (F21x2), with the register files of TI's
// msp430-gcc support files.
//
// Each rising edge of MCLK is one cycle of the CPU. An instruction does its work in its first cycle and then
// waits for the rest of its cycles; what it writes to a port reaches the pin at the edge after its last cycle.
// The clocks come from the DCO, whose frequency follows the typical values of the datasheet, from the
// low-frequency oscillator of the G2 chips (12 kHz), and from what arrives at XIN: a watch crystal, a fast crystal
// on the F1 chips, or a digital clock. Peripherals count the edges of the clock they are given.
//
// The calibration bytes of the G2 chips (CALBC1_1MHZ and so on) are worked out from the same model of the DCO, so
// a program that uses them gets the frequency it asks for.
//
// Left out: the pin oscillators of the G2 ports (capacitive sensing), the external resistor of the DCO (DCOR),
// the filter of Comparator_A+, the slave mode and the I2C mode of the USART, TBOUTH and the grouped compare latches of
// Timer_B, the settling time and offset of the DAC12, the conversion of DAC12 values above AVCC, DMA transfers in the
// middle of an instruction (they wait for its end, as with DMAONFETCH), ENNMI, the supply voltage supervisor, the
// oscillator fault interrupt (OFIFG is set
// and read, but does not interrupt), the brown-out reset, JTAG and the bootstrap loader; of the USCI: IrDA, automatic
// baud rate detection, the multiprocessor modes, UCLISTEN, 10-bit I2C addresses and I2C multi-master mode.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "disassemble/msp430.h"
#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus::msp430 {

enum Family : std::uint8_t { G2, F1 };

// What a pin gives out when its PxSEL bit is set and its PxDIR bit makes it an output.
// The USCI pins: UcaTx is UCA0TXD or UCA0SIMO, UcaRx UCA0RXD or UCA0SOMI, UcbSda UCB0SIMO or UCB0SDA, UcbScl UCB0SOMI or
// UCB0SCL; UcaClkBste is UCA0CLK, or UCB0STE while USCI_A0 is no SPI, and UcbClkAste UCB0CLK, or UCA0STE while USCI_A0
// is a 4-pin SPI.
// Utxd, Simo and Uclk are those of USART0 and Utxd1, Simo1 and Uclk1 those of USART1; Tb0 to Tb6 the outputs of Timer_B.
enum Fn : std::uint8_t { NoFn, Aclk, Smclk, Ta0, Ta1, Ta2, AdcClk, CaOut, Utxd, Simo, Somi, Uclk, T1a0, T1a1, T1a2,
                         Mclk, Utxd1, Simo1, Uclk1, Tb0, Tb1, Tb2, Tb3, Tb4, Tb5, Tb6,
                         UcaTx, UcaRx, UcaClkBste, UcbSda, UcbScl, UcbClkAste };

// The sources of interrupts. Each chip puts them on its own vectors.
enum Irq : std::uint8_t { IrqNmi, IrqCa, IrqWdt, IrqTa0Cc0, IrqTa0, IrqTa1Cc0, IrqTa1, IrqUtx0, IrqUrx0, IrqAdc, IrqUsi,
                          IrqP1, IrqP2, IrqUtx1, IrqUrx1, IrqDma, kIrqs };
// The vectors of the F11x2, F12x2, F21x2 and G2 chips, as 0 for FFE0h to 15 for FFFEh; -1 where there is none.
inline constexpr std::int8_t kVectors[kIrqs] = {14, 11, 10, 9, 8, 13, 12, 6, 7, 5, 4, 2, 3, -1, -1, -1};
// Those of the F15x and F16x chips, where the second timer is Timer_B.
inline constexpr std::int8_t kVectorsF16[kIrqs] = {14, 11, 10, 6, 5, 13, 12, 8, 9, 7, -1, 4, 1, 2, 3, 0};

// Inputs of the peripherals: a port bit as port * 8 + bit (P1 is port 0), or one of these.
enum : int { kNoPin = -1, kAclkIn = 100, kCaOutIn = 101, kGndIn = 102 };

// One Timer_A or Timer_B: its capture/compare registers (0 where the chip has no such timer), the pins of its
// external clocks and its capture inputs A and B.
struct TimerPins {
    int ccrs;
    int taclk, inclk;
    int cci[7][2];
};

struct Chip {
    Family family;
    int flash_start, ram_end, info_segment;
    bool usi, comparator, usart, usci, adc, sel2;
    int ports; // P1 and P2, P1 to P3, or P1 to P6
    int pin[6][8]; // module pin of each port bit, -1 where the package has none
    int rst, test, xin, xout; // XIN and XOUT: their own pins on the F1 chips, P2.6 and P2.7 on the G2 chips
    int vcc, gnd;
    Fn out[6][8], out2[6][8]; // with PxSEL, and with PxSEL and PxSEL2
    TimerPins timer[2];        // Timer0_A and Timer1_A, or Timer_A and Timer_B
    int adc_in[8];             // A0 to A7
    int vref_plus, vref_minus; // VeREF+ and VREF-/VeREF-
    int ca_in[8];              // CA0 to CA7 of Comparator_A+
    int uca[4], ucb[4];        // USCI_A0: TXD/SIMO, RXD/SOMI, CLK, STE; USCI_B0: SIMO/SDA, SOMI/SCL, CLK, STE
    int calibrations;          // DCO settings in information memory A: 0, 1 (1 MHz) or 4 (1, 8, 12 and 16 MHz)
    double max_mhz;
    // What only some chips have; the defaults are those of the others.
    int ram_start = 0x200, mirror = 0;  // RAM from ram_start to ram_end; its first `mirror` bytes show at 200h too
    const std::int8_t *vectors = kVectors;
    int usarts = 1;                     // USART0, or USART0 and USART1
    bool usart0_sfr1 = false;           // the enables and flags of USART0 in ME1, IE1 and IFG1 instead of ME2, IE2, IFG2
    int usart_in[2][2] = {{2 * 8 + 5, 2 * 8 + 2}, {kNoPin, kNoPin}}; // URXD and SOMI of each USART
    bool timer_b = false;               // the second timer is Timer_B
    int xt2in = kNoPin, xt2out = kNoPin; // the pins of XT2
    bool multiplier = false;
    bool adc12 = false;                 // the ADC12 on A0 to A7 (adc_in); P6SEL makes the pins of P6 analog
    bool dac12 = false, dma = false;    // DAC12_0 and DAC12_1 on A6 and A7; the DMA controller with three channels
    // Module pins of the ADC12 and DAC12 references, and the first of the inner pins of the module.json of the
    // F1612: REF15 and REF25, which put the reference on VREF+, then for each DAC12 30 switches (see dac_output).
    int avcc = kNoPin, avss = kNoPin, vref_out = kNoPin, veref = kNoPin, vrefm = kNoPin, analog_pins = kNoPin;
    int dmae0 = kNoPin; // the port bit of the external DMA trigger
};

// The status register.
enum : std::uint16_t { C = 1, Z = 2, N = 4, GIE = 8, CPUOFF = 0x10, OSCOFF = 0x20, SCG0 = 0x40, SCG1 = 0x80, V = 0x100 };
// IE1 and IFG1.
enum : std::uint8_t { WDTIFG = 1, OFIFG = 2, PORIFG = 4, RSTIFG = 8, NMIIFG = 16, ACCVIE = 32 };

class Msp430 : public Module, public CpuDebug {
  public:
    Msp430(const Chip &c, const Params &p) : c_(c), mem_(0x10000, 0xff) {
        // The calibration of the DCO, then what the program brings (it may bring its own information memory).
        if (c.calibrations)
            calibrate();
        if (const std::string f = p.str("image"); !f.empty())
            load_image(f, mem_, Piece{0, 1, 0});
    }

    void start() override {
        port_delay_ = Delay{5, 10, 20}.at(corner());
        for (int a = c_.ram_start; a <= c_.ram_end; a++)
            mem_[static_cast<std::size_t>(a)] = static_cast<std::uint8_t>(random());
        for (int i = 0; i < 6; i++)
            out_[i] = static_cast<std::uint8_t>(random());
        for (int i = 4; i < 16; i++)
            r_[i] = static_cast<std::uint16_t>(random());
        shown_.fill(Unknown);
        const int in = c_.family == F1 ? c_.xin : c_.pin[1][6], out = c_.family == F1 ? c_.xout : c_.pin[1][7];
        echo_ = (in >= 0 && is_analog(in)) || (out >= 0 && is_analog(out));
        for (int port = 0; port < c_.ports; port++)
            for (int b = 0; b < 8; b++)
                if (c_.pin[port][b] >= 0)
                    sensitive(c_.pin[port][b], Edge::Both);
        if (c_.xin >= 0)
            sensitive(c_.xin, Edge::Both);
        if (has_xt2()) {
            sensitive(c_.xt2in, Edge::Both);
            xt2_echo_ = is_analog(c_.xt2in) || (c_.xt2out >= 0 && is_analog(c_.xt2out));
        }
        sensitive(c_.rst, Edge::Both);
        held_ = !bit(c_.rst);
        ifg1_ = PORIFG;
        puc();
        before_ = look();
    }

    void on_change() override {
        if (changed(c_.rst)) {
            const bool low = !bit(c_.rst);
            if (wdtctl_ & 0x20) { // NMI
                if (low == bool(wdtctl_ & 0x40)) {
                    ifg1_ |= NMIIFG;
                    irq_dirty_ = true;
                    wake();
                }
            } else if (low && !held_) {
                held_ = true;
                stop_clocks();
            } else if (!low && held_) {
                held_ = false;
                ifg1_ |= RSTIFG;
                puc();
            }
        }
        const int xin_pin = xin();
        if (xin_pin >= 0 && changed(xin_pin)) {
            const bool v = bit(xin_pin);
            if (echo_ && xout() >= 0 && crystal_pins())
                drive(xout(), level(!v), ns(10));
            if (v && !held_ && lf_from_xin())
                lf_edge(now() - lf_last_);
        }
        if (has_xt2() && changed(c_.xt2in)) {
            const bool v = bit(c_.xt2in);
            if (xt2_echo_ && c_.xt2out >= 0)
                drive(c_.xt2out, level(!v), ns(10));
            if (v && !held_ && xt2_on())
                xt2_edge(now() - xt2_last_);
        }
        if (const std::uint64_t pins = look(); pins != before_) {
            const std::uint64_t moved = pins ^ before_;
            before_ = pins;
            if (!held_)
                edges(pins, moved);
        }
    }

    void on_event(std::uint32_t tag) override {
        switch (tag) {
        case kDco:
            dco_pending_ = false;
            if (!dco_on_ || held_)
                return;
            dco_pending_ = true;
            schedule(next_dco(), kDco);
            dco_edge();
            break;
        case kVlo:
            vlo_pending_ = false;
            if (!vlo_on() || held_)
                return;
            vlo_pending_ = true;
            schedule(kVloPeriod, kVlo);
            lf_edge(kVloPeriod);
            break;
        case kAdcOsc:
            adc_osc_pending_ = false;
            if (!adc_osc_wanted() || held_)
                return;
            adc_osc_pending_ = true;
            schedule(kAdcOscPeriod, kAdcOsc);
            if (adc_busy_ && adc_ssel() == 0)
                adc_clock();
            if (c_.adc12 && a12_.busy && !a12_source())
                a12_clock();
            break;
        case kUsciHalf:
        case kUsciHalf + 1: {
            const int n = static_cast<int>(tag - kUsciHalf);
            uc_[n].half_pending = false;
            if (!held_ && !uc_reset(n) && uc_spi(n) && uc_master(n) && uc_[n].active)
                spi_edge(n);
            break;
        }
        case kUsiHalf:
            usi_half_pending_ = false;
            if (usi_phase_ && !held_)
                usi_edge();
            break;
        default:
            break;
        }
    }

    std::vector<MemoryView> memories() override {
        return {{"RAM", std::span(mem_).subspan(static_cast<std::size_t>(c_.ram_start),
                                                static_cast<std::size_t>(c_.ram_end - c_.ram_start + 1))},
                {"Information memory", std::span(mem_).subspan(0x1000, 0x100), true, true},
                {"Flash", std::span(mem_).subspan(static_cast<std::size_t>(c_.flash_start)), false, true}};
    }
    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return at_; }
    std::uint64_t instructions() const override { return count_; }
    std::int64_t code(std::uint64_t a) const override { return a >= 0x10000 ? -1 : mem_[a]; } // bytes, as objdump
    std::uint64_t code_size() const override { return 0x10000; }
    int code_digits() const override { return 2; }
    std::vector<std::string> spaces() const override { return {"memory"}; }
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(
            msp430_text([this](std::uint32_t at) -> long { return at >= 0xffff ? -1 : word(static_cast<int>(at)); },
                        static_cast<std::uint32_t>(a)),
            {"call"});
    }
    std::vector<RegisterView> registers() const override {
        std::vector<RegisterView> out{{"PC", at_, 16}, {"SP", r_[1], 16}, {"SR", r_[2], 16}};
        for (int i = 4; i < 16; i++)
            out.push_back({"R" + std::to_string(i), r_[i], 16});
        return out;
    }

  private:
    enum : std::uint32_t { kDco = 1, kVlo = 2, kAdcOsc = 3, kUsiHalf = 4, kUsciHalf = 5 };
    static constexpr Time kVloPeriod = 83'333'333;   // 12 kHz
    static constexpr Time kAdcOscPeriod = 200'000; // 5 MHz

    // ------------------------------------------------------------ clocks

    // The typical frequency of the DCO in MHz, by RSEL with DCO = 3, and the step of one DCO.
    double dco_mhz(int rsel, int dco) const {
        static const double g2[16] = {0.12, 0.15, 0.21, 0.30, 0.41, 0.58, 0.80, 1.15,
                                      1.6,  2.3,  3.4,  4.25, 5.8,  7.8,  11.25, 15.25};
        static const double f1[8] = {0.13, 0.18, 0.28, 0.47, 0.75, 1.3, 2.0, 3.2};
        return c_.family == G2 ? g2[rsel & 15] * std::pow(1.08, dco - 3) : f1[rsel & 7] * std::pow(1.12, dco - 3);
    }
    // With the modulation, MOD of 32 periods use the next DCO step.
    double dco_mhz(int rsel, int dco, int mod) const {
        const double f0 = dco_mhz(rsel, dco);
        if (dco >= 7 || mod == 0)
            return f0;
        const double f1 = dco_mhz(rsel, dco + 1);
        return 32 * f0 * f1 / (mod * f0 + (32 - mod) * f1);
    }
    // The bytes for BCSCTL1 and DCOCTL that come nearest to each calibrated frequency.
    void calibrate() {
        static const double mhz[4] = {16, 12, 8, 1};
        const int first = c_.calibrations == 1 ? 3 : 0;
        for (int i = first; i < 4; i++) {
            double best = 1e9;
            int bc = 0, dc = 0;
            for (int r = 0; r < 16; r++)
                for (int d = 0; d < 8; d++)
                    for (int m = 0; m < 32; m++)
                        if (const double e = std::abs(dco_mhz(r, d, m) - mhz[i]); e < best)
                            best = e, bc = 0x80 | r, dc = d << 5 | m;
            mem_[static_cast<std::size_t>(0x10f8 + 2 * i)] = static_cast<std::uint8_t>(dc);
            mem_[static_cast<std::size_t>(0x10f9 + 2 * i)] = static_cast<std::uint8_t>(bc);
        }
    }

    int rsel() const { return c_.family == G2 ? bcsctl1_ & 15 : bcsctl1_ & 7; }
    int selm() const { return bcsctl2_ >> 6; }
    // Where MCLK and SMCLK come from. Without XT2, its settings take LFXT1 (or the VLO) instead.
    enum Osc { Dco, Lf, Xt2 };
    bool has_xt2() const { return c_.xt2in >= 0; }
    Osc mclk_src() const { return selm() < 2 ? Dco : selm() == 2 && has_xt2() ? Xt2 : Lf; }
    Osc smclk_src() const { return !(bcsctl2_ & 8) ? Dco : has_xt2() ? Xt2 : Lf; }
    // XT2OFF stops XT2 unless MCLK or SMCLK need it.
    bool xt2_on() const {
        return has_xt2() && (!(bcsctl1_ & 0x80) || (mclk_src() == Xt2 && mclk_on()) ||
                             (smclk_src() == Xt2 && !(r_[2] & SCG1)));
    }
    int lfxt1s() const { return c_.family == G2 ? bcsctl3_ >> 4 & 3 : 0; }
    bool vlo_on() const { return c_.family == G2 && lfxt1s() == 2 && lf_needed(); }
    bool lf_from_xin() const { return !(c_.family == G2 && lfxt1s() == 2) && lf_needed(); }
    // OSCOFF stops LFXT1 and the VLO unless MCLK or SMCLK need them.
    bool lf_needed() const {
        return !(r_[2] & OSCOFF) || (mclk_src() == Lf && mclk_on()) || (smclk_src() == Lf && !(r_[2] & SCG1));
    }
    bool mclk_on() const { return !(r_[2] & CPUOFF) || waking_ || dma_wanted(); }
    bool dco_needed() const {
        return (mclk_on() && mclk_src() == Dco) || (!(r_[2] & SCG1) && smclk_src() == Dco);
    }
    // The XIN and XOUT pins of the G2 chips belong to the oscillator while P2SEL.6 and P2SEL.7 are set.
    bool crystal_pins() const { return c_.family == F1 || (sel_[1] & 0xc0) == 0xc0; }
    int xin() const { return c_.family == F1 ? c_.xin : crystal_pins() ? c_.pin[1][6] : -1; }
    int xout() const { return c_.family == F1 ? c_.xout : c_.pin[1][7]; }

    void update_clocks() {
        const double mhz = dco_mhz(rsel(), dcoctl_ >> 5, dcoctl_ & 31);
        dco_ps_ = 1e6 / mhz;
        if (bcsctl2_ & 1 && !dcor_told_) {
            dcor_told_ = true;
            warn("not-simulated", "DCOR: the DCO with an external resistor is not simulated; it runs as with the inner one");
        }
        const bool on = dco_needed() && !held_;
        if (on && !dco_pending_) {
            dco_pending_ = true;
            schedule(next_dco(), kDco);
        }
        dco_on_ = on;
        if (vlo_on() && !vlo_pending_ && !held_) {
            vlo_pending_ = true;
            schedule(kVloPeriod, kVlo);
        }
        if (mclk_src() == Dco) {
            mclk_ps_ = dco_ps_ * (1 << (bcsctl2_ >> 4 & 3));
            if (mclk_ps_ * c_.max_mhz < 1e6 * 0.999 && !fast_told_) {
                fast_told_ = true;
                warn("clock-fast", "MCLK is faster than this chip allows", static_cast<Time>(mclk_ps_),
                     static_cast<Time>(1e6 / c_.max_mhz));
            }
        }
    }
    Time next_dco() {
        dco_phase_ += dco_ps_;
        const Time t = static_cast<Time>(dco_phase_);
        dco_phase_ -= static_cast<double>(t);
        return std::max<Time>(t, 1);
    }
    void stop_clocks() {
        dco_on_ = false;
        adc_busy_ = false;
    }

    void dco_edge() { system_edge(Dco, dco_ps_); }
    // An edge of an oscillator, for MCLK and SMCLK when they come from it.
    void system_edge(Osc osc, double period) {
        if (mclk_src() == osc && mclk_on() && ++mclk_div_ >= 1 << (bcsctl2_ >> 4 & 3)) {
            mclk_div_ = 0;
            if (osc != Dco) {
                mclk_ps_ = period * (1 << (bcsctl2_ >> 4 & 3));
                if (mclk_ps_ * c_.max_mhz < 1e6 * 0.999 && !fast_told_) {
                    fast_told_ = true;
                    warn("clock-fast", "MCLK is faster than this chip allows", static_cast<Time>(mclk_ps_),
                         static_cast<Time>(1e6 / c_.max_mhz));
                }
            }
            mclk_tick();
        }
        if (smclk_src() == osc && !(r_[2] & SCG1) && ++smclk_div_ >= 1 << (bcsctl2_ >> 1 & 3)) {
            smclk_div_ = 0;
            smclk_ps_ = period * (1 << (bcsctl2_ >> 1 & 3));
            peripherals(kSmclk);
        }
    }
    void xt2_edge(Time period) {
        xt2_last_ = now();
        system_edge(Xt2, static_cast<double>(period));
    }
    void lf_edge(Time period) {
        lf_last_ = now();
        lf_ps_ = static_cast<double>(period);
        if (!(r_[2] & OSCOFF) && ++aclk_div_ >= 1 << (bcsctl1_ >> 4 & 3)) {
            aclk_div_ = 0;
            aclk_ps_ = lf_ps_ * (1 << (bcsctl1_ >> 4 & 3));
            peripherals(kAclk);
            if (clock_out_ & 1)
                pulse(Aclk, aclk_ps_);
            timer_inner_capture(kAclkIn, true);
        }
        system_edge(Lf, lf_ps_);
    }
    // A pin that gives out a clock: high for half of its period.
    void pulse(Fn what, double period) {
        for (int port = 0; port < c_.ports; port++)
            for (int b = 0; b < 8; b++)
                if (c_.pin[port][b] >= 0 && function(port, b) == what && dir_[port] >> b & 1 && sel_[port] >> b & 1) {
                    drive(c_.pin[port][b], Level::High, port_delay_, Strength::Strong, DelayMode::Transport);
                    drive(c_.pin[port][b], Level::Low, port_delay_ + static_cast<Time>(period / 2), Strength::Strong,
                          DelayMode::Transport);
                }
    }

    enum Source : int { kAclk = 1, kSmclk = 2, kMclk = 4 };
    void peripherals(int src) {
        for (int t = 0; t < 2; t++)
            if (c_.timer[t].ccrs && timer_source(t) == src)
                timer_clock(t);
        if (wdt_running() && (wdtctl_ & 4 ? kAclk : kSmclk) == src)
            wdt_clock();
        if (adc_busy_ && adc_source() == src)
            adc_clock();
        if (c_.adc12 && a12_.busy && a12_source() == src)
            a12_clock();
        if (c_.usi && !(usictl0_ & 1) && usi_source() == src)
            usi_source_edge();
        if (c_.usci)
            usci_clock(src);
        for (int n = 0; c_.usart && n < c_.usarts; n++)
            if (usart_on(n) && usart_source(n) == src)
                usart_clock(n);
        if (src == kSmclk && clock_out_ & 2)
            pulse(Smclk, smclk_ps_);
        if (c_.comparator && cactl1_ & 8 && now() - ca_checked_ >= kUs)
            compare();
    }

    // ------------------------------------------------------------ resets

    void puc() {
        r_[0] = word(0xfffe);
        r_[2] = r_[0] == 0xffff ? CPUOFF | OSCOFF | SCG0 | SCG1 : 0;
        if (r_[0] == 0xffff)
            warn("no-program", "the reset vector is empty: the chip sleeps in LPM4");
        busy_ = 0, hold_ = false, waking_ = false;
        ie1_ = 0, ie2_ = 0, ifg2_ = c_.usci ? 0x0a : 0, me1_ = 0, me2_ = 0;
        uc_[0] = uc_[1] = Usci{};
        uc_[1].ctl0 = 1;
        i2c_ = I2c{};
        ifg1_ &= ~(OFIFG | NMIIFG | (c_.usart0_sfr1 ? 0xc0 : 0));
        ifg1_ |= OFIFG;
        for (int i = 0; i < 6; i++)
            dir_[i] = ie_[i] = sel_[i] = sel2_[i] = ren_[i] = 0;
        if (c_.family == G2)
            sel_[1] = 0xc0;
        wdtctl_ = 0, wdt_cnt_ = 0;
        dcoctl_ = 0x60;
        bcsctl1_ = c_.family == G2 ? 0x87 : 0x84;
        bcsctl2_ = 0, bcsctl3_ = 0x05;
        mclk_div_ = smclk_div_ = aclk_div_ = 0;
        fctl1_ = 0, fctl2_ = 0x42, fctl3_ = c_.family == G2 ? 0x58 : 0x18;
        ta_[0] = ta_[1] = Timer{};
        adc_ctl0_ = adc_ctl1_ = 0, adc_ae_ = 0, adc_dtc0_ = adc_dtc1_ = 0, adc_sa_ = 0x200, adc_busy_ = false;
        cactl1_ = cactl2_ = capd_ = 0, ca_out_ = false;
        usictl0_ = 1, usictl1_ = 1, usickctl_ = 0, usicnt_ = 0, usi_phase_ = false, usi_div_ = 0, usi_scl_low_ = false;
        usi_latch_ = true, usi_sda_low_ = false;
        for (int n = 0; c_.usart && n < c_.usarts; n++) {
            us_[n] = Usart{};
            usart_flag(n, false, false);
            usart_flag(n, true, true); // UTXIFG
        }
        clock_out_ = 0;
        a12_ = Adc12{};
        dac_[0] = dac_[1] = Dac{};
        dma_[0] = dma_[1] = dma_[2] = Dma{};
        dmactl0_ = dmactl1_ = 0, dma_first_ = 0, dma_yield_ = false;
        if (c_.adc12)
            ref_output();
        for (int x = 0; c_.dac12 && x < 2; x++)
            dac_output(x);
        irq_dirty_ = true;
        dirty_ = true;
        update_clocks();
        show(0);
    }

    // ------------------------------------------------------------ the CPU, one MCLK cycle at a time

    void mclk_tick() {
        cycles_++;
        if (clock_out_ & 4)
            pulse(Mclk, mclk_ps_);
        peripherals(kMclk);
        if (dirty_)
            show(0);
        if (busy_ > 0) {
            busy_--;
            return;
        }
        if (c_.dma && dma_step())
            return;
        const int v = pending();
        if (v >= 0 && !hold_ && (v == 14 || r_[2] & GIE)) {
            accept(v);
            return;
        }
        if (r_[2] & CPUOFF) {
            waking_ = false;
            update_clocks();
            return;
        }
        hold_ = false;
        step();
    }

    void step() {
        at_ = r_[0];
        if (stop_before(at_, count_)) // the debugger looks first; the next clock begins it again
            return;
        count_++;
        late_ = false;
        const int cycles = execute();
        busy_ = cycles - 1;
        if (late_)
            show(static_cast<Time>(cycles * mclk_ps_));
        if (r_[2] & CPUOFF) { // goes to sleep after this instruction; an interrupt may wake it at once
            busy_ = 0;
            hold_ = false;
            update_clocks();
            wake();
        }
    }

    int vector(Irq s) const { return c_.vectors[s]; }
    void accept(int v) {
        push(r_[0]);
        push(r_[2]);
        // The flags of a source that has a vector of its own are cleared when it is taken.
        for (int i = 0; i < kIrqs; i++) {
            if (vector(static_cast<Irq>(i)) != v)
                continue;
            switch (i) {
            case IrqNmi: ie1_ &= ~(NMIIFG | OFIFG | ACCVIE); break; // NMIIE, OFIE and ACCVIE
            case IrqCa: cactl1_ &= ~1; break;
            case IrqWdt: ifg1_ &= ~WDTIFG; break;
            case IrqTa1Cc0: ta_[1].cctl[0] &= ~1; break;
            case IrqTa0Cc0: ta_[0].cctl[0] &= ~1; break;
            case IrqUtx0: if (c_.usart) usart_flags(0) &= ~usart_bit(0, true); break;
            case IrqUrx0: if (c_.usart) usart_flags(0) &= ~usart_bit(0, false); break;
            case IrqUtx1: usart_flags(1) &= ~usart_bit(1, true); break;
            case IrqUrx1: usart_flags(1) &= ~usart_bit(1, false); break;
            case IrqAdc: if (c_.adc) adc_ctl0_ &= ~4; break;
            default: break;
            }
        }
        r_[2] &= c_.family == G2 ? SCG0 : 0;
        r_[0] = word(0xffe0 + 2 * v);
        busy_ = 5;
        waking_ = false;
        irq_dirty_ = true;
        update_clocks();
    }

    // The highest vector that asks, as 0 for FFE0h to 15 for FFFEh; -1 if none.
    int pending() {
        if (!irq_dirty_)
            return irq_;
        irq_dirty_ = false;
        int v = -1;
        auto ask = [&](Irq s, bool on) {
            if (on && vector(s) > v)
                v = vector(s);
        };
        ask(IrqNmi, (ifg1_ & ie1_ & NMIIFG) || (fctl3_ & 4 && ie1_ & ACCVIE));
        ask(IrqCa, c_.comparator && (cactl1_ & 3) == 3);
        ask(IrqWdt, wdtctl_ & 0x10 && ifg1_ & ie1_ & WDTIFG);
        auto timer_asks = [&](int t, Irq cc0, Irq other) {
            const Timer &x = ta_[t];
            bool any = (x.ctl & 3) == 3;
            for (int i = 1; i < c_.timer[t].ccrs; i++)
                any |= (x.cctl[i] & 0x11) == 0x11;
            ask(cc0, (x.cctl[0] & 0x11) == 0x11);
            ask(other, any);
        };
        timer_asks(1, IrqTa1Cc0, IrqTa1);
        timer_asks(0, IrqTa0Cc0, IrqTa0);
        for (int n = 0; c_.usart && n < c_.usarts; n++) {
            const std::uint8_t f = usart_flags(n) & usart_enables(n);
            ask(n ? IrqUtx1 : IrqUtx0, f & usart_bit(n, true));
            ask(n ? IrqUrx1 : IrqUrx0, f & usart_bit(n, false));
        }
        if (c_.usci) { // in I2C mode the data flags of USCI_B0 share the transmit vector, its state flags the receive one
            const std::uint8_t f = ifg2_ & ie2_;
            const bool i2c = uc_i2c(1);
            ask(IrqUrx0, f & 1 || (!i2c && f & 4) || (i2c && uc_[1].stat & uc_[1].i2cie & 0x0f));
            ask(IrqUtx0, f & 2 || f & 8 || (i2c && f & 4));
        }
        ask(IrqAdc, (c_.adc && (adc_ctl0_ & 0x0c) == 0x0c) || (c_.adc12 && a12_irq()));
        ask(IrqDma, (c_.dma && dma_irq()) || (c_.dac12 && ((dac_[0].ctl & 0x0c) == 0x0c || (dac_[1].ctl & 0x0c) == 0x0c)));
        ask(IrqUsi, c_.usi && ((usictl1_ & 0x11) == 0x11 || (usictl1_ & 0x22) == 0x22));
        ask(IrqP2, ifg_[1] & ie_[1]);
        ask(IrqP1, ifg_[0] & ie_[0]);
        irq_ = v;
        return v;
    }
    // Something asks for an interrupt: a sleeping CPU wakes up when it may take it.
    void wake() {
        if (!(r_[2] & CPUOFF) || waking_)
            return;
        const int v = pending();
        if (v >= 0 && (v == 14 || r_[2] & GIE)) {
            waking_ = true;
            update_clocks();
        }
    }
    void flagged() {
        irq_dirty_ = true;
        wake();
    }

    // ------------------------------------------------------------ memory

    std::uint16_t word(int a) const {
        a = ram_address(a & 0xfffe);
        return static_cast<std::uint16_t>(mem_[static_cast<std::size_t>(a)] | mem_[static_cast<std::size_t>(a + 1)] << 8);
    }
    // Where the mirror of the RAM at 200h really is.
    int ram_address(int a) const { return c_.mirror && a >= 0x200 && a < 0x200 + c_.mirror ? a - 0x200 + c_.ram_start : a; }
    bool ram(int a) const { return a >= c_.ram_start && a <= c_.ram_end; }

    bool flash(int a) const { return (a >= 0x1000 && a < 0x1100) || a >= c_.flash_start; }

    // What the instructions read and write, which the watchpoints see; the DMA and the ADC use the bus as it is.
    std::uint16_t read(int a, bool byte) {
        const std::uint16_t v = read_unwatched(a, byte);
        touching(0, std::uint64_t(a & 0xffff), byte ? 1 : 2, false, v);
        return v;
    }
    void write(int a, std::uint16_t v, bool byte) {
        touching(0, std::uint64_t(a & 0xffff), byte ? 1 : 2, true, byte ? v & 0xff : v);
        write_unwatched(a, v, byte);
    }
    std::uint16_t read_unwatched(int a, bool byte) {
        a &= 0xffff;
        if (a < 0x100) {
            if (byte)
                return read8(a);
            a &= 0xfffe;
            if (c_.usi && a >= 0x78 && a <= 0x7c) // the USI also takes words
                return static_cast<std::uint16_t>(read8(a) | read8(a + 1) << 8);
            return read8(a);
        }
        if (a < 0x200) {
            const std::uint16_t v = read16(a & 0x1fe);
            return byte ? (a & 1 ? v >> 8 : v & 0xff) : v;
        }
        if (byte)
            return mem_[static_cast<std::size_t>(ram_address(a))];
        return word(a);
    }
    void write_unwatched(int a, std::uint16_t v, bool byte) {
        a &= 0xffff;
        if (a < 0x100) {
            if (byte) {
                write8(a, static_cast<std::uint8_t>(v));
                return;
            }
            a &= 0xfffe;
            write8(a, static_cast<std::uint8_t>(v));
            if (c_.usi && a >= 0x78 && a <= 0x7c)
                write8(a + 1, static_cast<std::uint8_t>(v >> 8));
            return;
        }
        if (a < 0x200) {
            write16(a & 0x1fe, byte ? v & 0xff : v);
            return;
        }
        a = ram_address(a);
        if (ram(a)) {
            if (byte) {
                mem_[static_cast<std::size_t>(a)] = static_cast<std::uint8_t>(v);
            } else {
                mem_[static_cast<std::size_t>(a & 0xfffe)] = static_cast<std::uint8_t>(v);
                mem_[static_cast<std::size_t>((a & 0xfffe) + 1)] = static_cast<std::uint8_t>(v >> 8);
            }
            return;
        }
        if (flash(a))
            flash_write(byte ? a : a & 0xfffe, v, byte);
    }

    std::uint8_t port_in(int port) const {
        std::uint8_t v = 0;
        for (int b = 0; b < 8; b++)
            if (c_.pin[port][b] >= 0 && !analog(port, b) && bit(c_.pin[port][b]))
                v |= 1 << b;
        return v;
    }

    std::uint8_t read8(int a) {
        if (c_.usci && a >= 0x5d && a <= 0x6f)
            return usci_read(a);
        if (c_.adc12 && a >= 0x80 && a < 0x90)
            return a12_.mctl[a - 0x80];
        if (c_.usart && a >= 0x70 && a < 0x70 + 8 * c_.usarts)
            return usart_read((a - 0x70) / 8, a & 7);
        switch (a) {
        case 0x00: return ie1_;
        case 0x01: return ie2_;
        case 0x02: oscillator_fault(); return ifg1_;
        case 0x03: return ifg2_;
        case 0x04: return me1_;
        case 0x05: return me2_;
        case 0x1c: return c_.ports > 3 ? port_in(3) : 0;
        case 0x1d: return out_[3];
        case 0x1e: return dir_[3];
        case 0x1f: return sel_[3];
        case 0x30: return c_.ports > 4 ? port_in(4) : 0;
        case 0x31: return out_[4];
        case 0x32: return dir_[4];
        case 0x33: return sel_[4];
        case 0x34: return c_.ports > 5 ? port_in(5) : 0;
        case 0x35: return out_[5];
        case 0x36: return dir_[5];
        case 0x37: return sel_[5];
        case 0x10: return ren_[2];
        case 0x18: return c_.ports > 2 ? port_in(2) : 0;
        case 0x19: return out_[2];
        case 0x1a: return dir_[2];
        case 0x1b: return sel_[2];
        case 0x20: return port_in(0);
        case 0x21: return out_[0];
        case 0x22: return dir_[0];
        case 0x23: return ifg_[0];
        case 0x24: return ies_[0];
        case 0x25: return ie_[0];
        case 0x26: return sel_[0];
        case 0x27: return ren_[0];
        case 0x28: return port_in(1);
        case 0x29: return out_[1];
        case 0x2a: return dir_[1];
        case 0x2b: return ifg_[1];
        case 0x2c: return ies_[1];
        case 0x2d: return ie_[1];
        case 0x2e: return sel_[1];
        case 0x2f: return ren_[1];
        case 0x41: return sel2_[0];
        case 0x42: return sel2_[1];
        case 0x48: return adc_dtc0_;
        case 0x49: return adc_dtc1_;
        case 0x4a: return adc_ae_;
        case 0x53: oscillator_fault(); return bcsctl3_;
        case 0x56: return dcoctl_;
        case 0x57: return bcsctl1_;
        case 0x58: return bcsctl2_;
        case 0x59: return cactl1_;
        case 0x5a: return static_cast<std::uint8_t>((cactl2_ & 0xfe) | ca_out_);
        case 0x5b: return capd_;
        case 0x78: return usictl0_;
        case 0x79: return usictl1_;
        case 0x7a: return usickctl_;
        case 0x7b: return usicnt_;
        case 0x7c: return static_cast<std::uint8_t>(usisr_);
        case 0x7d: return static_cast<std::uint8_t>(usisr_ >> 8);
        default: return 0;
        }
    }
    void write8(int a, std::uint8_t v) {
        auto port = [&](std::uint8_t &r) {
            r = v;
            dirty_ = true;
            late_ = true;
        };
        if (c_.usci && a >= 0x5d && a <= 0x6f)
            return usci_write(a, v);
        if (c_.adc12 && a >= 0x80 && a < 0x90) {
            if (!(a12_.ctl0 & 2))
                a12_.mctl[a - 0x80] = v;
            return;
        }
        if (c_.usart && a >= 0x70 && a < 0x70 + 8 * c_.usarts)
            return usart_write((a - 0x70) / 8, a & 7, v);
        switch (a) {
        case 0x00: ie1_ = v; flagged(); break;
        case 0x01: ie2_ = v; flagged(); break;
        case 0x02: ifg1_ = v; flagged(); break;
        case 0x03: ifg2_ = v; flagged(); break;
        case 0x04: me1_ = v; usart_mode(0); break;
        case 0x05: me2_ = v; usart_mode(0); usart_mode(1); break;
        case 0x1d: port(out_[3]); break;
        case 0x1e: port(dir_[3]); clock_outputs(); break;
        case 0x1f: port(sel_[3]); clock_outputs(); break;
        case 0x31: port(out_[4]); break;
        case 0x32: port(dir_[4]); clock_outputs(); break;
        case 0x33: port(sel_[4]); clock_outputs(); break;
        case 0x35: port(out_[5]); break;
        case 0x36: port(dir_[5]); break;
        case 0x37: port(sel_[5]); break;
        case 0x10: if (c_.family == G2 && c_.ports > 2) port(ren_[2]); break;
        case 0x19: port(out_[2]); break;
        case 0x1a: port(dir_[2]); break;
        case 0x1b: port(sel_[2]); break;
        case 0x21: port(out_[0]); break;
        case 0x22: port(dir_[0]); clock_outputs(); break;
        case 0x23: ifg_[0] = v; flagged(); break;
        case 0x24: ies_[0] = v; break;
        case 0x25: ie_[0] = v; flagged(); break;
        case 0x26: port(sel_[0]); clock_outputs(); break;
        case 0x27: if (c_.family == G2) port(ren_[0]); break;
        case 0x29: port(out_[1]); break;
        case 0x2a: port(dir_[1]); clock_outputs(); break;
        case 0x2b: ifg_[1] = v; flagged(); break;
        case 0x2c: ies_[1] = v; break;
        case 0x2d: ie_[1] = v; flagged(); break;
        case 0x2e: port(sel_[1]); clock_outputs(); update_clocks(); break;
        case 0x2f: if (c_.family == G2) port(ren_[1]); break;
        case 0x41: if (c_.sel2) port(sel2_[0]); clock_outputs(); break;
        case 0x42: if (c_.sel2) port(sel2_[1]); break;
        case 0x48: adc_dtc0_ = v & 0x0f; break;
        case 0x49: adc_dtc1_ = v; break;
        case 0x4a: port(adc_ae_); break;
        case 0x53: if (c_.family == G2) bcsctl3_ = static_cast<std::uint8_t>((v & 0xfc) | (bcsctl3_ & 3)); update_clocks(); dirty_ = true; break;
        case 0x56: dcoctl_ = v; update_clocks(); break;
        case 0x57: bcsctl1_ = v; update_clocks(); break;
        case 0x58: bcsctl2_ = v; update_clocks(); break;
        case 0x59: if (c_.comparator) cactl1_ = v, compare(), flagged(); break;
        case 0x5a: if (c_.comparator) cactl2_ = v & 0xfe, compare(); break;
        case 0x5b: if (c_.comparator) port(capd_); break;
        case 0x78: usi_ctl0(v); break;
        case 0x79: usictl1_ = v; flagged(); break;
        case 0x7a: usi_clock_control(v); break;
        case 0x7b: usi_count(v); break;
        case 0x7c: usisr_ = static_cast<std::uint16_t>((usisr_ & 0xff00) | v); usi_load(); break;
        case 0x7d: usisr_ = static_cast<std::uint16_t>((usisr_ & 0xff) | v << 8); usi_load(); break;
        default: break;
        }
    }

    std::uint16_t read16(int a) {
        if (c_.multiplier && a >= 0x130 && a < 0x140)
            return mpy_read(a);
        if (c_.adc12 && ((a >= 0x140 && a < 0x160) || (a >= 0x1a0 && a < 0x1aa)))
            return a12_read(a);
        if (c_.dac12 && a >= 0x1c0 && a < 0x1cc)
            return dac_read(a);
        if (c_.dma && (a == 0x122 || a == 0x124 || (a >= 0x1e0 && a < 0x1f8)))
            return dma_read(a);
        if (a >= 0x160 && a < 0x180)
            return timer_read(0, a - 0x160);
        if (a >= 0x180 && a < 0x1a0)
            return c_.timer[1].ccrs ? timer_read(1, a - 0x180) : 0;
        switch (a) {
        case 0x120: return static_cast<std::uint16_t>(0x6900 | wdtctl_);
        case 0x128: return static_cast<std::uint16_t>(0x9600 | fctl1_);
        case 0x12a: return static_cast<std::uint16_t>(0x9600 | fctl2_);
        case 0x12c: return static_cast<std::uint16_t>(0x9600 | fctl3_);
        case 0x11e: return c_.timer[1].ccrs ? taiv(1) : 0;
        case 0x118: return c_.usci ? uc_[1].oa : 0;
        case 0x11a: return c_.usci ? uc_[1].sa : 0;
        case 0x12e: return taiv(0);
        case 0x1b0: return adc_ctl0_;
        case 0x1b2: return static_cast<std::uint16_t>((adc_ctl1_ & ~1) | adc_busy_);
        case 0x1b4: return adc_mem_;
        case 0x1bc: return adc_sa_;
        default: return 0;
        }
    }
    void write16(int a, std::uint16_t v) {
        if (c_.multiplier && a >= 0x130 && a < 0x140)
            return mpy_write(a, v);
        if (c_.adc12 && ((a >= 0x140 && a < 0x160) || (a >= 0x1a0 && a < 0x1aa)))
            return a12_write(a, v);
        if (c_.dac12 && a >= 0x1c0 && a < 0x1cc)
            return dac_write(a, v);
        if (c_.dma && (a == 0x122 || a == 0x124 || (a >= 0x1e0 && a < 0x1f8)))
            return dma_write(a, v);
        if (a >= 0x160 && a < 0x180)
            return timer_write(0, a - 0x160, v);
        if (a >= 0x180 && a < 0x1a0 && c_.timer[1].ccrs)
            return timer_write(1, a - 0x180, v);
        switch (a) {
        case 0x118: uc_[1].oa = v & 0x83ff; break;
        case 0x11a: uc_[1].sa = v & 0x3ff; break;
        case 0x120: wdt_write(v); break;
        case 0x128: case 0x12a: case 0x12c: flash_control(a, v); break;
        case 0x1b0: adc_control0(v); break;
        case 0x1b2: adc_control1(v); break;
        case 0x1bc: adc_sa_ = v & 0xfffe, adc_done_ = 0; break;
        default: break;
        }
    }

    // ------------------------------------------------------------ hardware multiplier

    // Writing OP1 to MPY, MPYS, MAC or MACS chooses the operation; writing OP2 does it. The result is there at once:
    // the chip needs three cycles, and a program that reads it sooner is rare.
    std::uint16_t mpy_read(int a) const {
        switch (a) {
        case 0x138: return mpy_.op2;
        case 0x13a: return static_cast<std::uint16_t>(mpy_.res);
        case 0x13c: return static_cast<std::uint16_t>(mpy_.res >> 16);
        case 0x13e: return mpy_.sumext;
        default: return mpy_.op1;
        }
    }
    void mpy_write(int a, std::uint16_t v) {
        switch (a) {
        case 0x130: case 0x132: case 0x134: case 0x136:
            mpy_.op1 = v, mpy_.mode = (a - 0x130) / 2;
            break;
        case 0x138: {
            mpy_.op2 = v;
            const bool sign = mpy_.mode & 1, mac = mpy_.mode & 2;
            const std::int64_t p = sign ? std::int64_t(std::int16_t(mpy_.op1)) * std::int16_t(v)
                                        : std::int64_t(mpy_.op1) * v;
            if (!mac) {
                mpy_.res = static_cast<std::uint32_t>(p);
                mpy_.sumext = sign && p < 0 ? 0xffff : 0;
            } else if (!sign) {
                const std::uint64_t sum = std::uint64_t(mpy_.res) + std::uint64_t(p);
                mpy_.res = static_cast<std::uint32_t>(sum);
                mpy_.sumext = sum >> 32 ? 1 : 0;
            } else {
                mpy_.res = static_cast<std::uint32_t>(std::int64_t(std::int32_t(mpy_.res)) + p);
                mpy_.sumext = std::int32_t(mpy_.res) < 0 ? 0xffff : 0;
            }
            dma_event(11); // ready for the next operand
            break;
        }
        case 0x13a: mpy_.res = (mpy_.res & 0xffff0000u) | v; break;
        case 0x13c: mpy_.res = (mpy_.res & 0xffffu) | std::uint32_t(v) << 16; break;
        default: break;
        }
    }

    // ------------------------------------------------------------ watchdog

    bool wdt_running() const { return !(wdtctl_ & 0x80); }
    void wdt_write(std::uint16_t v) {
        if (v >> 8 != 0x5a) {
            violation("WDTCTL was written without the password 5Ah");
            return;
        }
        wdtctl_ = static_cast<std::uint8_t>(v & 0xf7);
        if (v & 8)
            wdt_cnt_ = 0;
        flagged();
    }
    void wdt_clock() {
        static const int intervals[4] = {32768, 8192, 512, 64};
        if (++wdt_cnt_ < intervals[wdtctl_ & 3])
            return;
        wdt_cnt_ = 0;
        ifg1_ |= WDTIFG;
        if (wdtctl_ & 0x10) {
            flagged();
            return;
        }
        if (!dog_told_) {
            dog_told_ = true;
            warn("watchdog", "the watchdog reset the chip");
        }
        puc();
    }
    void violation(const char *why) {
        warn("key-violation", why);
        ifg1_ |= WDTIFG;
        puc();
    }

    // ------------------------------------------------------------ flash

    void flash_control(int a, std::uint16_t v) {
        if (v >> 8 != 0xa5) {
            violation("a flash control register was written without the password A5h");
            return;
        }
        if (a == 0x128)
            fctl1_ = v & 0xc6;
        else if (a == 0x12a)
            fctl2_ = static_cast<std::uint8_t>(v);
        else {
            std::uint8_t locka = fctl3_ & 0x40;
            if (c_.family == G2 && v & 0x40)
                locka ^= 0x40;
            fctl3_ = static_cast<std::uint8_t>((v & 0x34) | locka | (fctl3_ & 0x08));
            if (fctl3_ & 4)
                flagged();
        }
    }
    // One clock of the flash timing generator, in picoseconds.
    double ftg_ps() const {
        const int sel = fctl2_ >> 6;
        const double src = sel == 0 ? aclk_ps_ : sel == 1 ? mclk_ps_ : smclk_ps_;
        return src * ((fctl2_ & 0x3f) + 1);
    }
    void flash_busy(int clocks) {
        const double t = ftg_ps();
        if ((t < 1e12 / 476e3 * 0.98 || t > 1e12 / 257e3 * 1.02) && !ftg_told_) {
            ftg_told_ = true;
            warn("flash-clock", "the flash timing generator is not between 257 and 476 kHz");
        }
        busy_ += static_cast<int>(clocks * t / mclk_ps_);
    }
    void flash_write(int a, std::uint16_t v, bool byte) {
        if (fctl3_ & 0x10 || !(fctl1_ & 0x46)) {
            fctl3_ |= 4; // ACCVIFG
            flagged();
            return;
        }
        const bool info_a = c_.family == G2 && a >= 0x10c0 && a < 0x1100;
        if (fctl1_ & 6) {
            if (fctl1_ & 4) { // all of main flash, with ERASE also the information memory
                for (int i = c_.flash_start; i < 0x10000; i++)
                    mem_[static_cast<std::size_t>(i)] = 0xff;
                if (fctl1_ & 2)
                    for (int i = 0x1000; i < 0x1100; i++)
                        if (!(c_.family == G2 && i >= 0x10c0 && fctl3_ & 0x40))
                            mem_[static_cast<std::size_t>(i)] = 0xff;
                flash_busy(c_.family == G2 ? 10593 : 5297);
            } else if (!(info_a && fctl3_ & 0x40)) {
                const int size = a < 0x1100 ? c_.info_segment : 512, first = a & ~(size - 1);
                for (int i = first; i < first + size; i++)
                    mem_[static_cast<std::size_t>(i)] = 0xff;
                flash_busy(c_.family == G2 ? 4819 : 5297);
            }
            fctl1_ &= ~6;
            return;
        }
        if (info_a && fctl3_ & 0x40)
            return;
        mem_[static_cast<std::size_t>(a)] &= static_cast<std::uint8_t>(v);
        if (!byte)
            mem_[static_cast<std::size_t>(a + 1)] &= static_cast<std::uint8_t>(v >> 8);
        flash_busy(c_.family == G2 ? 30 : 35);
    }

    // ------------------------------------------------------------ oscillator fault

    // LFXT1 is in fault while nothing arrives at XIN. OFIFG is set again while the fault lasts.
    void oscillator_fault() {
        bool fault;
        if (c_.family == G2)
            fault = lfxt1s() != 2 && (!crystal_pins() || now() - lf_last_ > 200 * kUs);
        else
            fault = (bcsctl1_ & 0x40 && now() - lf_last_ > 20 * kUs) || // only the fast mode is watched
                    (xt2_on() && now() - xt2_last_ > 20 * kUs);
        if (c_.family == G2)
            bcsctl3_ = static_cast<std::uint8_t>((bcsctl3_ & ~1) | fault);
        if (fault)
            ifg1_ |= OFIFG;
    }

    // ------------------------------------------------------------ ports

    bool analog(int port, int b) const {
        const int at = port * 8 + b;
        if (c_.adc12 && port == 5 && sel_[5] >> b & 1)
            return true;
        if (c_.dac12 && port == 5 && b >= 6 && dac_[b - 6].ctl >> 5 & 7)
            return true;
        for (int i = 0; i < 8; i++)
            if (c_.adc_in[i] == at && adc_ae_ >> i & 1)
                return true;
        return c_.comparator && port == c_.ca_in[0] / 8 && capd_ >> b & 1;
    }
    Fn function(int port, int b) const {
        return c_.sel2 && sel2_[port] >> b & 1 ? c_.out2[port][b] : c_.out[port][b];
    }
    void clock_outputs() {
        clock_out_ = 0;
        for (int port = 0; port < c_.ports; port++)
            for (int b = 0; b < 8; b++)
                if (sel_[port] >> b & 1 && dir_[port] >> b & 1) {
                    if (function(port, b) == Aclk)
                        clock_out_ |= 1;
                    if (function(port, b) == Smclk)
                        clock_out_ |= 2;
                    if (function(port, b) == Mclk)
                        clock_out_ |= 4;
                }
    }

    std::uint64_t look() const {
        std::uint64_t v = 0;
        for (int port = 0; port < c_.ports; port++)
            for (int b = 0; b < 8; b++)
                if (c_.pin[port][b] >= 0 && bit(c_.pin[port][b]))
                    v |= 1ull << (port * 8 + b);
        if (c_.family == G2 && crystal_pins())
            v &= ~0xc000ull;
        return v;
    }

    void edges(std::uint64_t pins, std::uint64_t moved) {
        for (int port = 0; port < 2; port++) {
            const std::uint8_t m = static_cast<std::uint8_t>(moved >> (8 * port)),
                               high = static_cast<std::uint8_t>(pins >> (8 * port));
            const std::uint8_t hit = static_cast<std::uint8_t>(m & ((high & ~ies_[port]) | (~high & ies_[port])));
            if (hit) {
                ifg_[port] |= hit;
                flagged();
            }
        }
        auto is = [&](int at) { return at >= 0 && at < 8 * c_.ports && moved >> at & 1; };
        auto high = [&](int at) { return bool(pins >> at & 1); };
        if (c_.dma && is(c_.dmae0) && high(c_.dmae0))
            dma_event(15);
        for (int t = 0; t < 2; t++) {
            const TimerPins &tp = c_.timer[t];
            if (!tp.ccrs)
                continue;
            // External clocks of Timer_A, on the rising edge.
            const int tassel = ta_[t].ctl >> 8 & 3;
            if ((tassel == 0 && is(tp.taclk) && high(tp.taclk)) || (tassel == 3 && is(tp.inclk) && high(tp.inclk)))
                timer_clock(t);
            for (int i = 0; i < tp.ccrs; i++) {
                const std::uint16_t cc = ta_[t].cctl[i];
                const int in = tp.cci[i][cc >> 12 & 1];
                if (cc >> 13 & 1 || !is(in))
                    continue;
                capture_edge(t, i, high(in));
            }
        }
        if (c_.usi && usictl0_ & 0xe0)
            usi_pins(pins, moved);
        for (int n = 0; c_.usart && n < c_.usarts; n++)
            if (usart_on(n))
                usart_pins(n, pins, moved);
        if (c_.usci)
            usci_pins(pins, moved);
    }

    enum Out : std::uint8_t { Low, High, Open, PullUp, PullDown, Unknown };
    void set(int pin, Out v, Time extra) {
        if (pin < 0 || shown_[static_cast<std::size_t>(pin)] == v)
            return;
        shown_[static_cast<std::size_t>(pin)] = v;
        if (v == PullUp || v == PullDown)
            drive(pin, v == PullUp ? Level::High : Level::Low, port_delay_ + extra, Strength::Weak, DelayMode::Transport);
        else
            drive(pin, v == Low ? Level::Low : v == High ? Level::High : Level::Z, port_delay_ + extra,
                  Strength::Strong, DelayMode::Transport);
    }

    // What one pin shows.
    Out output(int port, int b) const {
        if (analog(port, b))
            return Open;
        const bool sel = sel_[port] >> b & 1, dir = dir_[port] >> b & 1, o = out_[port] >> b & 1;
        auto weak = [&] { return ren_[port] >> b & 1 ? (o ? PullUp : PullDown) : Open; };
        if (c_.usi && port == 0 && b >= 5 && usictl0_ >> b & 1)
            return usi_output(b);
        if (!sel)
            return dir ? (o ? High : Low) : weak();
        if (function(port, b) >= UcaTx) // the USCI sets the direction of its pins
            return usci_output(function(port, b));
        if (!dir)
            return weak();
        switch (function(port, b)) {
        case Ta0: case Ta1: case Ta2: return ta_[0].out[function(port, b) - Ta0] ? High : Low;
        case Tb0: case Tb1: case Tb2: case Tb3: case Tb4: case Tb5: case Tb6:
            return ta_[1].out[function(port, b) - Tb0] ? High : Low;
        case T1a0: case T1a1: case T1a2: return ta_[1].out[function(port, b) - T1a0] ? High : Low;
        case CaOut: return ca_out_ ? High : Low;
        case Utxd: return us_[0].line ? High : Low;
        case Simo: return us_[0].simo ? High : Low;
        case Uclk: return us_[0].clk ? High : Low;
        case Utxd1: return us_[1].line ? High : Low;
        case Simo1: return us_[1].simo ? High : Low;
        case Uclk1: return us_[1].clk ? High : Low;
        case Aclk: case Smclk: case Mclk: return Unknown; // pulsed by the clocks
        default: return Low;
        }
    }
    void show_pin(int port, int b, Time extra) {
        const int pin = c_.pin[port][b];
        if (pin < 0)
            return;
        if (c_.family == G2 && port == 1 && b >= 6 && crystal_pins()) {
            if (b == 7 && !echo_)
                set(pin, Open, extra);
            if (b == 6)
                set(pin, Open, extra);
            return;
        }
        const Out o = output(port, b);
        if (o != Unknown)
            set(pin, o, extra);
        else
            shown_[static_cast<std::size_t>(pin)] = Unknown;
    }
    void show(Time extra) {
        dirty_ = false;
        for (int port = 0; port < c_.ports; port++)
            for (int b = 0; b < 8; b++)
                show_pin(port, b, extra);
    }
    void show_fn(Fn what, Time extra = 0) {
        for (int port = 0; port < c_.ports; port++)
            for (int b = 0; b < 8; b++)
                if (sel_[port] >> b & 1 && (dir_[port] >> b & 1 || what >= UcaTx) && function(port, b) == what)
                    show_pin(port, b, extra);
    }

    // ------------------------------------------------------------ Timer_A and Timer_B
    //
    // Timer_B is the second timer of the F16x, at the place of Timer1_A. It differs in this: it compares with
    // latches that take TBCCRx at once or at the events CLLD chooses, its counter may be 8, 10, 12 or 16 bits long,
    // and its capture/compare control has no SCCI.

    int timer_source(int t) const {
        const int s = ta_[t].ctl >> 8 & 3;
        return !(ta_[t].ctl & 0x30) ? 0 : s == 1 ? kAclk : s == 2 ? kSmclk : 0;
    }
    bool is_b(int t) const { return t == 1 && c_.timer_b; }
    // The largest count: that of the counter length of Timer_B.
    std::uint16_t timer_max(int t) const {
        static const std::uint16_t max[4] = {0xffff, 0x0fff, 0x03ff, 0x00ff};
        return is_b(t) ? max[ta_[t].ctl >> 11 & 3] : 0xffff;
    }
    void timer_clock(int t) {
        Timer &x = ta_[t];
        std::uint16_t &tactl_ = x.ctl, &tar_ = x.r, *cctl_ = x.cctl, *ccr_ = is_b(t) ? x.cl : x.ccr;
        bool &ta_down_ = x.down, *ta_out_ = x.out;
        const int mc = tactl_ >> 4 & 3;
        if (!mc || (mc != 2 && !ccr_[0]) || ++x.div < 1 << (tactl_ >> 6 & 3))
            return;
        x.div = 0;
        bool top = false, zero = false;
        switch (mc) {
        case 1:
            if (tar_ >= ccr_[0]) {
                tar_ = 0;
                zero = true;
            } else if (++tar_ == ccr_[0]) {
                top = true;
            }
            break;
        case 2:
            tar_ = static_cast<std::uint16_t>((tar_ + 1) & timer_max(t));
            if (tar_ == 0)
                zero = true;
            break;
        default:
            if (ta_down_) {
                if (tar_ == 0 || --tar_ == 0) {
                    ta_down_ = false;
                    zero = true;
                }
            } else if (tar_ >= ccr_[0]) {
                ta_down_ = true;
                --tar_;
            } else if (++tar_ == ccr_[0]) {
                top = true;
            }
            break;
        }
        bool any = zero;
        if (zero)
            tactl_ |= 1;
        // Compare: CCIFG and the output units.
        for (int i = 0; i < c_.timer[t].ccrs; i++) {
            if (cctl_[i] & 0x100)
                continue;
            const bool equ = i == 0 ? (mc == 2 ? tar_ == ccr_[0] : top) : tar_ == ccr_[i];
            if (equ) {
                cctl_[i] |= 1, any = true;
                timer_dma(t, i);
            }
            const int mode = cctl_[i] >> 5 & 7;
            bool o = ta_out_[i];
            if (equ) {
                if (mode == 1 || mode == 3) o = true;
                else if (mode == 5 || mode == 7) o = false;
                else if (mode == 2 || mode == 4 || mode == 6) o = !o;
            }
            if (i > 0 && (mc == 2 ? tar_ == ccr_[0] : top)) {
                if (mode == 2 || mode == 3) o = false;
                else if (mode == 6 || mode == 7) o = true;
            }
            if (o != ta_out_[i]) {
                ta_out_[i] = o;
                out_changed(t, i);
            }
        }
        if (is_b(t))
            for (int i = 0; i < c_.timer[t].ccrs; i++) {
                // CLLD: when the latch takes TBCCRx; 0 is at once, when it is written.
                const int clld = cctl_[i] >> 9 & 3;
                if ((clld == 1 && tar_ == 0) || (clld == 2 && (tar_ == 0 || (mc == 3 && top))) ||
                    (clld == 3 && tar_ == x.cl[i]))
                    x.cl[i] = x.ccr[i];
            }
        if (any)
            flagged();
    }
    Fn timer_fn(int t, int i) const { return static_cast<Fn>((is_b(t) ? Tb0 : t ? T1a0 : Ta0) + i); }
    void timer_dma(int t, int i) {
        if (i == 2)
            dma_event(t ? 2 : 1);
        else if (i == 0)
            dma_event(t ? 8 : 7);
    }
    void out_changed(int t, int i) {
        show_fn(timer_fn(t, i));
        if (c_.adc12)
            a12_sample_input();
        if (c_.dac12)
            dac_timer(t, i);
        if (t)
            return; // the ADC10 and the USI follow Timer0_A only
        const bool *ta_out_ = ta_[0].out;
        if (c_.adc && adc_ctl0_ & 2 && ta_out_[i]) { // a sample-and-hold trigger
            static const int shs_of[3] = {2, 1, 3};
            if ((adc_ctl1_ >> 10 & 3) == shs_of[i])
                adc_trigger();
        }
        if (c_.usi && (usickctl_ >> 2 & 7) == 5 + i && usictl0_ & 8 && !(usictl0_ & 1) && (usi_phase_ || (!(usictl1_ & 1) && usicnt_ & 0x1f)))
            usi_edge();
    }
    // The capture input as CCI shows it.
    bool cci(int t, int i) const {
        const std::uint16_t cc = ta_[t].cctl[i];
        switch (cc >> 12 & 3) {
        case 2: return false;
        case 3: return true;
        default: {
            const int in = c_.timer[t].cci[i][cc >> 12 & 1];
            if (in == kAclkIn)
                return false;
            if (in == kCaOutIn)
                return ca_out_;
            if (in < 0 || in >= 8 * c_.ports)
                return false;
            const int pin = c_.pin[in / 8][in % 8];
            return pin >= 0 && bit(pin);
        }
        }
    }
    void capture_edge(int t, int i, bool rising) {
        std::uint16_t *cctl_ = ta_[t].cctl;
        const int cm = cctl_[i] >> 14 & 3;
        if (!(cctl_[i] & 0x100) || !cm || (cm == 1 && !rising) || (cm == 2 && rising))
            return;
        if (cctl_[i] & 1)
            cctl_[i] |= 2; // COV
        ta_[t].ccr[i] = ta_[t].r;
        cctl_[i] |= 1;
        timer_dma(t, i);
        flagged();
    }
    // The capture inputs that are not pins: ACLK and the output of the comparator.
    void timer_inner_capture(int which, bool rising) {
        for (int t = 0; t < 2; t++)
            for (int i = 0; i < c_.timer[t].ccrs; i++) {
                const std::uint16_t cc = ta_[t].cctl[i];
                if ((cc >> 12 & 3) < 2 && c_.timer[t].cci[i][cc >> 12 & 1] == which)
                    capture_edge(t, i, rising);
            }
    }
    // The registers of Timer0_A at 160h and of Timer1_A at 180h, as an offset from there.
    std::uint16_t timer_read(int t, int at) {
        Timer &x = ta_[t];
        const int n = c_.timer[t].ccrs;
        if (at == 0)
            return x.ctl;
        if (at == 0x10)
            return x.r;
        if (at >= 2 && at < 2 + 2 * n) {
            const std::uint16_t bits = is_b(t) ? 0x008 : 0x408; // CCI, and SCCI on Timer_A
            return static_cast<std::uint16_t>((x.cctl[at / 2 - 1] & ~bits) | (cci(t, at / 2 - 1) ? bits : 0));
        }
        if (at >= 0x12 && at < 0x12 + 2 * n)
            return x.ccr[(at - 0x12) / 2];
        return 0;
    }
    void timer_write(int t, int at, std::uint16_t v) {
        Timer &x = ta_[t];
        const int n = c_.timer[t].ccrs;
        if (at == 0) {
            x.ctl = static_cast<std::uint16_t>(v & ~4);
            if (v & 4)
                x.r = 0, x.div = 0, x.down = false;
            flagged();
        } else if (at == 0x10) {
            x.r = v;
        } else if (at >= 2 && at < 2 + 2 * n) {
            const int i = at / 2 - 1;
            x.cctl[i] = static_cast<std::uint16_t>(v & ~(is_b(t) ? 0x008 : 0x408));
            if (!(v >> 5 & 7) && x.out[i] != bool(v & 4)) {
                x.out[i] = v & 4;
                out_changed(t, i);
            }
            flagged();
        } else if (at >= 0x12 && at < 0x12 + 2 * n) {
            const int i = (at - 0x12) / 2;
            x.ccr[i] = v;
            if (!(x.cctl[i] >> 9 & 3)) // CLLD = 0, or Timer_A, whose latch follows at once
                x.cl[i] = v;
        }
    }
    std::uint16_t taiv(int t) {
        std::uint16_t &tactl_ = ta_[t].ctl, *cctl_ = ta_[t].cctl;
        for (int i = 1; i < c_.timer[t].ccrs; i++)
            if ((cctl_[i] & 0x11) == 0x11) {
                cctl_[i] &= ~1;
                irq_dirty_ = true;
                return static_cast<std::uint16_t>(2 * i);
            }
        if ((tactl_ & 3) == 3) {
            tactl_ &= ~1;
            irq_dirty_ = true;
            return is_b(t) ? 14 : 10;
        }
        return 0;
    }

    // ------------------------------------------------------------ ADC10

    int adc_ssel() const { return adc_ctl1_ >> 3 & 3; }
    int adc_source() const {
        static const int s[4] = {0, kAclk, kMclk, kSmclk};
        return s[adc_ssel()];
    }
    void adc_control0(std::uint16_t v) {
        if (adc_ctl0_ & 2) // SREF to ADC10ON change only while ENC is clear
            v = static_cast<std::uint16_t>((adc_ctl0_ & 0xfff0) | (v & 0x000f));
        adc_ctl0_ = static_cast<std::uint16_t>(v & ~1);
        if (!(v & 2) && (adc_ctl1_ >> 1 & 3) == 0)
            adc_busy_ = false;
        if (!(v & 2))
            adc_sequence_ = false;
        if (!(v & 0x10))
            adc_busy_ = false;
        if (v & 1 && v & 2 && !(adc_ctl1_ & 0x0c00))
            adc_trigger();
        flagged();
    }
    void adc_control1(std::uint16_t v) {
        if (adc_ctl0_ & 2)
            return;
        adc_ctl1_ = static_cast<std::uint16_t>(v & ~1);
    }
    void adc_trigger() {
        if (adc_busy_ || !(adc_ctl0_ & 0x10) || !(adc_ctl0_ & 2))
            return;
        if (!adc_sequence_)
            adc_channel_ = adc_ctl1_ >> 12;
        adc_sequence_ = true;
        start_conversion();
    }
    void start_conversion() {
        static const int sht[4] = {4, 8, 16, 64};
        adc_busy_ = true;
        adc_left_ = sht[adc_ctl0_ >> 11 & 3] + 13;
        adc_count_ = 0;
        adc_osc_start();
    }
    bool adc_osc_wanted() const { return (adc_busy_ && adc_ssel() == 0) || (c_.adc12 && a12_.busy && !a12_source()); }
    void adc_osc_start() {
        if (adc_osc_wanted() && !adc_osc_pending_) {
            adc_osc_pending_ = true;
            schedule(kAdcOscPeriod, kAdcOsc);
        }
    }
    void adc_clock() {
        if (++adc_count_ < (adc_ctl1_ >> 5 & 7) + 1)
            return;
        adc_count_ = 0;
        if (--adc_left_ == 13)
            adc_value_ = convert(adc_channel_);
        if (adc_left_ > 0)
            return;
        converted();
    }
    double vcc() const {
        const double v = voltage(c_.vcc) - voltage(c_.gnd);
        return std::isnan(v) ? 3.0 : v;
    }
    double pin_volts(int at) const {
        if (at < 0)
            return NAN;
        const int pin = c_.pin[at / 8][at % 8];
        return pin < 0 ? NAN : voltage(pin);
    }
    std::uint16_t convert(int ch) {
        const bool ref = adc_ctl0_ & 0x20;
        const double vref = adc_ctl0_ & 0x40 ? 2.5 : 1.5;
        if ((adc_ctl0_ >> 13 & 1) && !ref && !ref_told_) {
            ref_told_ = true;
            warn("adc-reference", "the ADC10 uses VREF+ but REFON is clear");
        }
        const int sref = adc_ctl0_ >> 13;
        double hi, lo = 0;
        switch (sref & 3) {
        case 0: hi = vcc(); break;
        case 1: hi = vref; break;
        default: hi = pin_volts(c_.vref_plus); break;
        }
        if (sref & 4)
            lo = pin_volts(c_.vref_minus);
        double v;
        if (ch < 8) v = pin_volts(c_.adc_in[ch]);
        else if (ch == 8) v = pin_volts(c_.vref_plus);
        else if (ch == 9) v = pin_volts(c_.vref_minus);
        else if (ch == 10) v = 0.986 + 0.00355 * 25; // the temperature sensor at 25 degrees
        else v = vcc() / 2;
        int n;
        if (std::isnan(v) || std::isnan(hi) || std::isnan(lo) || hi <= lo)
            n = static_cast<int>(random() & 1023);
        else
            n = static_cast<int>(std::clamp(std::floor((v - lo) / (hi - lo) * 1023 + 0.5), 0.0, 1023.0));
        if (adc_ctl1_ & 0x200)
            return static_cast<std::uint16_t>((n - 512) << 6);
        return static_cast<std::uint16_t>(n);
    }
    void converted() {
        adc_busy_ = false;
        adc_mem_ = adc_value_;
        const int conseq = adc_ctl1_ >> 1 & 3;
        bool done = true;
        if (adc_dtc1_) {
            const int at = adc_sa_ + 2 * adc_done_;
            write_unwatched(at, adc_mem_, false);
            done = ++adc_done_ >= adc_dtc1_;
            if (done)
                adc_done_ = 0;
        }
        const bool sequence = conseq & 1, repeat = conseq & 2;
        const bool last_channel = !sequence || adc_channel_ == 0;
        if (done)
            adc_ctl0_ |= 4;
        flagged();
        if (sequence)
            adc_channel_ = last_channel ? adc_ctl1_ >> 12 : adc_channel_ - 1;
        adc_sequence_ = adc_ctl0_ & 2 && (!last_channel || repeat);
        // With MSC the next conversion follows at once; otherwise it waits for the next trigger.
        if (adc_sequence_ && adc_ctl0_ & 0x80)
            start_conversion();
    }

    // ------------------------------------------------------------ ADC12 of the F16x
    //
    // The sample input SHI (ADC12SC, TA1, TB0 or TB1, inverted by ISSH) starts a sample on its rising edge. With SHP
    // the sampling timer holds the sample for SHTx clocks; without it the sample lasts while SHI is high. Then
    // 13 clocks convert it into ADC12MEMx, whose ADC12MCTLx chooses the channel and the references.

    struct Adc12 {
        std::uint16_t ctl0 = 0, ctl1 = 0, ifg = 0, ie = 0, mem[16] = {};
        std::uint8_t mctl[16] = {};
        bool ov = false, tov = false; // ADC12MEMx overflow and conversion time overflow
        bool busy = false;            // sampling or converting
        bool holding = false;         // sampling until SHI falls
        bool sequence = false;        // a sequence or repeated conversions go on
        bool shi = false;
        int at = 0, left = 0, count = 0;
        std::uint16_t value = 0;
    };
    Adc12 a12_;
    bool a12_ref_told_ = false;

    int a12_source() const {
        static const int s[4] = {0, kAclk, kMclk, kSmclk};
        return s[a12_.ctl1 >> 3 & 3];
    }
    bool a12_irq() const {
        return (a12_.ifg & a12_.ie) || (a12_.ov && a12_.ctl0 & 8) || (a12_.tov && a12_.ctl0 & 4);
    }
    std::uint16_t a12_read(int a) {
        if (a < 0x160) {
            const int i = (a - 0x140) / 2;
            if (a12_.ifg >> i & 1) {
                a12_.ifg &= static_cast<std::uint16_t>(~(1u << i));
                irq_dirty_ = true;
            }
            return a12_.mem[i];
        }
        switch (a) {
        case 0x1a0: return a12_.ctl0;
        case 0x1a2: return static_cast<std::uint16_t>(a12_.ctl1 | (a12_.busy || (a12_.sequence && a12_.ctl1 & 2)));
        case 0x1a4: return a12_.ifg;
        case 0x1a6: return a12_.ie;
        default: { // ADC12IV: reading it clears the overflows, not the flags of ADC12MEMx
            irq_dirty_ = true;
            if (a12_.ov && a12_.ctl0 & 8) {
                a12_.ov = false;
                return 2;
            }
            if (a12_.tov && a12_.ctl0 & 4) {
                a12_.tov = false;
                return 4;
            }
            for (int i = 0; i < 16; i++)
                if ((a12_.ifg & a12_.ie) >> i & 1)
                    return static_cast<std::uint16_t>(6 + 2 * i);
            return 0;
        }
        }
    }
    void a12_write(int a, std::uint16_t v) {
        Adc12 &d = a12_;
        if (a < 0x160) {
            d.mem[(a - 0x140) / 2] = v & 0x0fff;
            return;
        }
        switch (a) {
        case 0x1a0: {
            if (d.ctl0 & 2) // SHTx, MSC, REF2_5V and REFON change only while ENC is clear
                v = static_cast<std::uint16_t>((d.ctl0 & 0xffe0) | (v & 0x001f));
            d.ctl0 = v;
            if (!(v & 0x10) || (!(v & 2) && !(d.ctl1 & 6))) // off, or ENC cleared in single conversion: it stops
                d.busy = d.holding = d.sequence = false;
            ref_output();
            a12_sample_input();
            if (d.ctl1 & 0x200 && d.ctl0 & 1) { // with SHP ADC12SC clears itself
                d.ctl0 &= ~1;
                a12_sample_input();
            }
            flagged();
            break;
        }
        case 0x1a2:
            if (!(d.ctl0 & 2))
                d.ctl1 = v & 0xfffe;
            break;
        case 0x1a4: d.ifg = v; flagged(); break;
        case 0x1a6: d.ie = v; flagged(); break;
        default: break;
        }
    }
    void a12_sample_input() {
        bool shi;
        switch (a12_.ctl1 >> 10 & 3) {
        case 0: shi = a12_.ctl0 & 1; break;
        case 1: shi = ta_[0].out[1]; break;
        case 2: shi = c_.timer_b && ta_[1].out[0]; break;
        default: shi = c_.timer_b && ta_[1].out[1]; break;
        }
        shi ^= bool(a12_.ctl1 & 0x100);
        if (shi == a12_.shi)
            return;
        a12_.shi = shi;
        if (shi)
            a12_trigger();
        else if (a12_.holding) { // the end of an extended sample
            a12_.holding = false;
            a12_.value = a12_convert(a12_.at);
            a12_.left = 13, a12_.count = 0;
        }
    }
    void a12_trigger() {
        if ((a12_.ctl0 & 0x12) != 0x12) // ENC and ADC12ON
            return;
        if (a12_.busy) {
            a12_.tov = true;
            flagged();
            return;
        }
        if (!a12_.sequence)
            a12_.at = a12_.ctl1 >> 12;
        a12_.sequence = true;
        a12_start(!(a12_.ctl1 & 0x200));
    }
    void a12_start(bool extended) {
        static const int sht[16] = {4, 8, 16, 32, 64, 96, 128, 192, 256, 384, 512, 768, 1024, 1024, 1024, 1024};
        a12_.busy = true, a12_.holding = extended, a12_.count = 0;
        a12_.left = extended ? 0 : sht[a12_.ctl0 >> (a12_.at < 8 ? 8 : 12) & 15] + 13;
        adc_osc_start();
    }
    void a12_clock() {
        if (a12_.holding || ++a12_.count < (a12_.ctl1 >> 5 & 7) + 1)
            return;
        a12_.count = 0;
        if (--a12_.left == 13)
            a12_.value = a12_convert(a12_.at);
        if (a12_.left > 0)
            return;
        Adc12 &d = a12_;
        d.busy = false;
        const int at = d.at, conseq = d.ctl1 >> 1 & 3;
        if (d.ifg >> at & 1)
            d.ov = true;
        d.mem[at] = d.value;
        d.ifg |= static_cast<std::uint16_t>(1u << at);
        const bool sequence = conseq & 1, repeat = conseq & 2, last = !sequence || d.mctl[at] & 0x80;
        if (sequence)
            d.at = last ? d.ctl1 >> 12 : (at + 1) & 15;
        // A sequence goes on to its end; repeated conversions go on while ENC is set.
        d.sequence = !last || (repeat && d.ctl0 & 2);
        if (last)
            dma_event(6);
        flagged();
        if (d.sequence && d.ctl0 & 0x80 && d.ctl1 & 0x200) // MSC: the next one at once
            a12_start(false);
    }
    double analog_volts(int pin) const {
        if (pin < 0)
            return NAN;
        return voltage(pin) - (c_.avss >= 0 ? voltage(c_.avss) : 0.0);
    }
    double avcc() const {
        const double v = c_.avcc >= 0 ? analog_volts(c_.avcc) : vcc();
        return std::isnan(v) ? 3.0 : v;
    }
    bool ref_on() const { return a12_.ctl0 & 0x20; }
    double vref() const { return a12_.ctl0 & 0x40 ? 2.5 : 1.5; }
    // REFON puts the reference on VREF+, through the inner switches REF15 and REF25.
    void ref_output() {
        if (c_.analog_pins < 0)
            return;
        drive(c_.analog_pins, ref_on() && !(a12_.ctl0 & 0x40), port_delay_);
        drive(c_.analog_pins + 1, ref_on() && a12_.ctl0 & 0x40, port_delay_);
    }
    std::uint16_t a12_convert(int at) {
        const int sref = a12_.mctl[at] >> 4 & 7, ch = a12_.mctl[at] & 15;
        if ((sref & 3) == 1 && !ref_on() && !a12_ref_told_) {
            a12_ref_told_ = true;
            warn("adc-reference", "the ADC12 uses VREF+ but REFON is clear");
        }
        const double hi = (sref & 3) == 0 ? avcc() : (sref & 3) == 1 ? vref() : analog_volts(c_.veref);
        const double lo = sref & 4 ? analog_volts(c_.vrefm) : 0;
        double v;
        if (ch < 8) v = analog_volts(c_.adc_in[ch] < 0 ? -1 : c_.pin[c_.adc_in[ch] / 8][c_.adc_in[ch] % 8]);
        else if (ch == 8) v = analog_volts(c_.veref);
        else if (ch == 9) v = analog_volts(c_.vrefm);
        else if (ch == 10) v = 0.986 + 0.00355 * 25; // the temperature sensor at 25 degrees
        else v = avcc() / 2;
        if (std::isnan(v) || std::isnan(hi) || std::isnan(lo) || hi <= lo)
            return static_cast<std::uint16_t>(random() & 4095);
        return static_cast<std::uint16_t>(std::clamp(std::floor((v - lo) / (hi - lo) * 4095 + 0.5), 0.0, 4095.0));
    }

    // ------------------------------------------------------------ DAC12 of the F16x
    //
    // Each DAC12 is a divider of binary weighted switches in the module.json: bit i of the code joins the middle to
    // the buffered reference or to AVSS through 2^(11-i) kilohms, and a buffer with a gain of 1 or 3 drives the pin. The code
    // reaches the ladder when the latch takes DAC12_xDAT: at once, or at the trigger DAC12LSELx chooses.

    struct Dac {
        std::uint16_t ctl = 0, dat = 0, latch = 0;
        bool fresh = false; // DAC12_xDAT written since the last latch, for the group
    };
    Dac dac_[2];
    bool dac_range_told_ = false, dac_known_[2] = {};
    std::uint32_t dac_switches_[2] = {};
    // The inner pins of DAC12_x: 12 bits to the reference, 12 to AVSS, then the switches below.
    enum { kDacLow = 12, kDacInt = 24, kDacExt, kDacGain1, kDacGain3, kDacOn, kDacZero, kDacPins };
    int dac_pin(int x, int k) const { return c_.analog_pins + 2 + kDacPins * x + k; }

    std::uint16_t dac_read(int a) const {
        const int x = (a >> 1) & 1;
        return a < 0x1c8 ? dac_[x].ctl : dac_[x].dat;
    }
    void dac_write(int a, std::uint16_t v, bool by_dma = false) {
        if (a >= 0x1c4 && a < 0x1c8)
            return;
        const int x = (a >> 1) & 1;
        Dac &d = dac_[x];
        if (a < 0x1c4) {
            d.ctl = v & 0x7dff; // CALON: the calibration is done at once
            dac_output(x);
            flagged();
            return;
        }
        d.dat = v & 0x0fff;
        d.fresh = true;
        if (by_dma)
            d.ctl &= ~4;
        const int lsel = d.ctl >> 10 & 3;
        if (dac_[0].ctl & 1) { // grouped: DAC12_1 chooses the trigger for both
            if ((dac_[1].ctl >> 10 & 3) == 1)
                dac_group();
        } else if (lsel == 0) {
            d.latch = d.dat, d.fresh = false;
            dac_output(x);
        } else if (lsel == 1 && d.ctl & 2) {
            dac_latch(x);
        }
    }
    void dac_latch(int x) {
        Dac &d = dac_[x];
        d.latch = d.dat, d.fresh = false;
        d.ctl |= 4; // DAC12IFG
        dac_output(x);
        if (x == 0)
            dma_event(5);
        flagged();
    }
    // A group updates when both are enabled, both have a trigger and both DAC12_xDAT have been written.
    void dac_group() {
        if ((dac_[0].ctl & dac_[1].ctl & 2) && dac_[0].ctl & 0xc00 && dac_[1].ctl & 0xc00 && dac_[0].fresh &&
            dac_[1].fresh) {
            dac_latch(0);
            dac_latch(1);
        }
    }
    void dac_timer(int t, int i) {
        const int lsel = t == 0 && i == 1 && ta_[0].out[1] ? 2 : c_.timer_b && t == 1 && i == 2 && ta_[1].out[2] ? 3 : 0;
        if (!lsel)
            return;
        if (dac_[0].ctl & 1) {
            if ((dac_[1].ctl >> 10 & 3) == lsel)
                dac_group();
            return;
        }
        for (int x = 0; x < 2; x++)
            if ((dac_[x].ctl >> 10 & 3) == lsel && dac_[x].ctl & 2)
                dac_latch(x);
    }
    void dac_output(int x) {
        const Dac &d = dac_[x];
        const int amp = d.ctl >> 5 & 7;
        const bool twos = d.ctl & 0x10, eight = d.ctl & 0x1000, ext = d.ctl & 0x4000, unity = d.ctl & 0x100;
        const int code = eight ? ((d.latch & 0xff) ^ (twos ? 0x80 : 0)) << 4 : (d.latch ^ (twos ? 0x800 : 0)) & 0xfff;
        const bool on = amp >= 2;
        const std::uint32_t bits = on ? static_cast<std::uint32_t>(code) : 0;
        std::uint32_t want = bits | (~bits & 0xfff) << kDacLow;
        want |= std::uint32_t(on && !ext) << kDacInt | std::uint32_t(on && ext) << kDacExt;
        want |= std::uint32_t(on && unity) << kDacGain1 | std::uint32_t(on && !unity) << kDacGain3;
        want |= std::uint32_t(on) << kDacOn | std::uint32_t(amp == 1) << kDacZero;
        // Only the switches that change: each one makes the analog engine solve again.
        const std::uint32_t change = dac_known_[x] ? want ^ dac_switches_[x] : (1u << kDacPins) - 1;
        for (int k = 0; k < kDacPins; k++)
            if (change >> k & 1)
                drive(dac_pin(x, k), bool(want >> k & 1), port_delay_);
        dac_switches_[x] = want, dac_known_[x] = true;
        dirty_ = true; // the pin is the DAC's while DAC12AMPx > 0
        if (on && !dac_range_told_) {
            const double ref = ext ? analog_volts(c_.veref) : ref_on() ? vref() : 0;
            if (ref * (unity ? 1 : 3) * code / 4096 > avcc() + 0.05) {
                dac_range_told_ = true;
                warn("dac-range", "the DAC12 output would be above AVCC, which the chip cannot reach");
            }
        }
    }

    // ------------------------------------------------------------ DMA controller of the F16x
    //
    // A transfer takes place at the next instruction boundary after its trigger, as with DMAONFETCH; each byte or
    // word holds the CPU for 3 cycles of MCLK, which runs for it while the CPU sleeps.

    struct Dma {
        std::uint16_t ctl = 0, sa = 0, da = 0, sz = 0;
        std::uint16_t src = 0, dst = 0, size = 0; // the working addresses and the size to reload
        bool want = false, started = false;
        int burst = 0;
    };
    Dma dma_[3];
    std::uint16_t dmactl0_ = 0, dmactl1_ = 0;
    int dma_first_ = 0;
    bool dma_yield_ = false, dma_nmi_told_ = false;

    int dma_tsel(int ch) const { return dmactl0_ >> (4 * ch) & 15; }
    bool dma_wanted() const { return c_.dma && (dma_[0].want || dma_[1].want || dma_[2].want); }
    bool dma_irq() const {
        for (const Dma &d : dma_)
            if ((d.ctl & 0x0c) == 0x0c)
                return true;
        return false;
    }
    // A trigger does nothing while the interrupt of its flag is enabled.
    bool dma_masked(int tsel) const {
        switch (tsel) {
        case 1: return ta_[0].cctl[2] & 0x10;
        case 2: return ta_[1].cctl[2] & 0x10;
        case 3: return usart_enables(0) & usart_bit(0, false);
        case 4: return usart_enables(0) & usart_bit(0, true);
        case 5: return dac_[0].ctl & 8;
        case 7: return ta_[0].cctl[0] & 0x10;
        case 8: return ta_[1].cctl[0] & 0x10;
        case 9: return usart_enables(1) & usart_bit(1, false);
        case 10: return usart_enables(1) & usart_bit(1, true);
        default: return false;
        }
    }
    // The flag that triggered a transfer is cleared when the transfer starts.
    void dma_clear(int tsel) {
        switch (tsel) {
        case 1: ta_[0].cctl[2] &= ~1; break;
        case 2: ta_[1].cctl[2] &= ~1; break;
        case 3: usart_flag(0, false, false); break;
        case 4: usart_flag(0, true, false); break;
        case 5: dac_[0].ctl &= ~4; break;
        case 7: ta_[0].cctl[0] &= ~1; break;
        case 8: ta_[1].cctl[0] &= ~1; break;
        case 9: usart_flag(1, false, false); break;
        case 10: usart_flag(1, true, false); break;
        default: return;
        }
        irq_dirty_ = true;
    }
    void dma_event(int tsel) {
        if (!c_.dma || dma_masked(tsel))
            return;
        for (int ch = 0; ch < 3; ch++)
            if (dma_[ch].ctl & 0x10 && dma_tsel(ch) == tsel)
                dma_want(ch);
    }
    void dma_want(int ch) {
        dma_[ch].want = true;
        if (r_[2] & CPUOFF)
            update_clocks();
    }
    bool dmae0_high() const { return c_.dmae0 >= 0 && pin_high(c_.dmae0); }
    std::uint16_t dma_read(int a) const {
        if (a == 0x122)
            return dmactl0_;
        if (a == 0x124)
            return dmactl1_;
        const Dma &d = dma_[(a - 0x1e0) / 8];
        switch (a & 6) {
        case 0: return d.ctl;
        case 2: return d.sa;
        case 4: return d.da;
        default: return d.sz;
        }
    }
    void dma_write(int a, std::uint16_t v) {
        if (a == 0x122) {
            dmactl0_ = v & 0x0fff;
            return;
        }
        if (a == 0x124) {
            dmactl1_ = v & 7;
            if (v & 1 && !dma_nmi_told_) {
                dma_nmi_told_ = true;
                warn("not-simulated", "ENNMI: an NMI does not stop a DMA transfer here");
            }
            return;
        }
        const int ch = (a - 0x1e0) / 8;
        Dma &d = dma_[ch];
        switch (a & 6) {
        case 0: {
            const bool was = d.ctl & 0x10;
            d.ctl = v & 0x7ffe;
            if (!(v & 0x10)) {
                d.want = d.started = false, d.burst = 0;
            } else if (!was) {
                d.src = d.sa, d.dst = d.da, d.size = d.sz;
                d.started = false, d.burst = 0;
                if (d.ctl & 0x20 && dma_tsel(ch) == 15 && dmae0_high())
                    dma_want(ch);
            }
            if (v & 1 && v & 0x10 && dma_tsel(ch) == 0) // DMAREQ
                dma_want(ch);
            flagged();
            break;
        }
        case 2: d.sa = v; break;
        case 4: d.da = v; break;
        default: d.sz = v; break;
        }
    }
    // One byte or word of the channel that comes first; false when none wants one.
    bool dma_step() {
        if (dma_yield_) { // a burst lets the CPU run between its groups of four
            dma_yield_ = false;
            return false;
        }
        int ch = -1;
        for (int k = 0; k < 3 && ch < 0; k++)
            if (dma_[(dma_first_ + k) % 3].want)
                ch = (dma_first_ + k) % 3;
        if (ch < 0)
            return false;
        Dma &d = dma_[ch];
        const int dt = d.ctl >> 12 & 7, tsel = dma_tsel(ch);
        const bool level = d.ctl & 0x20 && tsel == 15, block = dt & 3, burst = dt & 2, repeat = dt & 4;
        if (level && !dmae0_high()) { // waits where it is until DMAE0 is high again
            d.want = false;
            return false;
        }
        if (!(d.ctl & 0x10) || !d.sz) {
            d.want = false;
            return false;
        }
        if (!d.started) {
            d.started = true;
            dma_clear(tsel);
        }
        const bool sb = d.ctl & 0x40, db = d.ctl & 0x80;
        std::uint16_t v = read_unwatched(d.src, sb);
        if (db)
            v &= 0xff;
        if (d.dst >= 0x1c8 && d.dst < 0x1cc && c_.dac12)
            dac_write(d.dst & 0x1fe, v, true);
        else
            write_unwatched(d.dst, v, db);
        auto step = [](std::uint16_t &at, int mode, bool byte) {
            if (mode == 2)
                at = static_cast<std::uint16_t>(at - (byte ? 1 : 2));
            else if (mode == 3)
                at = static_cast<std::uint16_t>(at + (byte ? 1 : 2));
        };
        step(d.src, d.ctl >> 8 & 3, sb);
        step(d.dst, d.ctl >> 10 & 3, db);
        busy_ = 2;
        if (--d.sz == 0) {
            d.sz = d.size, d.src = d.sa, d.dst = d.da;
            d.ctl |= 8; // DMAIFG
            d.started = false, d.burst = 0;
            if (!repeat)
                d.ctl &= ~0x10;
            d.want = d.ctl & 0x10 && ((repeat && burst) || (level && dmae0_high()));
            if (dmactl1_ & 2)
                dma_first_ = (ch + 1) % 3;
            const int next = (ch + 1) % 3;
            if (dma_[next].ctl & 0x10 && dma_tsel(next) == 14)
                dma_want(next);
            flagged();
        } else if (!block) {
            d.started = false;
            d.want = level && dmae0_high();
            if (dmactl1_ & 2)
                dma_first_ = (ch + 1) % 3;
        } else if (burst && ++d.burst % 4 == 0) {
            dma_yield_ = true;
        }
        return true;
    }

    // ------------------------------------------------------------ Comparator_A+

    void compare() {
        ca_checked_ = now();
        if (!(cactl1_ & 8)) {
            if (ca_out_) {
                ca_out_ = false;
                show_fn(CaOut);
            }
            return;
        }
        const double ref = (cactl1_ >> 4 & 3) == 1 ? vcc() / 4 : (cactl1_ >> 4 & 3) == 2 ? vcc() / 2 : 0.55;
        auto plus_in = [&]() -> double {
            const int s = (cactl2_ >> 6 & 1) << 1 | (cactl2_ >> 2 & 1);
            return s == 0 ? NAN : pin_volts(c_.ca_in[s - 1]);
        };
        auto minus_in = [&]() -> double {
            const int s = cactl2_ >> 3 & 7;
            return s == 0 ? NAN : pin_volts(c_.ca_in[s]);
        };
        const bool refon = cactl1_ >> 4 & 3;
        double plus = plus_in(), minus = minus_in();
        if (cactl1_ & 0x80)
            std::swap(plus, minus);
        if (refon) {
            if (cactl1_ & 0x40)
                minus = ref;
            else
                plus = ref;
        }
        if (std::isnan(plus) || std::isnan(minus))
            return;
        bool v = plus > minus;
        if (cactl1_ & 0x80)
            v = !v;
        if (v == ca_out_)
            return;
        ca_out_ = v;
        if (v != bool(cactl1_ & 4)) {
            cactl1_ |= 1;
            flagged();
        }
        show_fn(CaOut);
        timer_inner_capture(kCaOutIn, v);
    }

    // ------------------------------------------------------------ USI

    int usi_source() const {
        if (!(usictl0_ & 8))
            return 0; // a slave takes its clock from the pin
        const int s = usickctl_ >> 2 & 7;
        return s == 1 ? kAclk : s == 2 || s == 3 ? kSmclk : 0;
    }
    void usi_ctl0(std::uint8_t v) {
        const bool ge = v & 4;
        usictl0_ = v;
        if (v & 1) {
            usi_scl_low_ = false;
        }
        if (ge)
            usi_latch_ = usi_bit_out();
        if (ge || !(usictl1_ & 0x40))
            usi_sda_low_ = v & 2 && !usi_latch_;
        dirty_ = true;
        late_ = true;
    }
    void usi_clock_control(std::uint8_t v) {
        const bool was = usickctl_ & 1;
        usickctl_ = v;
        if ((v >> 2 & 7) == 4 && (v & 1) != was && usictl0_ & 8 && !(usictl0_ & 1) && !(usictl1_ & 1) &&
            usicnt_ & 0x1f)
            usi_edge();
        dirty_ = true;
    }
    void usi_count(std::uint8_t v) {
        usicnt_ = v;
        if (v & 0x80) // SCL released
            usi_scl_low_ = false;
        if ((v & 0x1f) && !(v & 0x20)) // USIIFGCC keeps the flag
            usictl1_ &= ~1;
        if (usictl1_ & 0x40 && !(usictl0_ & 8))
            usi_slave_hold();
        flagged();
        dirty_ = true;
    }
    void usi_load() {
        if (usictl0_ & 4 || usictl1_ & 0x80) // transparent, or the first bit shows at once
            usi_latch_ = usi_bit_out();
        if (usictl0_ & 4)
            usi_sda_low_ = usictl0_ & 2 && !usi_latch_;
        dirty_ = true;
        late_ = true;
    }
    int usi_bits() const { return usicnt_ & 0x40 ? 16 : 8; }
    bool usi_bit_out() const {
        return usictl0_ & 0x10 ? usisr_ & 1 : usisr_ >> (usi_bits() - 1) & 1;
    }
    // The pins of the USI. SPI: SCLK (P1.5), SDO (P1.6), SDI (P1.7); I2C: SCL (P1.6) and SDA (P1.7), open drain.
    Out usi_output(int b) const {
        const bool i2c = usictl1_ & 0x40, master = usictl0_ & 8;
        if (i2c) {
            if (b == 6)
                return (master && !usi_sclk()) || usi_scl_low_ ? Low : Open;
            if (b == 7)
                return usi_sda_low_ ? Low : Open;
            return Open;
        }
        if (b == 5)
            return master ? (usi_sclk() ? High : Low) : Open;
        if (b == 6)
            return usictl0_ & 2 ? (usi_latch_ ? High : Low) : Open;
        return Open;
    }
    bool usi_sclk() const { return bool(usickctl_ & 2) != usi_phase_; }
    // A tick of the clock source of a master, divided: the first edge of a bit now, the second half a period later.
    void usi_source_edge() {
        if (usictl0_ & 1 || !(usictl0_ & 8) || usictl1_ & 1 || !(usicnt_ & 0x1f))
            return;
        const int s = usickctl_ >> 2 & 7;
        if (s == 4 || s >= 5) { // the software clock and the timer outputs: each change is an edge
            usi_edge();
            return;
        }
        if (++usi_div_ < 1 << (usickctl_ >> 5))
            return;
        usi_div_ = 0;
        usi_edge();
        if (!usi_half_pending_) {
            const double period = (s == 1 ? aclk_ps_ : smclk_ps_) * (1 << (usickctl_ >> 5));
            usi_half_pending_ = true;
            schedule(std::max<Time>(1, static_cast<Time>(period / 2)), kUsiHalf);
        }
    }
    // One edge of the shift clock of a master.
    void usi_edge() {
        usi_phase_ = !usi_phase_;
        const bool capture_first = usictl1_ & 0x80; // CKPH
        if (usi_phase_ == capture_first)
            usi_capture();
        else
            usi_change();
        // SDA changes a little after SCL has fallen, as the data hold time of I2C asks.
        show_pin(0, 5, 0);
        show_pin(0, 6, 0);
        show_pin(0, 7, usictl1_ & 0x40 ? 100 * kNs : 0);
    }
    // SDA of I2C changes only here, while SCL is low, or through the transparent latch: a change of USIOE while SCL
    // is high would be a START or a STOP.
    void usi_change() {
        if (!(usictl0_ & 4))
            usi_latch_ = usi_bit_out();
        usi_sda_low_ = usictl0_ & 2 && !usi_latch_;
    }
    void usi_capture() {
        const bool i2c = usictl1_ & 0x40;
        const int sdi = c_.pin[0][7];
        const bool in = sdi >= 0 && bit(sdi);
        if (i2c && usictl0_ & 2 && !usi_sda_low_ && !in && usictl0_ & 8) { // arbitration lost
            usictl1_ |= 8;
            usictl0_ &= ~2;
        }
        const int n = usi_bits();
        const std::uint16_t keep = n == 8 ? usisr_ & 0xff00 : 0, mask = n == 8 ? 0xff : 0xffff;
        std::uint16_t v = usisr_ & mask;
        if (usictl0_ & 0x10)
            v = static_cast<std::uint16_t>(v >> 1 | (in ? 1 << (n - 1) : 0));
        else
            v = static_cast<std::uint16_t>((v << 1 | in) & mask);
        usisr_ = keep | v;
        if (usicnt_ & 0x1f)
            usicnt_ = static_cast<std::uint8_t>((usicnt_ & 0xe0) | ((usicnt_ & 0x1f) - 1));
        if (!(usicnt_ & 0x1f)) {
            usictl1_ |= 1;
            flagged();
            if (i2c && !(usictl0_ & 8))
                usi_slave_hold();
        }
    }
    void usi_slave_hold() {
        usi_scl_low_ = !(usicnt_ & 0x80) && (usictl1_ & 3 || !(usicnt_ & 0x1f)) && c_.pin[0][6] >= 0 &&
                       !bit(c_.pin[0][6]);
        dirty_ = true;
    }
    void usi_pins(std::uint64_t pins, std::uint64_t moved) {
        const bool i2c = usictl1_ & 0x40, master = usictl0_ & 8;
        auto is = [&](int b) { return moved >> b & 1; };
        auto high = [&](int b) { return bool(pins >> b & 1); };
        if (i2c) {
            if (is(7) && high(6) && usictl0_ & 0x40 && usictl0_ & 0x80) {
                if (!high(7)) { // START
                    usictl1_ |= 2;
                    usicnt_ &= ~0x80;
                    flagged();
                } else {
                    usictl1_ |= 4; // STOP
                }
            }
            if (!master && is(6) && !(usictl0_ & 1)) {
                if (high(6)) {
                    if (!(usictl1_ & 1) && usicnt_ & 0x1f)
                        usi_capture();
                } else {
                    usi_change();
                    usi_slave_hold();
                }
                dirty_ = true;
            }
            return;
        }
        if (!master && is(5) && usictl0_ & 0x20 && !(usictl0_ & 1) && !(usictl1_ & 1) && usicnt_ & 0x1f) {
            const bool first = high(5) != bool(usickctl_ & 2);
            if (first == bool(usictl1_ & 0x80))
                usi_capture();
            else
                usi_change();
            dirty_ = true;
        }
    }

    // ------------------------------------------------------------ USCI_A0 and USCI_B0 of the F2xx chips

    // USCI 0 is USCI_A0 (UART or SPI), USCI 1 is USCI_B0 (SPI or I2C).
    bool uc_reset(int n) const { return uc_[n].ctl1 & 1; }
    bool uc_i2c(int n) const { return n == 1 && (uc_[1].ctl0 & 7) == 7; }
    bool uc_spi(int n) const { return uc_[n].ctl0 & 1 && !uc_i2c(n); }
    bool uc_master(int n) const { return uc_[n].ctl0 & 8; }
    bool uc_four_pin(int n) const { return uc_spi(n) && (uc_[n].ctl0 >> 1 & 3) != 0; }
    int uc_br(int n) const { return std::max(uc_[n].br0 | uc_[n].br1 << 8, 1); }
    int uc_bits(int n) const { return uc_[n].ctl0 & 0x10 ? 7 : 8; }
    bool uc_msb(int n) const { return uc_[n].ctl0 & 0x20; }
    std::uint8_t uc_rx_flag(int n) const { return n ? 4 : 1; }
    std::uint8_t uc_tx_flag(int n) const { return n ? 8 : 2; }
    int uc_source(int n) const {
        const int s = uc_[n].ctl1 >> 6;
        return s == 1 ? kAclk : s >= 2 ? kSmclk : 0;
    }
    // The pins of a USCI as port bits: TXD or SIMO, RXD or SOMI, CLK, STE; for USCI_B0 SDA is the first and SCL the second.
    int uc_pin(int n, int which) const { return n ? c_.ucb[which] : c_.uca[which]; }
    bool uc_level(int at) const {
        const int pin = at < 0 ? -1 : c_.pin[at / 8][at % 8];
        return pin >= 0 && bit(pin);
    }
    void uc_show(int n) {
        static const Fn fns[2][4] = {{UcaTx, UcaRx, UcaClkBste, UcbClkAste}, {UcbSda, UcbScl, UcbClkAste, UcaClkBste}};
        for (Fn f : fns[n])
            show_fn(f, f == UcbSda && uc_i2c(1) ? 100 * kNs : 0);
    }

    std::uint8_t usci_read(int a) {
        const int n = a >= 0x68 ? 1 : 0;
        Usci &u = uc_[n];
        switch (a) {
        case 0x5d: case 0x5e: case 0x5f: return 0;
        case 0x60: case 0x68: return u.ctl0;
        case 0x61: case 0x69: return u.ctl1;
        case 0x62: case 0x6a: return u.br0;
        case 0x63: case 0x6b: return u.br1;
        case 0x64: return u.mctl;
        case 0x6c: return u.i2cie;
        case 0x65: return static_cast<std::uint8_t>((u.stat & 0xfe) | (u.tx_bits || u.rx_left || u.active));
        case 0x6d: return uc_i2c(1) ? u.stat : static_cast<std::uint8_t>((u.stat & 0xfe) | u.active);
        case 0x66: case 0x6e: {
            const std::uint8_t v = u.rxbuf;
            ifg2_ &= static_cast<std::uint8_t>(~uc_rx_flag(n));
            u.stat &= uc_i2c(n) ? 0xff : 0x81; // the error bits
            irq_dirty_ = true;
            if (uc_i2c(n))
                i2c_rx_read();
            return v;
        }
        default: return u.txbuf;
        }
    }
    void usci_write(int a, std::uint8_t v) {
        const int n = a >= 0x68 ? 1 : 0;
        Usci &u = uc_[n];
        switch (a) {
        case 0x5e: case 0x5f:
            if (v & 1)
                once(irda_told_, "the IrDA encoder and decoder of USCI_A0 are not simulated");
            break;
        case 0x5d:
            if (v & 1)
                once(irda_told_, "the automatic baud rate detection of USCI_A0 is not simulated");
            break;
        case 0x60: case 0x68: u.ctl0 = v; uc_mode_changed(n); break;
        case 0x61: case 0x69: uc_control1(n, v); break;
        case 0x62: case 0x6a: u.br0 = v; break;
        case 0x63: case 0x6b: u.br1 = v; break;
        case 0x64: u.mctl = v; break;
        case 0x6c: u.i2cie = v & 0x0f; flagged(); break;
        case 0x65: u.stat = static_cast<std::uint8_t>((u.stat & 0x7f) | (v & 0x80)); break;
        case 0x6d: if (uc_i2c(1)) u.stat = static_cast<std::uint8_t>((u.stat & 0xf0) | (v & 0x0f)); flagged(); break;
        case 0x67: case 0x6f: uc_send(n, v); break;
        default: break;
        }
    }
    void once(bool &told, const char *what) {
        if (!told) {
            told = true;
            warn("not-simulated", what);
        }
    }
    void uc_mode_changed(int n) {
        const Usci &u = uc_[n];
        if (!(u.ctl0 & 1) && u.ctl0 >> 1 & 3)
            once(multi_told_, "the multiprocessor and automatic baud rate modes of the UART are not simulated");
        if (uc_i2c(n) && u.ctl0 & 0xe0)
            once(i2c10_told_, "10-bit addresses and multi-master mode of I2C are not simulated");
        dirty_ = true;
    }
    void uc_control1(int n, std::uint8_t v) {
        Usci &u = uc_[n];
        const bool was = u.ctl1 & 1;
        u.ctl1 = v;
        if (v & 1) {
            uc_stop(n);
            ie2_ &= static_cast<std::uint8_t>(~(uc_rx_flag(n) | uc_tx_flag(n)));
            ifg2_ = static_cast<std::uint8_t>((ifg2_ & ~uc_rx_flag(n)) | uc_tx_flag(n));
            if (uc_i2c(n))
                ifg2_ &= static_cast<std::uint8_t>(~uc_tx_flag(n));
            u.stat &= 0x80;
        } else if (was && uc_i2c(n)) {
            ifg2_ &= static_cast<std::uint8_t>(~(uc_rx_flag(n) | uc_tx_flag(n)));
            i2c_watch_bus();
        }
        if (uc_i2c(n) && !(v & 1))
            i2c_poke();
        flagged();
        uc_show(n);
        dirty_ = true;
    }
    // Back to idle: what UCSWRST does to the shift registers and the pins.
    void uc_stop(int n) {
        Usci &u = uc_[n];
        u.tx_full = false, u.starting = false, u.tx_bits = 0, u.rx_left = 0, u.line = true;
        u.active = false, u.edges = 0, u.phase = false, u.out = false, u.div = 0;
        if (n == 1) {
            i2c_ = I2c{};
        }
    }
    void uc_send(int n, std::uint8_t v) {
        Usci &u = uc_[n];
        u.txbuf = v;
        if (uc_reset(n))
            return;
        u.tx_full = true;
        ifg2_ &= static_cast<std::uint8_t>(~uc_tx_flag(n));
        irq_dirty_ = true;
        if (uc_i2c(n)) {
            i2c_tx_written();
            return;
        }
        if (uc_spi(n)) {
            if (!u.active || (!uc_master(n) && u.edges == 0))
                spi_load(n);
            return;
        }
        if (!u.tx_bits)
            uart_load();
    }
    void usci_clock(int src) {
        for (int n = 0; n < 2; n++) {
            if (uc_reset(n) || uc_source(n) != src)
                continue;
            if (uc_i2c(n))
                i2c_tick();
            else if (uc_spi(n))
                spi_tick(n);
            else
                uart_clock();
        }
    }

    // --- the UART of USCI_A0

    // The BRCLK periods of bit i of a character: UCBRx, the modulation UCBRSx of Table 15-2 and, when oversampling,
    // 16 times UCBRx and the UCBRFx longer periods of BITCLK16.
    int uart_bit_clocks(int i) const {
        static const std::uint8_t brs[8] = {0x00, 0x02, 0x22, 0x2a, 0xaa, 0xae, 0xee, 0xfe};
        const Usci &u = uc_[0];
        const int br = uc_br(0), m = brs[u.mctl >> 1 & 7] >> (i & 7) & 1;
        return u.mctl & 1 ? 16 * br + m * br + (u.mctl >> 4) : br + m;
    }
    int uart_frame_bits() const {
        const Usci &u = uc_[0];
        return 1 + uc_bits(0) + (u.ctl0 & 0x80 ? 1 : 0) + (u.ctl0 & 8 ? 2 : 1);
    }
    void uart_load(bool from_clock = false) {
        Usci &u = uc_[0];
        if (!u.tx_full)
            return;
        u.tx_full = false;
        ifg2_ |= uc_tx_flag(0);
        flagged();
        const int data = uc_bits(0);
        unsigned frame = 0;
        int k = 1; // the start bit is 0
        for (int i = 0; i < data; i++)
            frame |= unsigned(u.txbuf >> (uc_msb(0) ? data - 1 - i : i) & 1) << k++;
        if (u.ctl0 & 0x80) {
            const bool odd = __builtin_popcount(u.txbuf & ((1 << data) - 1)) & 1;
            frame |= unsigned(u.ctl0 & 0x40 ? odd : !odd) << k++;
        }
        for (int i = 0; i < (u.ctl0 & 8 ? 2 : 1); i++)
            frame |= 1u << k++;
        u.frame = frame, u.tx_bits = k, u.tx_index = 0, u.wait = 0;
        u.starting = !from_clock;
        if (from_clock) {
            u.line = false;
            show_fn(UcaTx);
        }
    }
    void uart_clock() {
        Usci &u = uc_[0];
        if (u.starting) {
            u.starting = false;
            u.line = false;
            show_fn(UcaTx);
        } else if (u.tx_bits && ++u.wait >= uart_bit_clocks(u.tx_index)) {
            u.wait = 0;
            u.tx_index++;
            if (--u.tx_bits == 0) {
                u.line = true;
                show_fn(UcaTx);
                uart_load(true);
            } else {
                u.line = u.frame >> u.tx_index & 1;
                show_fn(UcaTx);
            }
        }
        if (u.rx_left && ++u.rx_wait >= u.rx_next) {
            u.rx_wait = 0;
            uart_sample();
        }
    }
    void uart_pins(std::uint64_t pins, std::uint64_t moved) {
        Usci &u = uc_[0];
        const int at = c_.uca[1];
        if (u.rx_left || at < 0 || !(sel_[at / 8] >> (at % 8) & 1) || !(moved >> at & 1) || pins >> at & 1)
            return;
        // A start bit: look at its middle, then at the middle of each bit.
        u.rx_left = uart_frame_bits(), u.rx_index = 0, u.rx_value = 0, u.rx_wait = 0;
        u.rx_next = (uart_bit_clocks(0) + 1) / 2;
    }
    void uart_sample() {
        Usci &u = uc_[0];
        const bool v = uc_level(c_.uca[1]);
        u.rx_value |= unsigned(v) << u.rx_index;
        u.rx_next = uart_bit_clocks(u.rx_index + 1);
        if (++u.rx_index == 1 && v) { // not a start bit after all
            u.rx_left = 0;
            return;
        }
        if (--u.rx_left)
            return;
        const int data = uc_bits(0);
        unsigned value = 0;
        for (int i = 0; i < data; i++)
            value |= (u.rx_value >> (1 + i) & 1) << (uc_msb(0) ? data - 1 - i : i);
        const int stop_at = 1 + data + (u.ctl0 & 0x80 ? 1 : 0);
        std::uint8_t errors = 0;
        if (!(u.rx_value >> stop_at & 1))
            errors |= 0x40; // UCFE
        if (u.ctl0 & 0x80) {
            const bool odd = __builtin_popcount(value) & 1, p = u.rx_value >> (1 + data) & 1;
            if (p != (u.ctl0 & 0x40 ? odd : !odd))
                errors |= 0x10; // UCPE
        }
        if (ifg2_ & uc_rx_flag(0))
            errors |= 0x20; // UCOE
        const bool brk = !value && errors & 0x40;
        if (brk)
            errors |= 0x08;
        u.stat = static_cast<std::uint8_t>(u.stat | errors | (errors ? 4 : 0));
        if (errors & 0x50 && !(u.ctl1 & 0x20) && !(brk && u.ctl1 & 0x10))
            return; // UCRXEIE: a character with errors is not kept
        u.rxbuf = static_cast<std::uint8_t>(value);
        ifg2_ |= uc_rx_flag(0);
        flagged();
    }

    // --- SPI, of both

    // Whether STE lets this USCI work: a slave listens, a master drives its pins.
    bool spi_enabled(int n) const {
        if (!uc_four_pin(n))
            return true;
        const bool high = uc_level(uc_pin(n, 3)), active_high = (uc_[n].ctl0 >> 1 & 3) == 1;
        return uc_master(n) ? high != active_high : high == active_high;
    }
    // The next bit of the shift register on the data output.
    void spi_put(int n) {
        Usci &u = uc_[n];
        const int bits = uc_bits(n);
        u.out = uc_msb(n) ? u.shift >> (bits - 1) & 1 : u.shift & 1;
        u.shift = static_cast<std::uint8_t>(uc_msb(n) ? u.shift << 1 : u.shift >> 1);
    }
    void spi_load(int n) {
        Usci &u = uc_[n];
        if (!u.tx_full)
            return;
        u.tx_full = false;
        ifg2_ |= uc_tx_flag(n);
        flagged();
        u.shift = u.txbuf, u.in = 0, u.edges = 0, u.active = true, u.div = 0;
        if (u.ctl0 & 0x80) // UCCKPH: captured on the first edge, so the first bit shows before it
            spi_put(n);
        uc_show(n);
    }
    void spi_tick(int n) {
        Usci &u = uc_[n];
        if (!uc_master(n) || !u.active || ++u.div < uc_br(n))
            return;
        u.div = 0;
        if (!spi_enabled(n)) {
            u.stat |= 0x40; // UCFE: another master is on the bus
            return;
        }
        spi_edge(n);
        const double period = (uc_source(n) == kAclk ? aclk_ps_ : smclk_ps_) * uc_br(n);
        u.half_pending = true;
        schedule(std::max<Time>(1, static_cast<Time>(period / 2)), kUsciHalf + static_cast<std::uint32_t>(n));
    }
    // One edge of the clock: the first or the second of a bit, from the master's own clock or from the pin of a slave.
    void spi_edge(int n) {
        Usci &u = uc_[n];
        const bool first = !(u.edges & 1), capture_first = u.ctl0 & 0x80;
        if (uc_master(n))
            u.phase = !u.phase;
        if (first == capture_first) {
            const bool in = uc_level(uc_pin(n, uc_master(n) ? 1 : 0));
            const int k = u.edges / 2, bits = uc_bits(n);
            if (uc_msb(n))
                u.in = static_cast<std::uint8_t>(u.in << 1 | in);
            else
                u.in = static_cast<std::uint8_t>(u.in | in << k);
            if (k == bits - 1 && uc_msb(n))
                u.in &= static_cast<std::uint8_t>((1 << bits) - 1);
        } else if (u.edges / 2 < uc_bits(n) - (capture_first ? 1 : 0)) {
            spi_put(n);
        }
        if (++u.edges == 2 * uc_bits(n)) {
            u.edges = 0;
            u.rxbuf = u.in;
            u.in = 0;
            if (ifg2_ & uc_rx_flag(n))
                u.stat |= 0x20; // UCOE
            ifg2_ |= uc_rx_flag(n);
            flagged();
            u.active = !uc_master(n);
            spi_load(n);
        }
        uc_show(n);
    }
    void spi_pins(int n, std::uint64_t pins, std::uint64_t moved) {
        Usci &u = uc_[n];
        if (uc_master(n))
            return;
        const int clk = uc_pin(n, 2), ste = uc_pin(n, 3);
        if (uc_four_pin(n) && ste >= 0 && moved >> ste & 1) {
            if (!spi_enabled(n))
                u.edges = 0, u.in = 0; // a new frame begins when STE comes back
            uc_show(n);
        }
        if (clk < 0 || !(moved >> clk & 1) || !spi_enabled(n))
            return;
        const bool leaving_idle = bool(pins >> clk & 1) != bool(u.ctl0 & 0x40);
        if (leaving_idle == !(u.edges & 1))
            spi_edge(n);
    }

    // The data output of a USCI: TXD or SIMO.
    Out uc_tx_out(int n) const {
        const Usci &u = uc_[n];
        if (!uc_spi(n))
            return uc_reset(n) || u.line ? High : Low;
        if (!uc_master(n) || uc_reset(n) || !spi_enabled(n))
            return Open;
        return u.out ? High : Low;
    }
    // RXD (an input) or SOMI.
    Out uc_rx_out(int n) const {
        const Usci &u = uc_[n];
        if (!uc_spi(n) || uc_master(n) || uc_reset(n) || !spi_enabled(n))
            return Open;
        return u.out ? High : Low;
    }
    Out uc_clk_out(int n) const {
        const Usci &u = uc_[n];
        if (!uc_spi(n) || !uc_master(n) || uc_reset(n) || !spi_enabled(n))
            return Open;
        return u.phase != bool(u.ctl0 & 0x40) ? High : Low;
    }
    Out usci_output(Fn f) const {
        switch (f) {
        case UcaTx: return uc_tx_out(0);
        case UcaRx: return uc_rx_out(0);
        case UcaClkBste: return uc_spi(0) ? uc_clk_out(0) : Open;
        case UcbSda: return uc_i2c(1) ? (i2c_.sda_low ? Low : Open) : uc_tx_out(1);
        case UcbScl: return uc_i2c(1) ? (i2c_.scl_low ? Low : Open) : uc_rx_out(1);
        case UcbClkAste: return uc_four_pin(0) || uc_i2c(1) ? Open : uc_clk_out(1);
        default: return Open;
        }
    }

    // --- I2C of USCI_B0

    // The master moves in half periods of SCL: one half with SCL low, then one with SCL released, which begins only
    // when SCL is really high (a slave may hold it low). START and STOP take a half of their own.
    enum class Master : std::uint8_t { Idle, Start, Bits, Ack, Decide, Hold, StopLow, StopHigh, StopEnd, AgainLow, AgainHigh };
    enum class Slave : std::uint8_t { Idle, Address, Receive, Transmit, Ignore };
    struct I2c {
        Master m = Master::Idle;
        bool low_next = true, wait_high = false, address = false, tx = false, acked = false, nack_sent = false;
        bool nacked = false; // the slave did not answer: only a STOP or a repeated START goes on
        int bit = 0, div = 0;
        std::uint8_t byte = 0;
        Slave s = Slave::Idle;
        int s_bit = 0;
        std::uint8_t s_byte = 0;
        bool s_ack_phase = false, s_wait_tx = false, s_wait_rx = false, s_wait_address = false;
        bool sda_low = false, scl_low = false, busy = false;
    };

    int sda_at() const { return c_.ucb[0]; }
    int scl_at() const { return c_.ucb[1]; }
    bool i2c_master_on() const { return uc_i2c(1) && !uc_reset(1) && uc_master(1); }

    // Something the master waits for may have come: UCTXSTT, UCTXSTP or data.
    void i2c_poke() {
        if (!i2c_master_on())
            return;
        I2c &x = i2c_;
        if (x.m == Master::Idle && uc_[1].ctl1 & 2 && !x.busy) {
            x.m = Master::Start;
            x.div = 0;
        } else if (x.m == Master::Hold) {
            x.m = Master::Decide;
        }
    }
    void i2c_watch_bus() {
        i2c_.busy = !(uc_level(scl_at()) && uc_level(sda_at()));
        uc_[1].stat = static_cast<std::uint8_t>((uc_[1].stat & ~0x10) | (i2c_.busy ? 0x10 : 0));
    }
    void i2c_tick() {
        I2c &x = i2c_;
        if (!i2c_master_on() || x.m == Master::Idle || x.m == Master::Hold || x.wait_high)
            return;
        if (++x.div < std::max(uc_br(1) / 2, 1))
            return;
        x.div = 0;
        i2c_master_step();
        uc_show(1);
    }
    void i2c_release_scl() {
        i2c_.scl_low = false;
        i2c_.wait_high = true;
    }
    void i2c_master_step() {
        I2c &x = i2c_;
        Usci &u = uc_[1];
        switch (x.m) {
        case Master::Start:
            x.sda_low = true;
            x.m = Master::Bits, x.low_next = true, x.bit = 0, x.address = true, x.tx = true, x.nacked = false;
            x.byte = static_cast<std::uint8_t>((u.sa & 0x7f) << 1 | !(u.ctl1 & 0x10));
            if (u.ctl1 & 0x10) { // a transmitter may write its first byte now
                u.tx_full = false;
                ifg2_ |= uc_tx_flag(1);
                flagged();
            }
            return;
        case Master::Bits:
            if (x.low_next) {
                x.scl_low = true;
                x.sda_low = x.tx && !(x.byte >> (7 - x.bit) & 1);
                x.low_next = false;
            } else {
                i2c_release_scl();
            }
            return;
        case Master::Ack:
            if (x.low_next) {
                x.scl_low = true;
                if (x.tx) {
                    x.sda_low = false;
                } else {
                    if (ifg2_ & uc_rx_flag(1)) { // UCB0RXBUF not read yet: hold the bus
                        x.m = Master::Hold;
                        return;
                    }
                    u.rxbuf = x.byte;
                    ifg2_ |= uc_rx_flag(1);
                    flagged();
                    x.nack_sent = u.ctl1 & 6;
                    x.sda_low = !x.nack_sent;
                }
                x.low_next = false;
            } else {
                i2c_release_scl();
            }
            return;
        case Master::Decide:
            x.scl_low = true;
            i2c_decide();
            if (x.m == Master::Bits)
                i2c_master_step(); // SCL is low already: the first bit goes out at once
            return;
        case Master::StopLow:
            x.scl_low = true;
            x.sda_low = true;
            x.m = Master::StopHigh;
            return;
        case Master::StopHigh:
            i2c_release_scl();
            return;
        case Master::StopEnd:
            x.sda_low = false;
            u.ctl1 &= ~4;
            x.m = Master::Idle;
            return;
        case Master::AgainLow:
            x.scl_low = true;
            x.sda_low = false;
            x.m = Master::AgainHigh;
            return;
        case Master::AgainHigh:
            i2c_release_scl();
            return;
        default:
            return;
        }
    }
    // SCL is high after the master released it: the second half of the bit.
    void i2c_master_high() {
        I2c &x = i2c_;
        Usci &u = uc_[1];
        x.wait_high = false;
        x.div = 0;
        const bool sda = uc_level(sda_at());
        switch (x.m) {
        case Master::Bits:
            if (x.tx) {
                if (!x.sda_low && !sda) { // another master pulls SDA low: arbitration lost
                    u.stat |= 1;
                    u.ctl0 &= ~8;
                    x.m = Master::Idle;
                    x.scl_low = x.sda_low = false;
                    flagged();
                    return;
                }
            } else {
                x.byte = static_cast<std::uint8_t>(x.byte << 1 | sda);
            }
            if (++x.bit == 8)
                x.m = Master::Ack;
            x.low_next = true;
            return;
        case Master::Ack:
            if (x.tx)
                x.acked = !sda;
            x.m = Master::Decide;
            return;
        case Master::StopHigh:
            x.m = Master::StopEnd;
            return;
        case Master::AgainHigh:
            x.m = Master::Start;
            return;
        default:
            return;
        }
    }
    // After the acknowledge: the next byte, a STOP, a repeated START, or a wait with SCL held low.
    void i2c_decide() {
        I2c &x = i2c_;
        Usci &u = uc_[1];
        const bool stop = u.ctl1 & 4, again = u.ctl1 & 2;
        auto next = [&](bool tx) {
            x.m = Master::Bits, x.low_next = true, x.bit = 0, x.address = false, x.tx = tx;
        };
        auto nacked = [&] {
            x.nacked = true;
            u.stat |= 8; // UCNACKIFG
            u.ctl1 &= ~2;
            u.tx_full = false;
            ifg2_ &= static_cast<std::uint8_t>(~uc_tx_flag(1));
            flagged();
            x.m = Master::Hold;
        };
        if (x.nacked) {
            if (stop || again) {
                x.m = stop ? Master::StopLow : Master::AgainLow;
                i2c_master_step();
            } else {
                x.m = Master::Hold;
            }
            return;
        }
        if (x.address) {
            x.address = false;
            if (!x.acked) {
                nacked();
                return;
            }
            u.ctl1 &= ~2; // UCTXSTT: the slave answered
            if (u.ctl1 & 0x10) {
                if (u.tx_full) {
                    i2c_load();
                    next(true);
                } else if (stop) {
                    x.m = Master::StopLow;
                    i2c_master_step();
                } else {
                    x.m = Master::Hold;
                }
            } else {
                next(false);
                x.byte = 0;
            }
            flagged();
            return;
        }
        if (x.tx) {
            if (!x.acked) {
                nacked();
            } else if (stop) {
                x.m = Master::StopLow;
                i2c_master_step();
            } else if (again) {
                x.m = Master::AgainLow;
                i2c_master_step();
            } else if (u.tx_full) {
                i2c_load();
                next(true);
            } else {
                x.m = Master::Hold;
            }
            return;
        }
        if (x.nack_sent) {
            x.m = stop ? Master::StopLow : Master::AgainLow;
            i2c_master_step();
        } else {
            next(false);
            x.byte = 0;
        }
    }
    // UCB0TXBUF into the shift register of the master.
    void i2c_load() {
        Usci &u = uc_[1];
        i2c_.byte = u.txbuf;
        u.tx_full = false;
        ifg2_ |= uc_tx_flag(1);
        flagged();
    }
    void i2c_tx_written() {
        if (i2c_master_on()) {
            i2c_poke();
            return;
        }
        I2c &x = i2c_;
        if (x.s_wait_address) { // the address of a read: acknowledged once there is data
            x.s_wait_address = false;
            x.sda_low = true;
            x.s_ack_phase = true;
            i2c_slave_release();
        } else if (x.s_wait_tx) {
            x.s_wait_tx = false;
            i2c_slave_next_byte();
            i2c_slave_release();
        }
    }
    // A slave that held SCL low lets it go: SDA first, then SCL a little later, as the data setup time asks.
    void i2c_slave_release() {
        i2c_.scl_low = false;
        show_fn(UcbSda);
        show_fn(UcbScl, 250 * kNs);
    }
    void i2c_rx_read() {
        I2c &x = i2c_;
        if (i2c_master_on()) {
            if (x.m == Master::Hold && x.bit == 8 && !x.tx)
                x.m = Master::Ack, x.low_next = true;
            return;
        }
        if (x.s_wait_rx) {
            x.s_wait_rx = false;
            i2c_slave_received();
            i2c_slave_release();
        }
    }
    void i2c_slave_received() {
        I2c &x = i2c_;
        Usci &u = uc_[1];
        u.rxbuf = x.s_byte;
        ifg2_ |= uc_rx_flag(1);
        flagged();
        x.sda_low = !(u.ctl1 & 8); // UCTXNACK
        u.ctl1 &= ~8;
        x.s_ack_phase = true;
    }
    void i2c_slave_next_byte() {
        I2c &x = i2c_;
        Usci &u = uc_[1];
        x.s_byte = u.txbuf;
        u.tx_full = false;
        ifg2_ |= uc_tx_flag(1);
        flagged();
        x.sda_low = !(x.s_byte >> 7 & 1);
        x.s_bit = 1;
    }
    void i2c_pins(std::uint64_t pins, std::uint64_t moved) {
        I2c &x = i2c_;
        Usci &u = uc_[1];
        const int sda = sda_at(), scl = scl_at();
        const bool scl_moved = moved >> scl & 1, sda_moved = moved >> sda & 1;
        const bool scl_high = pins >> scl & 1, sda_high = pins >> sda & 1;
        const bool slave = !uc_master(1);
        if (sda_moved && !scl_moved && scl_high) {
            if (!sda_high) { // START
                x.busy = true;
                u.stat |= 0x10;
                if (slave) {
                    u.stat &= ~4;
                    x.s = Slave::Address, x.s_bit = 0, x.s_byte = 0, x.s_ack_phase = false;
                    x.sda_low = false;
                }
            } else { // STOP
                x.busy = false;
                u.stat &= ~0x10;
                if (slave && (x.s == Slave::Receive || x.s == Slave::Transmit)) {
                    u.stat = static_cast<std::uint8_t>((u.stat & ~2) | 4);
                    flagged();
                }
                if (slave)
                    x.s = Slave::Idle, x.sda_low = false;
                i2c_poke();
            }
            uc_show(1);
            return;
        }
        if (!scl_moved)
            return;
        if (!slave) {
            if (scl_high && x.wait_high) {
                i2c_master_high();
                uc_show(1);
            }
            return;
        }
        if (x.s == Slave::Idle || x.s == Slave::Ignore)
            return;
        if (scl_high) {
            if (x.s_ack_phase) {
                if (x.s == Slave::Transmit && sda_high)
                    x.s = Slave::Ignore; // a NACK: the master wants no more
                return;
            }
            if (x.s == Slave::Address || x.s == Slave::Receive) {
                x.s_byte = static_cast<std::uint8_t>(x.s_byte << 1 | sda_high);
                x.s_bit++;
            }
            return;
        }
        // SCL fell: the slave changes SDA now.
        if (x.s_ack_phase) {
            x.s_ack_phase = false;
            x.sda_low = false;
            if (x.s == Slave::Transmit) {
                if (u.tx_full) {
                    i2c_slave_next_byte();
                } else {
                    x.scl_low = true;
                    x.s_wait_tx = true;
                }
            } else {
                x.s_bit = 0, x.s_byte = 0;
            }
            uc_show(1);
            return;
        }
        if (x.s == Slave::Transmit) {
            if (x.s_bit < 8) {
                x.sda_low = !(x.s_byte >> (7 - x.s_bit) & 1);
                x.s_bit++;
            } else {
                x.sda_low = false; // the master acknowledges
                x.s_ack_phase = true;
            }
            uc_show(1);
            return;
        }
        if (x.s_bit < 8)
            return;
        if (x.s == Slave::Address) {
            const int address = x.s_byte >> 1;
            const bool general = address == 0 && u.oa & 0x8000;
            if (address != (u.oa & 0x7f) && !general) {
                x.s = Slave::Ignore;
                return;
            }
            u.stat = static_cast<std::uint8_t>((u.stat & ~0x24) | 2 | (general ? 0x20 : 0));
            flagged();
            if (x.s_byte & 1) {
                u.ctl1 |= 0x10;
                x.s = Slave::Transmit;
                u.tx_full = false;
                ifg2_ |= uc_tx_flag(1);
                x.scl_low = true; // until the first byte is in UCB0TXBUF
                x.s_wait_address = true;
            } else {
                u.ctl1 &= ~0x10;
                x.s = Slave::Receive;
                x.sda_low = true;
                x.s_ack_phase = true;
            }
        } else if (ifg2_ & uc_rx_flag(1) && !(u.ctl1 & 8)) {
            x.scl_low = true; // UCB0RXBUF not read yet: hold the bus
            x.s_wait_rx = true;
        } else {
            i2c_slave_received();
        }
        uc_show(1);
    }
    void usci_pins(std::uint64_t pins, std::uint64_t moved) {
        if (!uc_reset(0)) {
            if (uc_spi(0))
                spi_pins(0, pins, moved);
            else
                uart_pins(pins, moved);
        }
        if (!uc_reset(1)) {
            if (uc_i2c(1))
                i2c_pins(pins, moved);
            else if (uc_spi(1))
                spi_pins(1, pins, moved);
        }
    }

    // ------------------------------------------------------------ USART0 of the F12x2, USART0 and USART1 of the F16x

    // The enables, interrupt enables and flags of a USART: those of USART0 in ME2, IE2 and IFG2 on the F12x2 (bits 0
    // and 1) and in ME1, IE1 and IFG1 on the F16x (bits 6 and 7), those of USART1 in ME2, IE2 and IFG2 (bits 4 and 5).
    // Receive is the lower bit of each pair.
    bool usart_sfr1(int n) const { return n == 0 && c_.usart0_sfr1; }
    std::uint8_t &usart_flags(int n) { return usart_sfr1(n) ? ifg1_ : ifg2_; }
    std::uint8_t usart_flags(int n) const { return usart_sfr1(n) ? ifg1_ : ifg2_; }
    std::uint8_t usart_enables(int n) const { return usart_sfr1(n) ? ie1_ : ie2_; }
    std::uint8_t usart_modules(int n) const { return usart_sfr1(n) ? me1_ : me2_; }
    std::uint8_t usart_bit(int n, bool tx) const { return static_cast<std::uint8_t>((tx ? 2 : 1) << (n ? 4 : usart_sfr1(n) ? 6 : 0)); }
    bool usart_rx_flag(int n) const { return usart_flags(n) & usart_bit(n, false); }
    void usart_flag(int n, bool tx, bool on) {
        if (on && !(usart_flags(n) & usart_bit(n, tx)))
            dma_event(n ? (tx ? 10 : 9) : (tx ? 4 : 3));
        if (on)
            usart_flags(n) |= usart_bit(n, tx);
        else
            usart_flags(n) &= static_cast<std::uint8_t>(~usart_bit(n, tx));
    }
    bool usart_rx_enabled(int n) const { return usart_modules(n) & usart_bit(n, false); }
    bool usart_tx_enabled(int n) const { return usart_modules(n) & usart_bit(n, true); }
    static Fn usart_fn(int n, Fn f) {
        if (!n)
            return f;
        return f == Utxd ? Utxd1 : f == Simo ? Simo1 : Uclk1;
    }

    bool usart_on(int n) const { return !(us_[n].ctl & 1) && (usart_rx_enabled(n) || usart_tx_enabled(n)); }
    bool spi(int n) const { return us_[n].ctl & 4; }
    int usart_source(int n) const {
        const int s = us_[n].tctl >> 4 & 3;
        return s == 0 ? 0 : s == 1 ? kAclk : kSmclk;
    }
    void usart_mode(int n) {
        if (n >= c_.usarts || !c_.usart)
            return;
        Usart &u = us_[n];
        if (u.ctl & 1) {
            u.tx_full = false, u.starting = false, u.tx_bits = 0, u.rx_left = 0, u.line = true;
            usart_flag(n, false, false);
            usart_flag(n, true, true);
        }
        if (spi(n) && !(u.ctl & 2) && !(u.ctl & 1) && !spi_told_) {
            spi_told_ = true;
            warn("not-simulated", "the USART as an SPI slave is not simulated");
        }
        if (n == 0 && c_.usart0_sfr1 && u.ctl & 0x20 && spi(n) && !i2c_told_) { // I2C on the F15x and F16x
            i2c_told_ = true;
            warn("not-simulated", "the I2C mode of USART0 is not simulated");
        }
        dirty_ = true;
    }
    int bits_of_frame(int n) const {
        const std::uint8_t ctl = us_[n].ctl;
        return 1 + (ctl & 0x10 ? 8 : 7) + (ctl & 0x80 ? 1 : 0) + (ctl & 0x20 ? 2 : 1);
    }
    std::uint8_t usart_read(int n, int at) {
        Usart &u = us_[n];
        switch (at) {
        case 0: return u.ctl;
        case 1: return static_cast<std::uint8_t>((u.tctl & 0xfe) | (!u.tx_full && !u.tx_bits));
        case 2: return u.rctl;
        case 3: return u.mctl;
        case 4: return static_cast<std::uint8_t>(u.br);
        case 5: return static_cast<std::uint8_t>(u.br >> 8);
        case 6:
            usart_flag(n, false, false);
            u.rctl &= 0x0e;
            irq_dirty_ = true;
            return u.rx_buf;
        default: return u.tx_buf;
        }
    }
    void usart_write(int n, int at, std::uint8_t v) {
        Usart &u = us_[n];
        switch (at) {
        case 0: u.ctl = v; usart_mode(n); break;
        case 1: u.tctl = v; break;
        case 2: u.rctl = static_cast<std::uint8_t>((u.rctl & 0xf1) | (v & 0x0e)); break;
        case 3: u.mctl = v; break;
        case 4: u.br = static_cast<std::uint16_t>((u.br & 0xff00) | v); break;
        case 5: u.br = static_cast<std::uint16_t>((u.br & 0xff) | v << 8); break;
        case 7: usart_send(n, v); break;
        default: break;
        }
    }
    void usart_send(int n, std::uint8_t v) {
        Usart &u = us_[n];
        u.tx_buf = v;
        if (!usart_tx_enabled(n) && !spi(n))
            return;
        u.tx_full = true;
        usart_flag(n, true, false);
        irq_dirty_ = true;
        if (!u.tx_bits)
            usart_load(n);
    }
    void usart_load(int n, bool from_clock = false) {
        Usart &u = us_[n];
        if (!u.tx_full)
            return;
        u.tx_full = false;
        usart_flag(n, true, true);
        flagged();
        if (spi(n)) {
            u.spi_shift = static_cast<std::uint8_t>(u.ctl & 0x10 ? u.tx_buf : u.tx_buf << 1);
            u.tx_bits = 2 * (u.ctl & 0x10 ? 8 : 7);
            u.wait = 0;
            u.spi_in = 0;
            u.clk = u.tctl & 0x40;
            if (!(u.tctl & 0x80))
                u.simo = u.spi_shift >> 7 & 1; // ready before the first edge
            dirty_ = true;
            return;
        }
        // Start bit, data from the LSB, parity, stop bits.
        const int data = u.ctl & 0x10 ? 8 : 7;
        unsigned frame = 0;
        int bits = 0;
        frame |= 0u << bits++;
        for (int i = 0; i < data; i++)
            frame |= unsigned(u.tx_buf >> i & 1) << bits++;
        if (u.ctl & 0x80) {
            const bool odd = __builtin_popcount(u.tx_buf & ((1 << data) - 1)) & 1;
            frame |= unsigned(u.ctl & 0x40 ? odd : !odd) << bits++;
        }
        for (int i = 0; i < (u.ctl & 0x20 ? 2 : 1); i++)
            frame |= 1u << bits++;
        u.frame = frame;
        u.tx_bits = bits;
        u.tx_index = 0;
        u.wait = 0;
        // The start bit begins at an edge of the baud rate clock: at once from inside it, else at the next one.
        u.starting = !from_clock;
        if (from_clock) {
            u.line = false;
            show_fn(usart_fn(n, Utxd));
        }
    }
    // The clocks of one bit: UBR, and one more when the bit of the modulation says so.
    int bit_clocks(int n, int index) const { return std::max<int>(us_[n].br, 3) + (us_[n].mctl >> (index & 7) & 1); }
    void usart_clock(int n) {
        Usart &u = us_[n];
        if (spi(n)) {
            if (!(u.ctl & 2) || !u.tx_bits || ++u.wait < std::max(std::max<int>(u.br, 2) / 2, 1))
                return;
            u.wait = 0;
            // Half bits: CKPH = 0 captures on the first edge of a bit and changes the data on the second.
            const int h = 2 * (u.ctl & 0x10 ? 8 : 7) - u.tx_bits;
            const bool first = !(h & 1), capture_first = !(u.tctl & 0x80);
            u.clk = !u.clk;
            if (first == capture_first) {
                const int at = c_.usart_in[n][1];
                u.spi_in = static_cast<std::uint8_t>(u.spi_in << 1 | (at >= 0 && pin_high(at)));
            } else {
                if (!first || h > 0) // the first bit is already in place
                    u.spi_shift = static_cast<std::uint8_t>(u.spi_shift << 1);
                u.simo = u.spi_shift >> 7 & 1;
            }
            if (--u.tx_bits == 0) {
                u.clk = u.tctl & 0x40;
                u.rx_buf = u.spi_in;
                if (usart_rx_flag(n))
                    u.rctl |= 0x20;
                usart_flag(n, false, true);
                flagged();
                usart_load(n);
            }
            show_fn(usart_fn(n, Simo));
            show_fn(usart_fn(n, Uclk));
            return;
        }
        if (u.starting) {
            u.starting = false;
            u.line = false;
            show_fn(usart_fn(n, Utxd));
        } else if (u.tx_bits && ++u.wait >= bit_clocks(n, u.tx_index)) {
            u.wait = 0;
            u.tx_index++;
            if (--u.tx_bits == 0) {
                u.line = true;
                show_fn(usart_fn(n, Utxd));
                usart_load(n, true);
            } else {
                u.line = u.frame >> u.tx_index & 1;
                show_fn(usart_fn(n, Utxd));
            }
        }
        if (u.rx_left && ++u.rx_wait >= u.rx_next) {
            u.rx_wait = 0;
            usart_sample(n);
        }
    }
    bool pin_high(int at) const {
        const int pin = c_.pin[at / 8][at % 8];
        return pin >= 0 && bit(pin);
    }
    void usart_pins(int n, std::uint64_t pins, std::uint64_t moved) {
        Usart &u = us_[n];
        const int at = c_.usart_in[n][0];
        if (spi(n) || !usart_rx_enabled(n) || u.rx_left || at < 0)
            return;
        if (!(sel_[at / 8] >> (at % 8) & 1) || !(moved >> at & 1) || pins >> at & 1)
            return;
        // A start bit: look at its middle, then at the middle of each bit.
        u.rx_left = bits_of_frame(n);
        u.rx_index = 0;
        u.rx_value = 0;
        u.rx_wait = 0;
        u.rx_next = (bit_clocks(n, 0) + 1) / 2;
    }
    void usart_sample(int n) {
        Usart &u = us_[n];
        const bool v = pin_high(c_.usart_in[n][0]);
        u.rx_value |= unsigned(v) << u.rx_index;
        u.rx_next = bit_clocks(n, u.rx_index + 1);
        u.rx_index++;
        if (u.rx_index == 1 && v) { // not a start bit after all
            u.rx_left = 0;
            return;
        }
        if (--u.rx_left)
            return;
        const int data = u.ctl & 0x10 ? 8 : 7;
        const unsigned value = u.rx_value >> 1 & ((1u << data) - 1);
        const int stop_at = 1 + data + (u.ctl & 0x80 ? 1 : 0);
        std::uint8_t errors = 0;
        if (!(u.rx_value >> stop_at & 1))
            errors |= 0x80;
        if (u.ctl & 0x80) {
            const bool odd = __builtin_popcount(value) & 1, p = u.rx_value >> (1 + data) & 1;
            if (p != (u.ctl & 0x40 ? odd : !odd))
                errors |= 0x40;
        }
        if (usart_rx_flag(n))
            errors |= 0x20;
        if (!value && errors & 0x80)
            errors |= 0x10;
        u.rctl = static_cast<std::uint8_t>(u.rctl | errors | (errors ? 1 : 0));
        if (errors && !(u.rctl & 8) && errors & 0xc0)
            return;
        u.rx_buf = static_cast<std::uint8_t>(value);
        usart_flag(n, false, true);
        flagged();
    }

    // ------------------------------------------------------------ instructions

    void push(std::uint16_t v) {
        r_[1] = static_cast<std::uint16_t>(r_[1] - 2);
        write(r_[1], v, false);
    }
    std::uint16_t fetch() {
        const std::uint16_t w = word(r_[0]);
        r_[0] = static_cast<std::uint16_t>(r_[0] + 2);
        return w;
    }

    // How an operand is found.
    enum Kind { Reg, Ind, Inc, Imm, Idx };
    struct Operand {
        Kind kind;
        int reg = -1;          // for Reg
        int address = 0;       // for memory
        std::uint16_t value = 0; // constants and what was read
    };
    Operand source(int as, int r, bool byte) {
        Operand o{Reg};
        if (r == 3 || (r == 2 && as >= 2)) {
            static const std::uint16_t cg3[4] = {0, 1, 2, 0xffff}, cg2[4] = {0, 0, 4, 8};
            o.value = r == 3 ? cg3[as] : cg2[as];
            if (byte)
                o.value &= 0xff;
            return o;
        }
        switch (as) {
        case 0:
            o.reg = r;
            o.value = byte ? r_[r] & 0xff : r_[r];
            return o;
        case 1: {
            const int base = r == 2 ? 0 : r_[r];
            const std::uint16_t x = fetch();
            o.kind = Idx;
            o.address = (base + x) & 0xffff;
            if (r == 0)
                o.address = (r_[0] - 2 + x) & 0xffff;
            o.value = read(o.address, byte);
            return o;
        }
        case 2:
            o.kind = Ind;
            o.address = r_[r];
            o.value = read(o.address, byte);
            return o;
        default:
            if (r == 0) {
                o.kind = Imm;
                o.value = fetch();
                if (byte)
                    o.value &= 0xff;
                return o;
            }
            o.kind = Inc;
            o.address = r_[r];
            o.value = read(o.address, byte);
            r_[r] = static_cast<std::uint16_t>(r_[r] + (byte && r != 1 ? 1 : 2));
            return o;
        }
    }
    void put(int r, std::uint16_t v, bool byte) {
        if (byte)
            v &= 0xff;
        switch (r) {
        case 0: r_[0] = v & 0xfffe; break;
        case 1: r_[1] = v & 0xfffe; break;
        case 2: {
            const bool gie_on = !(r_[2] & GIE) && v & GIE;
            r_[2] = v & 0x1ff;
            if (gie_on)
                hold_ = true; // the next instruction runs first
            irq_dirty_ = true;
            update_clocks();
            break;
        }
        case 3: break;
        default: r_[r] = v; break;
        }
    }

    std::uint16_t flags_nz(std::uint32_t res, bool byte) {
        const std::uint32_t mask = byte ? 0xff : 0xffff, sign = byte ? 0x80 : 0x8000;
        std::uint16_t f = 0;
        if (!(res & mask))
            f |= Z;
        if (res & sign)
            f |= N;
        return f;
    }
    void set_flags(std::uint16_t mask, std::uint16_t f) { r_[2] = static_cast<std::uint16_t>((r_[2] & ~mask) | (f & mask)); }

    std::uint16_t add(std::uint16_t a, std::uint16_t b, int carry, bool byte) {
        const std::uint32_t mask = byte ? 0xff : 0xffff, sign = byte ? 0x80 : 0x8000;
        const std::uint32_t r = (a & mask) + (b & mask) + static_cast<std::uint32_t>(carry);
        std::uint16_t f = flags_nz(r, byte);
        if (r > mask)
            f |= C;
        if (~(a ^ b) & (a ^ r) & sign)
            f |= V;
        set_flags(C | Z | N | V, f);
        return static_cast<std::uint16_t>(r & mask);
    }
    std::uint16_t dadd(std::uint16_t a, std::uint16_t b, bool byte) {
        const int digits = byte ? 2 : 4;
        int carry = r_[2] & C;
        std::uint32_t r = 0;
        for (int i = 0; i < digits; i++) {
            int d = (a >> (4 * i) & 15) + (b >> (4 * i) & 15) + carry;
            carry = d > 9;
            if (carry)
                d -= 10;
            r |= static_cast<std::uint32_t>(d & 15) << (4 * i);
        }
        std::uint16_t f = flags_nz(r, byte);
        if (carry)
            f |= C;
        set_flags(C | Z | N, f);
        return static_cast<std::uint16_t>(r);
    }

    int execute() {
        const std::uint16_t w = fetch();
        if ((w & 0xfc00) == 0x1000)
            return single(w);
        if ((w & 0xe000) == 0x2000)
            return jump(w);
        if (w >= 0x4000)
            return dual(w);
        illegal(w);
        return 1;
    }
    void illegal(std::uint16_t w) {
        if (!illegal_told_) {
            illegal_told_ = true;
            char s[80];
            std::snprintf(s, sizeof s, "the instruction %04Xh at %04Xh does not exist; it does nothing here", w, at_);
            warn("illegal-instruction", s);
        }
    }

    int jump(std::uint16_t w) {
        const bool n = r_[2] & N, z = r_[2] & Z, c = r_[2] & C, v = r_[2] & V;
        bool take = false;
        switch (w >> 10 & 7) {
        case 0: take = !z; break;
        case 1: take = z; break;
        case 2: take = !c; break;
        case 3: take = c; break;
        case 4: take = n; break;
        case 5: take = n == v; break;
        case 6: take = n != v; break;
        default: take = true; break;
        }
        if (take) {
            int offset = w & 0x3ff;
            if (offset & 0x200)
                offset -= 0x400;
            r_[0] = static_cast<std::uint16_t>(r_[0] + 2 * offset);
        }
        return 2;
    }

    int single(std::uint16_t w) {
        const int op = w >> 7 & 7, as = w >> 4 & 3, r = w & 15;
        const bool byte = w & 0x40;
        if (op == 6) { // RETI
            r_[2] = static_cast<std::uint16_t>(read(r_[1], false) & 0x1ff);
            r_[1] = static_cast<std::uint16_t>(r_[1] + 2);
            r_[0] = read(r_[1], false);
            r_[1] = static_cast<std::uint16_t>(r_[1] + 2);
            irq_dirty_ = true;
            update_clocks();
            return 5;
        }
        if (op == 7) {
            illegal(w);
            return 1;
        }
        Operand o = source(as, r, byte);
        static const int cycles[5][3] = {{1, 3, 4}, {3, 4, 4}, {3, 5, 5}, {3, 4, 5}, {4, 5, 5}};
        const int k = o.kind;
        auto store = [&](std::uint16_t v) {
            if (o.kind == Reg && o.reg >= 0)
                put(o.reg, v, byte);
            else if (o.kind != Reg)
                write(o.address, v, byte), late_ = true;
        };
        const std::uint16_t sign = byte ? 0x80 : 0x8000;
        switch (op) {
        case 0: { // RRC
            const std::uint16_t v = o.value, res = static_cast<std::uint16_t>((v >> 1) | (r_[2] & C ? sign : 0));
            set_flags(C | Z | N | V, static_cast<std::uint16_t>(flags_nz(res, byte) | (v & 1 ? C : 0)));
            store(res);
            return cycles[k][0];
        }
        case 1: { // SWPB
            store(static_cast<std::uint16_t>(o.value << 8 | o.value >> 8));
            return cycles[k][0];
        }
        case 2: { // RRA
            const std::uint16_t v = o.value, res = static_cast<std::uint16_t>((v >> 1) | (v & sign));
            set_flags(C | Z | N | V, static_cast<std::uint16_t>(flags_nz(res, byte) | (v & 1 ? C : 0)));
            store(res);
            return cycles[k][0];
        }
        case 3: { // SXT
            const std::uint16_t res = static_cast<std::uint16_t>(static_cast<std::int8_t>(o.value & 0xff));
            std::uint16_t f = flags_nz(res, false);
            if (res)
                f |= C;
            set_flags(C | Z | N | V, f);
            if (o.kind == Reg && o.reg >= 0)
                put(o.reg, res, false);
            else if (o.kind != Reg)
                write(o.address, res, false), late_ = true;
            return cycles[k][0];
        }
        case 4: // PUSH
            push(byte ? o.value & 0xff : o.value);
            return cycles[k][1];
        default: // CALL
            push(r_[0]);
            r_[0] = o.value & 0xfffe;
            return cycles[k][2];
        }
    }

    int dual(std::uint16_t w) {
        const int op = w >> 12, src = w >> 8 & 15, ad = w >> 7 & 1, as = w >> 4 & 3, dst = w & 15;
        const bool byte = w & 0x40;
        const Operand s = source(as, src, byte);
        int address = 0;
        std::uint16_t d = 0;
        if (ad) {
            const std::uint16_t x = fetch();
            address = dst == 0 ? (r_[0] - 2 + x) & 0xffff : dst == 2 ? x : (r_[dst] + x) & 0xffff;
            if (op != 4) // MOV does not read its destination
                d = read(address, byte);
        } else {
            d = byte ? r_[dst] & 0xff : r_[dst];
        }
        const std::uint16_t sign = byte ? 0x80 : 0x8000;
        std::uint16_t res = 0;
        bool keep = true;
        switch (op) {
        case 4: res = s.value; break;
        case 5: res = add(s.value, d, 0, byte); break;
        case 6: res = add(s.value, d, r_[2] & C, byte); break;
        case 7: res = add(static_cast<std::uint16_t>(~s.value), d, r_[2] & C, byte); break;
        case 8: res = add(static_cast<std::uint16_t>(~s.value), d, 1, byte); break;
        case 9: add(static_cast<std::uint16_t>(~s.value), d, 1, byte); keep = false; break;
        case 10: res = dadd(s.value, d, byte); break;
        case 11: { // BIT
            const std::uint16_t r = static_cast<std::uint16_t>(s.value & d);
            std::uint16_t f = flags_nz(r, byte);
            if (!(f & Z))
                f |= C;
            set_flags(C | Z | N | V, f);
            keep = false;
            break;
        }
        case 12: res = static_cast<std::uint16_t>(d & ~s.value); break;
        case 13: res = static_cast<std::uint16_t>(d | s.value); break;
        case 14: {
            res = static_cast<std::uint16_t>(d ^ s.value);
            std::uint16_t f = flags_nz(res, byte);
            if (!(f & Z))
                f |= C;
            if (s.value & d & sign)
                f |= V;
            set_flags(C | Z | N | V, f);
            break;
        }
        default: {
            res = static_cast<std::uint16_t>(d & s.value);
            std::uint16_t f = flags_nz(res, byte);
            if (!(f & Z))
                f |= C;
            set_flags(C | Z | N | V, f);
            break;
        }
        }
        if (keep) {
            if (ad)
                write(address, res, byte), late_ = true;
            else
                put(dst, res, byte);
        }
        static const int cycles[5][3] = {{1, 2, 4}, {2, 2, 5}, {2, 3, 5}, {2, 3, 5}, {3, 3, 6}};
        return cycles[s.kind][ad ? 2 : dst == 0 ? 1 : 0];
    }

    const Chip &c_;
    std::vector<std::uint8_t> mem_;
    std::array<Out, 128> shown_{};
    std::uint64_t before_ = 0;
    Time port_delay_ = 0;

    std::uint16_t r_[16] = {};
    std::uint16_t at_ = 0;
    std::uint64_t count_ = 0, cycles_ = 0;
    int busy_ = 0, irq_ = -1;
    bool hold_ = false, waking_ = false, held_ = false, dirty_ = false, late_ = false, irq_dirty_ = true, echo_ = false;
    bool illegal_told_ = false, dcor_told_ = false, fast_told_ = false, ftg_told_ = false, dog_told_ = false,
         ref_told_ = false, spi_told_ = false;

    std::uint8_t ie1_ = 0, ie2_ = 0, ifg1_ = 0, ifg2_ = 0, me1_ = 0, me2_ = 0;
    std::uint8_t out_[6] = {}, dir_[6] = {}, ifg_[6] = {}, ies_[6] = {}, ie_[6] = {}, sel_[6] = {}, sel2_[6] = {},
                 ren_[6] = {};
    int clock_out_ = 0;

    std::uint8_t dcoctl_ = 0x60, bcsctl1_ = 0x87, bcsctl2_ = 0, bcsctl3_ = 5;
    double dco_ps_ = 1e6, dco_phase_ = 0, mclk_ps_ = 1e6, smclk_ps_ = 1e6, aclk_ps_ = 30.5e6, lf_ps_ = 30.5e6;
    bool dco_on_ = false, dco_pending_ = false, vlo_pending_ = false, adc_osc_pending_ = false;
    int mclk_div_ = 0, smclk_div_ = 0, aclk_div_ = 0;
    Time lf_last_ = -kSec, xt2_last_ = -kSec;
    bool xt2_echo_ = false;

    std::uint8_t wdtctl_ = 0;
    int wdt_cnt_ = 0;
    std::uint8_t fctl1_ = 0, fctl2_ = 0x42, fctl3_ = 0x18;

    struct Timer {
        std::uint16_t ctl = 0, r = 0, cctl[7] = {}, ccr[7] = {}, cl[7] = {}; // cl: the compare latches of Timer_B
        int div = 0;
        bool down = false, out[7] = {};
    };
    Timer ta_[2];

    struct Multiplier {
        std::uint16_t op1 = 0, op2 = 0, sumext = 0;
        std::uint32_t res = 0;
        int mode = 0; // MPY, MPYS, MAC, MACS
    };
    Multiplier mpy_;

    std::uint16_t adc_ctl0_ = 0, adc_ctl1_ = 0, adc_mem_ = 0, adc_sa_ = 0x200, adc_value_ = 0;
    std::uint8_t adc_ae_ = 0, adc_dtc0_ = 0, adc_dtc1_ = 0;
    bool adc_busy_ = false, adc_sequence_ = false;
    int adc_left_ = 0, adc_count_ = 0, adc_channel_ = 0, adc_done_ = 0;

    std::uint8_t cactl1_ = 0, cactl2_ = 0, capd_ = 0;
    bool ca_out_ = false;
    Time ca_checked_ = 0;

    std::uint8_t usictl0_ = 1, usictl1_ = 1, usickctl_ = 0, usicnt_ = 0;
    std::uint16_t usisr_ = 0;
    bool usi_phase_ = false, usi_latch_ = true, usi_sda_low_ = false, usi_scl_low_ = false, usi_half_pending_ = false;
    int usi_div_ = 0;

    struct Usci {
        std::uint8_t ctl0 = 0, ctl1 = 1, br0 = 0, br1 = 0, mctl = 0, stat = 0, rxbuf = 0, txbuf = 0, i2cie = 0;
        std::uint16_t oa = 0, sa = 0;
        bool tx_full = false, starting = false, line = true;           // the UART transmitter
        unsigned frame = 0, rx_value = 0;
        int tx_bits = 0, tx_index = 0, wait = 0, rx_left = 0, rx_index = 0, rx_wait = 0, rx_next = 0;
        std::uint8_t shift = 0, in = 0;                                // SPI
        int edges = 0, div = 0;
        bool active = false, phase = false, out = false, half_pending = false;
    };
    Usci uc_[2];
    I2c i2c_;
    bool irda_told_ = false, multi_told_ = false, i2c10_told_ = false, i2c_told_ = false;

    struct Usart {
        std::uint8_t ctl = 1, tctl = 1, rctl = 0, mctl = 0, rx_buf = 0, tx_buf = 0, spi_shift = 0, spi_in = 0;
        std::uint16_t br = 0;
        bool tx_full = false, starting = false, line = true, simo = false, clk = false;
        unsigned frame = 0, rx_value = 0;
        int tx_bits = 0, tx_index = 0, wait = 0, rx_left = 0, rx_index = 0, rx_wait = 0, rx_next = 0;
    };
    Usart us_[2];
};

} // namespace theseus::msp430
