// ATmega328P and ATmega8515 microcontrollers, pin by pin. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Sources: Atmel ATmega328P datasheet (7810D-AVR-01/15), ATmega8515(L) datasheet (2512K-AVR-01/10), the AVR
// Instruction Set Manual (DS40002198A), and the register files of avr-libc.
//
// Each rising edge of the system clock is one cycle. An instruction does its work in its first cycle; what it
// writes to a port reaches the pin at the edge after its last cycle. Pins are read without the delay of the
// synchronizer. Peripherals count cycles; the watchdog, the EEPROM and the start-up times count real time.
//
// The fuses come from the HEX file (avr-libc puts its FUSES at 820000h, the EEPROM at 810000h), or from the
// parameters, or are those of a new chip.
//
// Left out: SPM and the lock bits, the synchronous modes of the USART, TWI slaves, timer 2 with its own watch
// crystal, the brown-out detector, debugWIRE, OSCCAL (the internal oscillator keeps its nominal frequency) and an
// external RC oscillator.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "disassemble/avr.h"
#include "theseus/image.h"
#include "theseus/module.h"

namespace theseus::avr {

// The interrupts, by what asks for them. Each chip lists them in the order of its vectors.
enum Source : std::uint8_t {
    Int0, Int1, Int2, Pcint0, Pcint1, Pcint2, Wdt, T2CompA, T2CompB, T2Ovf, T1Capt, T1CompA, T1CompB, T1Ovf,
    T0CompA, T0CompB, T0Ovf, Spi, Rxc, Udre, Txc, Adc, EeReady, AnaComp, Twi, SpmReady
};

// The I/O registers, by what they do. Each chip gives their data addresses.
enum Reg : std::uint8_t {
    None, PinA, PinB, PinC, PinD, PinE, DdrA, DdrB, DdrC, DdrD, DdrE, PortA, PortB, PortC, PortD, PortE,
    Sreg, Spl, Sph, Tifr0, Tifr1, Tifr2, Timsk0, Timsk1, Timsk2, Tifr, Timsk, Pcifr, Pcicr, Pcmsk0, Pcmsk1, Pcmsk2,
    Eifr, Eimsk, Eicra, Gifr, Gicr, Gpior0, Gpior1, Gpior2, Eecr, Eedr, Eearl, Eearh, Gtccr, Tccr0a, Tccr0b, Tccr0,
    Tcnt0, Ocr0a, Ocr0b, Spcr, Spsr, Spdr, Acsr, Smcr, Mcusr, Mcucsr, Mcucr, Emcucr, Sfior, Spmcsr, Wdtcsr, Clkpr,
    Prr, Osccal, Adcl, Adch, Adcsra, Adcsrb, Admux, Didr0, Didr1, Tccr1a, Tccr1b, Tccr1c, Tcnt1l, Tcnt1h, Icr1l,
    Icr1h, Ocr1al, Ocr1ah, Ocr1bl, Ocr1bh, Tccr2a, Tccr2b, Tcnt2, Ocr2a, Ocr2b, Assr, Twbr, Twsr, Twar, Twdr, Twcr,
    Twamr, Ucsra, Ucsrb, Ucsrc, Ubrrl, Ubrrh, Udr, UbrrhUcsrc
};

// A pin with a job besides its port, as port * 8 + bit; -1 where the chip has no such pin.
struct Special {
    int int0, int1, int2, t0, t1, icp, oc0a, oc0b, oc1a, oc1b, oc2a, oc2b, rxd, txd, ss, mosi, miso, sck, ain0,
        ain1, sda, scl, clko, ale, rd, wr;
};

struct Chip {
    bool m328; // otherwise an 8515
    int flash_words, ram_start, ram_end, eeprom_bytes, page_words;
    int ports;                 // which of A to E it has, from bit 0
    int first[5], count[5];    // the pins of each port
    int reset, xtal1, xtal2, aref, avcc, gnd;
    Special at;
    std::vector<Source> vectors; // from vector 1
    std::vector<std::pair<int, Reg>> regs;
    std::uint8_t fuses[3]; // of a new chip: low, high, extended
    std::uint16_t sp;      // after a reset
    double ee_ms;          // to erase and write a byte
    double bandgap;
};

// SREG
enum { C = 1, Z = 2, N = 4, V = 8, S = 16, H = 32, T = 64, I = 128 };

class Avr : public Module, public CpuDebug {
  public:
    Avr(const Chip &c, const Params &p, double fastest_mhz)
        : c_(c), flash_(2 * static_cast<std::size_t>(c.flash_words), 0xff), eeprom_(c.eeprom_bytes, 0xff),
          d_(c.ram_end + 1, 0), fastest_(static_cast<Time>(1e6 / fastest_mhz * 0.99) * (kNs / 1000)) {
        std::uint8_t fuses[3] = {c.fuses[0], c.fuses[1], c.fuses[2]};
        if (const std::string f = p.str("image"); !f.empty()) {
            load_image(f, flash_, Piece{0, 1, 0});
            load_image(f, eeprom_, Piece{0x810000, 1, 0});
            load_image(f, fuses, Piece{0x820000, 1, 0});
        }
        if (const std::string f = p.str("eeprom"); !f.empty())
            load_image(f, eeprom_);
        const char *names[3] = {"lfuse", "hfuse", "efuse"};
        for (int i = 0; i < 3; i++)
            if (const std::string v = p.str(names[i]); !v.empty())
                fuses[i] = static_cast<std::uint8_t>(std::stoul(v, nullptr, 16));
        lfuse_ = fuses[0], hfuse_ = fuses[1], efuse_ = fuses[2];
        for (const auto &[a, r] : c.regs)
            reg_[a] = r;
        for (int i = 0; i < 40; i++)
            pin_of_[i] = -1;
        for (int port = 0; port < 5; port++)
            for (int b = 0; b < c.count[port]; b++)
                pin_of_[port * 8 + b] = c.first[port] + b;
    }

    void start() override {
        port_delay_ = Delay{10, 20, 35}.at(corner());
        for (std::uint8_t &b : d_)
            b = static_cast<std::uint8_t>(random());
        decode_fuses();
        shown_.fill(Unknown);
        if (crystal_) {
            echo_ = is_analog(c_.xtal1) || is_analog(c_.xtal2);
            drive(c_.xtal1, Level::Z, 0);
            if (c_.xtal2 >= 0)
                drive(c_.xtal2, !bit(c_.xtal1), 0);
            sensitive(c_.xtal1, echo_ ? Edge::Both : Edge::Rise);
        } else {
            schedule(rc_period_, kClock);
        }
        if (c_.reset >= 0)
            sensitive(c_.reset, Edge::Both);
        mcusr_ = 1; // power-on
        held_ = c_.reset >= 0 && !bit(c_.reset);
        clear();
        starting_ = startup_clocks_ + 14;
        ready_ = timeout_;
        dog_fed_ = ready_;
        before_ = look();
        if (fuse_rstdisbl_)
            warn("not-simulated", "RSTDISBL is programmed: PC6 stays the reset pin here");
    }

    void on_change() override {
        if (crystal_ && changed(c_.xtal1)) {
            const bool v = bit(c_.xtal1);
            if (echo_ && c_.xtal2 >= 0 && !stopped_)
                drive(c_.xtal2, !v, ns(10));
            if (v && !stopped_) {
                require(now() - edge_, fastest_, "clock-fast", "the clock is faster than this chip allows");
                length_ = (now() - edge_) * divide_;
                edge_ = now();
                source_clock();
            }
        }
        if (c_.reset >= 0 && changed(c_.reset)) {
            const bool low = !bit(c_.reset);
            if (low && !held_) {
                mcusr_ |= 2; // external reset
                clear();
            } else if (!low && held_) {
                starting_ = 14;
                ready_ = now() + timeout_;
                dog_fed_ = ready_;
                if (stopped_)
                    restart_clock(), starting_ += startup_clocks_;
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
        if (tag == kClock) {
            if (stopped_ && sleep_mode() != 6 && sleep_mode() != 7)
                return; // the oscillator stopped; waking up starts it again
            schedule(rc_period_, kClock);
            source_clock();
        } else if (tag == kNap) {
            if (stopped_)
                nap();
        } else if (tag >= kBus) {
            bus_read(tag - kBus);
        }
    }

    std::vector<MemoryView> memories() override {
        return {{"EEPROM", eeprom_, true, true},
                {"SRAM", std::span(d_).subspan(static_cast<std::size_t>(c_.ram_start))},
                {"Flash", flash_, false, true}};
    }
    CpuDebug *debug() override { return this; }
    std::uint64_t pc() const override { return 2u * at_; }
    std::uint64_t instructions() const override { return count_; }
    std::int64_t code(std::uint64_t a) const override {
        return a & 1 || a >= flash_.size() ? -1 : word(static_cast<int>(a / 2));
    }
    std::uint64_t code_size() const override { return flash_.size(); }
    int code_digits() const override { return 4; }
    std::vector<std::string> spaces() const override { return {"data"}; } // registers, I/O and SRAM, as LD sees them
    Instruction disassemble(std::uint64_t a) const override {
        return stepped_over(
            avr_text([this](std::uint32_t w) -> long { return w < unsigned(c_.flash_words) ? word(int(w)) : -1; },
                     static_cast<std::uint32_t>(a / 2)),
            {"call", "rcall", "icall", "eicall"});
    }
    std::vector<RegisterView> registers() const override {
        std::vector<RegisterView> out{{"PC", 2u * at_, 16}, {"SP", sp_, 16}, {"SREG", sreg_, 8},
                                      {"X", pair(26), 16}, {"Y", pair(28), 16}, {"Z", pair(30), 16}};
        for (int i = 0; i < 32; i++)
            out.push_back({"R" + std::to_string(i), d_[i], 8});
        return out;
    }

  private:
    enum : std::uint32_t { kClock = 1, kNap = 2, kBus = 16 };

    // ------------------------------------------------------------ fuses, clocks and resets

    void decode_fuses() {
        const int ksel = lfuse_ & 15, sut = lfuse_ >> 4 & 3;
        const Time ms4 = ns(4.1e6), ms65 = ns(65e6), outs[4] = {0, ms4, ms65, ms65};
        crystal_ = true;
        startup_clocks_ = 6;
        timeout_ = outs[sut];
        if (c_.m328) {
            divide_ = lfuse_ & 0x80 ? 1 : 8;
            clkout_ = !(lfuse_ & 0x40);
            if (ksel == 2 || ksel == 3) {
                crystal_ = false;
                rc_period_ = ksel == 2 ? 125'000 : 7'812'500;
            } else if (ksel == 4 || ksel == 5) {
                startup_clocks_ = ksel & 1 ? 32768 : 1024;
            } else if (ksel >= 6) {
                crystal_clocks(ksel, sut);
            }
            boot_words_ = 256 << (3 - (hfuse_ >> 1 & 3));
            bootrst_ = !(hfuse_ & 1);
            wdton_ = !(hfuse_ & 0x10);
            fuse_rstdisbl_ = !(hfuse_ & 0x80);
        } else {
            divide_ = 1;
            if (ksel >= 1 && ksel <= 4) {
                crystal_ = false;
                rc_period_ = 1'000'000 >> (ksel - 1);
            } else if (ksel >= 5 && ksel <= 8) {
                warn("not-simulated", "an external RC oscillator is not simulated: XTAL1 is taken as an external clock");
            } else if (ksel == 9) {
                startup_clocks_ = 32768;
            } else if (ksel >= 10) {
                crystal_clocks(ksel, sut);
            }
            boot_words_ = 128 << (3 - (hfuse_ >> 1 & 3));
            bootrst_ = !(hfuse_ & 1);
            wdton_ = !(hfuse_ & 0x40);
        }
        xtal_pins_ = crystal_; // with the internal oscillator PB6 and PB7 of the 328P are port pins
        if (crystal_)
            rc_period_ = 0;
    }
    // Start-up of a crystal: clocks and the delay after a reset, by CKSEL0 and SUT.
    void crystal_clocks(int ksel, int sut) {
        const int which = (ksel & 1) << 2 | sut;
        static const int clocks[8] = {258, 258, 1024, 1024, 1024, 16384, 16384, 16384};
        static const double outs[8] = {4.1e6, 65e6, 0, 4.1e6, 65e6, 0, 4.1e6, 65e6};
        startup_clocks_ = clocks[which];
        timeout_ = ns(outs[which]);
    }

    int reset_vector() const { return bootrst_ ? c_.flash_words - boot_words_ : 0; }

    void clear() {
        pc_ = static_cast<std::uint16_t>(reset_vector());
        sp_ = c_.sp;
        sreg_ = 0;
        busy_ = 0, hold_ = false, sleeping_ = 0, stopped_ = false;
        for (int i = 0; i < 5; i++)
            port_[i] = ddr_[i] = 0;
        tccr0a_ = tccr0b_ = tcnt0_ = ocr0a_ = ocr0b_ = 0;
        tccr2a_ = tccr2b_ = tcnt2_ = ocr2a_ = ocr2b_ = assr_ = 0;
        t8_[0] = t8_[1] = {};
        tccr1a_ = tccr1b_ = 0, tcnt1_ = icr1_ = ocr1a_ = ocr1b_ = 0, buf1a_ = buf1b_ = 0, up1_ = true, block1_ = false;
        oc1_[0] = oc1_[1] = false;
        for (int i = 0; i < 3; i++)
            tifr_[i] = timsk_[i] = pcmsk_[i] = gpior_[i] = 0;
        pcicr_ = pcifr_ = eicra_ = eimsk_ = eifr_ = 0, isc2_ = false;
        pud_ = false, ivsel_ = false, se_ = false, sm_ = 0;
        sre_ = false, srl_ = 0, srw_[0] = srw_[1] = 0, xmbk_ = false, xmm_ = 0;
        gtccr_ = 0, pre_ = pre2_ = 0;
        eecr_ = 0, eedr_ = 0, eear_ = 0, ee_open_ = 0;
        spcr_ = spsr_ = 0, spi_left_ = 0, sck_ = false, mosi_ = false, miso_ = false;
        acsr_ = 0, aco_ = false;
        wdtcsr_ = (mcusr_ & 8) ? 8 : 0, wdt_open_ = 0, dog_fed_ = now();
        clkpr_ = 0, clkpr_open_ = 0, prr_ = 0;
        if (c_.m328)
            divide_ = lfuse_ & 0x80 ? 1 : 8;
        admux_ = adcsra_ = adcsrb_ = 0, adc_ = 0, adc_left_ = 0, adc_first_ = true, didr_[0] = didr_[1] = 0;
        twbr_ = twsr_ = 0, twar_ = 0xfe, twdr_ = 0xff, twcr_ = 0, twamr_ = 0, twi_op_ = 0, sda_low_ = scl_low_ = false;
        twsr_ = 0xf8;
        ucsra_ = 0x20, ucsrb_ = 0, ucsrc_ = 6, ubrr_ = 0, tx_bits_ = 0, tx_full_ = false, rx_left_ = 0, rx_count_ = 0,
        rx_high_ = true, tx_line_ = true;
        spmcsr_ = 0;
        irq_dirty_ = true;
        dirty_ = true;
        show(0);
    }

    void restart_clock() {
        stopped_ = false;
        if (crystal_)
            sensitive(c_.xtal1, echo_ ? Edge::Both : Edge::Rise);
        else
            schedule(rc_period_, kClock);
    }

    // A rising edge of the oscillator: the system clock prescaler.
    void source_clock() {
        if (++div_count_ < divide_)
            return;
        div_count_ = 0;
        if (clkout_) {
            const int pin = pin_of_[1 * 8 + 0];
            if (pin >= 0) {
                drive(pin, Level::High, port_delay_);
                drive(pin, Level::Low, port_delay_ + length_ / 2);
            }
        }
        tick();
    }

    // ------------------------------------------------------------ one cycle of the system clock

    void tick() {
        if (!crystal_)
            length_ = rc_period_ * divide_;
        if (held_)
            return;
        if (now() < ready_)
            return;
        if (starting_ > 0) {
            starting_--;
            return;
        }
        cycles_++;
        if (dirty_)
            show(0);
        // The watchdog runs on its own oscillator.
        if (dog_on() && now() - dog_fed_ >= dog_time())
            dog_bites();
        if (ee_open_)
            ee_open_--;
        if (wdt_open_)
            wdt_open_--;
        if (clkpr_open_)
            clkpr_open_--;
        if (ee_busy_ && now() >= ee_until_) {
            ee_busy_ = false;
            eecr_ &= ~2;
            irq_dirty_ = true;
        }
        if (sleeping_ != 1 || sm_ != 1) // the ADC noise reduction mode stops the I/O clock
            peripherals();
        if (adc_left_ && --adc_left_ == 0)
            converted();
        if (sleeping_) {
            if (pending() >= 0)
                wake(4);
            return;
        }
        if (busy_ > 0) {
            busy_--;
            return;
        }
        step();
    }

    void step() {
        if (sreg_ & I && !hold_) {
            if (const int v = pending(); v >= 0) {
                interrupt(v, 0);
                return;
            }
        }
        at_ = pc_;
        if (stop_before(2u * at_, count_)) // the debugger looks first; the next clock begins it again
            return;
        hold_ = false;
        op_ = word(pc_);
        pc_ = static_cast<std::uint16_t>((pc_ + 1) % c_.flash_words);
        count_++;
        accesses_ = 0, extra_ = 0;
        late_ = false;
        const int cycles = execute() + extra_;
        busy_ = cycles - 1;
        if (late_)
            show(cycles * length_);
    }

    void interrupt(int vector, int more) {
        accesses_ = 0, extra_ = 0;
        push_pc(pc_);
        sreg_ &= ~I;
        clear_source(c_.vectors[static_cast<std::size_t>(vector) - 1]);
        irq_dirty_ = true;
        const int base = ivsel_ ? c_.flash_words - boot_words_ : 0;
        pc_ = static_cast<std::uint16_t>(base + vector * (c_.m328 ? 2 : 1));
        busy_ = 3 + more + extra_;
    }

    void wake(int more) {
        sleeping_ = 0;
        if (sreg_ & I) {
            if (const int v = pending(); v >= 0) {
                interrupt(v, more);
                return;
            }
        }
        busy_ = more;
    }

    // ------------------------------------------------------------ interrupts

    bool active(Source s) const {
        switch (s) {
        case Int0: return eimsk_ & 1 && ((eicra_ & 3) == 0 ? !bit(pin_of_[c_.at.int0]) : eifr_ & 1);
        case Int1: return eimsk_ & 2 && ((eicra_ >> 2 & 3) == 0 ? !bit(pin_of_[c_.at.int1]) : eifr_ & 2);
        case Int2: return eimsk_ & 4 && eifr_ & 4;
        case Pcint0: case Pcint1: case Pcint2: return (pcicr_ & pcifr_) >> (s - Pcint0) & 1;
        case Wdt: return (wdtcsr_ & 0xc0) == 0xc0;
        case T2CompA: return timsk_[2] & tifr_[2] & 2;
        case T2CompB: return timsk_[2] & tifr_[2] & 4;
        case T2Ovf: return timsk_[2] & tifr_[2] & 1;
        case T1Capt: return timsk_[1] & tifr_[1] & 0x20;
        case T1CompA: return timsk_[1] & tifr_[1] & 2;
        case T1CompB: return timsk_[1] & tifr_[1] & 4;
        case T1Ovf: return timsk_[1] & tifr_[1] & 1;
        case T0CompA: return timsk_[0] & tifr_[0] & 2;
        case T0CompB: return timsk_[0] & tifr_[0] & 4;
        case T0Ovf: return timsk_[0] & tifr_[0] & 1;
        case Spi: return spcr_ & 0x80 && spsr_ & 0x80;
        case Rxc: return ucsrb_ & 0x80 && rx_count_;
        case Udre: return ucsrb_ & 0x20 && !tx_full_;
        case Txc: return ucsrb_ & 0x40 && ucsra_ & 0x40;
        case Adc: return adcsra_ & 0x08 && adcsra_ & 0x10;
        case EeReady: return eecr_ & 8 && !ee_busy_;
        case AnaComp: return acsr_ & 8 && acsr_ & 0x10;
        case Twi: return twcr_ & 1 && twcr_ & 0x80;
        case SpmReady: return false;
        }
        return false;
    }
    void clear_source(Source s) {
        switch (s) {
        case Int0: eifr_ &= ~1; break;
        case Int1: eifr_ &= ~2; break;
        case Int2: eifr_ &= ~4; break;
        case Pcint0: case Pcint1: case Pcint2: pcifr_ &= ~(1 << (s - Pcint0)); break;
        case Wdt:
            wdtcsr_ &= ~0x80;
            if (wdtcsr_ & 8)
                wdtcsr_ &= ~0x40; // the next time it resets
            break;
        case T2CompA: tifr_[2] &= ~2; break;
        case T2CompB: tifr_[2] &= ~4; break;
        case T2Ovf: tifr_[2] &= ~1; break;
        case T1Capt: tifr_[1] &= ~0x20; break;
        case T1CompA: tifr_[1] &= ~2; break;
        case T1CompB: tifr_[1] &= ~4; break;
        case T1Ovf: tifr_[1] &= ~1; break;
        case T0CompA: tifr_[0] &= ~2; break;
        case T0CompB: tifr_[0] &= ~4; break;
        case T0Ovf: tifr_[0] &= ~1; break;
        case Spi: spsr_ &= ~0x80; break;
        case Txc: ucsra_ &= ~0x40; break;
        case Adc: adcsra_ &= ~0x10; break;
        case AnaComp: acsr_ &= ~0x10; break;
        default: break;
        }
    }
    // The vector that would be taken now, or -1. Cached until a flag or an enable changes.
    int pending() {
        if (!irq_dirty_)
            return irq_;
        irq_dirty_ = false;
        irq_ = -1;
        for (std::size_t i = 0; i < c_.vectors.size(); i++)
            if (active(c_.vectors[i])) {
                irq_ = static_cast<int>(i) + 1;
                break;
            }
        // A low level on INT0 or INT1 lasts without a flag, so it is looked at again.
        if ((eimsk_ & 1 && !(eicra_ & 3)) || (eimsk_ & 2 && !(eicra_ & 12)))
            irq_dirty_ = true;
        return irq_;
    }

    // ------------------------------------------------------------ sleep and the watchdog

    int sleep_mode() const { return sm_; }

    void sleep() {
        if (!se_)
            return;
        const int mode = sleep_mode();
        if (mode == 0 || mode == 1) { // idle, ADC noise reduction
            sleeping_ = 1;
            if (mode == 1 && adcsra_ & 0x80 && !adc_left_)
                start_conversion();
            return;
        }
        sleeping_ = 2; // power-down, power-save, standby: the oscillator stops, except in standby
        stopped_ = true;
        if (crystal_ && mode != 6 && mode != 7)
            sensitive(c_.xtal1, Edge::None);
        nap();
    }
    void nap() {
        if (wake_now()) {
            wake_up();
            return;
        }
        if (dog_on())
            schedule(std::max<Time>(dog_fed_ + dog_time() - now(), kNs), kNap);
    }
    // What wakes it from power-down: a low level on INT0 or INT1, INT2, a pin change, the watchdog.
    bool wake_now() {
        if ((eimsk_ & 1 && !(eicra_ & 3) && !bit(pin_of_[c_.at.int0])) ||
            (eimsk_ & 2 && !(eicra_ & 12) && !bit(pin_of_[c_.at.int1])))
            return true;
        if (eimsk_ & eifr_ & 4 || pcicr_ & pcifr_)
            return true;
        if (dog_on() && now() - dog_fed_ >= dog_time()) {
            dog_bites();
            return wdtcsr_ & 0x80 || sleeping_ == 0;
        }
        return false;
    }
    void wake_up() {
        if (!stopped_)
            return;
        const bool kept = sleep_mode() == 6 || sleep_mode() == 7;
        if (crystal_ && !kept)
            sensitive(c_.xtal1, echo_ ? Edge::Both : Edge::Rise);
        stopped_ = false;
        if (!crystal_ && !kept)
            schedule(rc_period_, kClock);
        starting_ = kept ? 6 : startup_clocks_;
        sleeping_ = 1; // the next cycle takes the interrupt
        irq_dirty_ = true;
    }

    bool dog_on() const {
        if (c_.m328)
            return wdton_ || wdtcsr_ & 0x48;
        return wdton_ || wdtcsr_ & 8;
    }
    Time dog_time() const {
        if (c_.m328) {
            const int p = (wdtcsr_ & 7) | (wdtcsr_ >> 2 & 8);
            return ns(2048.0 / 128000 * 1e9 * (1 << std::min(p, 9))); // 2K to 1024K cycles of 128 kHz
        }
        return ns(16384.0e3 * (1 << (wdtcsr_ & 7))); // 16K to 2048K cycles of about 1 MHz at 5 V
    }
    void dog_bites() {
        dog_fed_ = now();
        if (c_.m328 && wdtcsr_ & 0x40 && !wdton_) { // interrupt first
            wdtcsr_ |= 0x80;
            irq_dirty_ = true;
            return;
        }
        mcusr_ |= 8;
        clear();
        starting_ = 14;
        ready_ = now() + timeout_;
        dog_fed_ = ready_; // it counts again when the reset ends
    }

    // ------------------------------------------------------------ the data space

    std::uint16_t word(int a) const {
        return static_cast<std::uint16_t>(flash_[2 * static_cast<std::size_t>(a)] |
                                          flash_[2 * static_cast<std::size_t>(a) + 1] << 8);
    }
    std::uint16_t pair(int r) const { return static_cast<std::uint16_t>(d_[r] | d_[r + 1] << 8); }
    void set_pair(int r, unsigned v) {
        d_[r] = static_cast<std::uint8_t>(v);
        d_[r + 1] = static_cast<std::uint8_t>(v >> 8);
    }

    bool external(int a) const { return a > c_.ram_end; }

    // `target` gets the byte: a register, or 32 and 33 for the high and low byte of the PC.
    void load(int a, int target) {
        a &= 0xffff;
        const int at = accesses_++;
        if (a < 0x20) {
            touching(0, std::uint64_t(a), 1, false, d_[a]);
            put(target, d_[a]);
        } else if (a < c_.ram_start) {
            put(target, read_io(a));
        } else if (!external(a)) {
            if (sre_)
                xmem(a, false, false, 0, at, target);
            touching(0, std::uint64_t(a), 1, false, d_[a]);
            put(target, d_[a]);
        } else if (sre_) {
            touching(0, std::uint64_t(a), 1, false, -1); // the byte comes from the bus later
            xmem(a, true, false, 0, at, target);
        } else {
            warn("no-memory", "a read where the chip has no memory");
            put(target, 0);
        }
    }
    void store(int a, std::uint8_t v) {
        a &= 0xffff;
        const int at = accesses_++;
        if (a < 0x20 || a >= c_.ram_start)
            touching(0, std::uint64_t(a), 1, true, v); // write_io() looks at the I/O registers
        if (a < 0x20) {
            d_[a] = v;
        } else if (a < c_.ram_start) {
            write_io(a, v);
        } else if (!external(a)) {
            if (sre_)
                xmem(a, false, true, v, at, 0);
            d_[a] = v;
        } else if (sre_) {
            xmem(a, true, true, v, at, 0);
        } else {
            warn("no-memory", "a write where the chip has no memory");
        }
    }
    void put(int target, std::uint8_t v) {
        if (target < 32)
            d_[target] = v;
        else if (target == 32)
            pc_ = static_cast<std::uint16_t>((pc_ & 0xff) | v << 8);
        else
            pc_ = static_cast<std::uint16_t>((pc_ & 0xff00) | v);
    }
    void push(std::uint8_t v) {
        store(sp_, v);
        sp_ = static_cast<std::uint16_t>(sp_ - 1);
        if (sp_ < c_.ram_start - 1)
            warn("stack", "the stack pointer went below the SRAM");
    }
    void pop(int target) {
        sp_ = static_cast<std::uint16_t>(sp_ + 1);
        load(sp_, target);
    }
    void push_pc(unsigned v) {
        push(static_cast<std::uint8_t>(v));
        push(static_cast<std::uint8_t>(v >> 8));
    }
    void pop_pc() {
        pop(32);
        pop(33);
        pc_ = static_cast<std::uint16_t>(pc_ % c_.flash_words);
    }

    // ------------------------------------------------------------ the external memory interface of the 8515

    int waits(int a) const { return srw_[srl_ && a >= (srl_ << 13) ? 1 : 0]; }
    static constexpr int kHigh[8] = {8, 7, 6, 5, 4, 2, 0, 0}; // address bits on port C, by XMM

    // A bus cycle that starts `at` accesses into the instruction. An internal one only moves ALE and the address.
    void xmem(int a, bool ext, bool write, std::uint8_t v, int at, int target) {
        const Time p = length_, t0 = static_cast<Time>(at) * 3 * p, d = port_delay_;
        const int w = ext ? waits(a) : 0, strobe = w == 0 ? 1 : w == 1 ? 2 : 3;
        if (ext)
            extra_ += w == 3 ? 4 : w + 1;
        const int ale = pin_of_[c_.at.ale], rd = pin_of_[c_.at.rd], wr = pin_of_[c_.at.wr];
        const int ad = c_.first[0], high = c_.first[2];
        drive(ale, Level::High, t0 + d, Strength::Strong, DelayMode::Transport);
        drive_bus(ad, 8, static_cast<std::uint64_t>(a & 0xff), t0 + p / 2 + d);
        if (kHigh[xmm_])
            drive_bus(high, kHigh[xmm_], static_cast<std::uint64_t>(a >> 8), t0 + p / 2 + d);
        drive(ale, Level::Low, t0 + p + d, Strength::Strong, DelayMode::Transport);
        if (!ext)
            return;
        const Time hold = t0 + p + d + ns(5), low = t0 + 3 * p / 2 + d, high_at = t0 + (2 * strobe + 3) * p / 2 + d;
        if (write) {
            drive_bus(ad, 8, v, hold);
            drive(wr, Level::Low, low, Strength::Strong, DelayMode::Transport);
            drive(wr, Level::High, high_at, Strength::Strong, DelayMode::Transport);
            bus_value_ = v;
        } else {
            release_ad(hold);
            drive(rd, Level::Low, low, Strength::Strong, DelayMode::Transport);
            drive(rd, Level::High, high_at, Strength::Strong, DelayMode::Transport);
            reads_[at & 3] = target;
            schedule(high_at - d - 1, kBus + static_cast<std::uint32_t>(at & 3));
        }
    }
    void release_ad(Time when) {
        const int ad = c_.first[0];
        for (int i = 0; i < 8; i++) {
            if (xmbk_)
                drive(ad + i, level(bus_value_ >> i & 1), when, Strength::Weak, DelayMode::Transport);
            else if (port_[0] >> i & 1 && !pud_)
                drive(ad + i, Level::High, when, Strength::Weak, DelayMode::Transport);
            else
                drive(ad + i, Level::Z, when, Strength::Strong, DelayMode::Transport);
        }
    }
    void bus_read(std::uint32_t which) {
        const auto v = static_cast<std::uint8_t>(
            sample(c_.first[0], 8, ns(c_.m328 ? 40 : 40), "xmem-setup", "data from the external memory came too late"));
        bus_value_ = v;
        put(reads_[which], v);
        if (reads_[which] >= 32)
            pc_ = static_cast<std::uint16_t>(pc_ % c_.flash_words);
    }
    void xmem_on(bool on) {
        if (on == sre_)
            return;
        sre_ = on;
        dirty_ = true;
        // The pins change hands: what the port showed is forgotten.
        for (int i : {c_.at.rd, c_.at.wr, c_.at.ale})
            shown_[pin_of_[i]] = Unknown;
        for (int i = 0; i < 16; i++)
            shown_[c_.first[i < 8 ? 0 : 2] + (i & 7)] = Unknown;
        if (on) {
            drive(pin_of_[c_.at.rd], Level::High, port_delay_);
            drive(pin_of_[c_.at.wr], Level::High, port_delay_);
            drive(pin_of_[c_.at.ale], Level::Low, port_delay_);
            release_ad(port_delay_ + ns(20)); // after ALE is low, so that a latch keeps what it has
        }
    }
    bool owned(int port, int b) const { // by the external memory interface
        if (!sre_)
            return false;
        if (port == 0)
            return true;
        if (port == 2)
            return b < kHigh[xmm_];
        const int at = port * 8 + b;
        return at == c_.at.rd || at == c_.at.wr || at == c_.at.ale;
    }

    // ------------------------------------------------------------ I/O registers

    std::uint8_t pins_of(int port) {
        std::uint8_t v = static_cast<std::uint8_t>(bus(c_.first[port], c_.count[port]));
        if (c_.m328 && port == 1 && xtal_pins_)
            v &= 0x3f;
        return v;
    }

    // The I/O registers as the instructions read them, which the watchpoints see.
    std::uint8_t read_io(int a) {
        const std::uint8_t v = read_io_unwatched(a);
        touching(0, std::uint64_t(a), 1, false, v);
        return v;
    }
    std::uint8_t read_io_unwatched(int a) {
        const Reg r = reg_[a];
        switch (r) {
        case PinA: case PinB: case PinC: case PinD: case PinE: return pins_of(r - PinA);
        case DdrA: case DdrB: case DdrC: case DdrD: case DdrE: return ddr_[r - DdrA];
        case PortA: case PortB: case PortC: case PortD: case PortE: return port_[r - PortA];
        case Sreg: return sreg_;
        case Spl: return static_cast<std::uint8_t>(sp_);
        case Sph: return static_cast<std::uint8_t>(sp_ >> 8);
        case Tifr0: case Tifr1: case Tifr2: return tifr_[r - Tifr0];
        case Timsk0: case Timsk1: case Timsk2: return timsk_[r - Timsk0];
        case Tifr: return combined(tifr_);
        case Timsk: return combined(timsk_);
        case Pcifr: return pcifr_;
        case Pcicr: return pcicr_;
        case Pcmsk0: case Pcmsk1: case Pcmsk2: return pcmsk_[r - Pcmsk0];
        case Eifr: return eifr_;
        case Eimsk: return eimsk_;
        case Eicra: return eicra_;
        case Gifr: return static_cast<std::uint8_t>((eifr_ & 1) << 6 | (eifr_ & 2) << 6 | (eifr_ & 4) << 3);
        case Gicr: return static_cast<std::uint8_t>((eimsk_ & 1) << 6 | (eimsk_ & 2) << 6 | (eimsk_ & 4) << 3 | ivsel_ << 1);
        case Gpior0: case Gpior1: case Gpior2: return gpior_[r - Gpior0];
        case Eecr: return static_cast<std::uint8_t>(eecr_ | (ee_busy_ ? 2 : 0) | (ee_open_ ? 4 : 0));
        case Eedr: return eedr_;
        case Eearl: return static_cast<std::uint8_t>(eear_);
        case Eearh: return static_cast<std::uint8_t>(eear_ >> 8);
        case Gtccr: return gtccr_;
        case Tccr0a: return tccr0a_;
        case Tccr0b: return static_cast<std::uint8_t>(tccr0b_ & 0x0f);
        case Tccr0:
            return static_cast<std::uint8_t>((tccr0a_ & 1) << 6 | (tccr0a_ >> 2 & 0x30) | (tccr0a_ & 2) << 2 | (tccr0b_ & 7));
        case Tcnt0: return tcnt0_;
        case Ocr0a: return ocr0a_;
        case Ocr0b: return ocr0b_;
        case Spcr: return spcr_;
        case Spsr:
            spif_seen_ = spsr_ & 0x80;
            return spsr_;
        case Spdr:
            if (spif_seen_)
                spsr_ &= ~0xc0, spif_seen_ = false, irq_dirty_ = true;
            return spdr_in_;
        case Acsr:
            compare();
            return static_cast<std::uint8_t>((acsr_ & ~0x20) | (aco_ ? 0x20 : 0));
        case Smcr: return static_cast<std::uint8_t>(sm_ << 1 | se_);
        case Mcusr: return mcusr_;
        case Mcucsr: return static_cast<std::uint8_t>((mcusr_ & 15) | (sm_ & 4) << 3);
        case Mcucr:
            if (c_.m328)
                return static_cast<std::uint8_t>(pud_ << 4 | ivsel_ << 1);
            return static_cast<std::uint8_t>(sre_ << 7 | (srw_[1] & 1) << 6 | se_ << 5 | (sm_ & 2) << 3 | (eicra_ & 15));
        case Emcucr:
            return static_cast<std::uint8_t>((sm_ & 1) << 7 | srl_ << 4 | srw_[0] << 2 | (srw_[1] >> 1) << 1 | isc2_);
        case Sfior: return static_cast<std::uint8_t>(xmbk_ << 6 | xmm_ << 3 | pud_ << 2);
        case Spmcsr: return spmcsr_;
        case Wdtcsr: return static_cast<std::uint8_t>(c_.m328 ? wdtcsr_ : wdtcsr_ & 0x1f);
        case Clkpr: return clkpr_;
        case Prr: return prr_;
        case Osccal: return 0x80;
        case Adcl:
            adc_locked_ = true;
            return static_cast<std::uint8_t>(adlar() ? adc_ << 6 : adc_);
        case Adch:
            adc_locked_ = false;
            return static_cast<std::uint8_t>(adlar() ? adc_ >> 2 : adc_ >> 8);
        case Adcsra: return adcsra_;
        case Adcsrb: return adcsrb_;
        case Admux: return admux_;
        case Didr0: case Didr1: return didr_[r - Didr0];
        case Tccr1a: return tccr1a_;
        case Tccr1b: return tccr1b_;
        case Tccr1c: return 0;
        case Tcnt1l: temp_ = static_cast<std::uint8_t>(tcnt1_ >> 8); return static_cast<std::uint8_t>(tcnt1_);
        case Icr1l: temp_ = static_cast<std::uint8_t>(icr1_ >> 8); return static_cast<std::uint8_t>(icr1_);
        case Ocr1al: return static_cast<std::uint8_t>(ocr1a_);
        case Ocr1bl: return static_cast<std::uint8_t>(ocr1b_);
        case Ocr1ah: return static_cast<std::uint8_t>(ocr1a_ >> 8);
        case Ocr1bh: return static_cast<std::uint8_t>(ocr1b_ >> 8);
        case Tcnt1h: case Icr1h: return temp_;
        case Tccr2a: return tccr2a_;
        case Tccr2b: return static_cast<std::uint8_t>(tccr2b_ & 0x0f);
        case Tcnt2: return tcnt2_;
        case Ocr2a: return ocr2a_;
        case Ocr2b: return ocr2b_;
        case Assr: return assr_;
        case Twbr: return twbr_;
        case Twsr: return twsr_;
        case Twar: return twar_;
        case Twdr: return twdr_;
        case Twcr: return static_cast<std::uint8_t>(twcr_);
        case Twamr: return twamr_;
        case Ucsra: return static_cast<std::uint8_t>((ucsra_ & 0x43) | (rx_count_ ? 0x80 : 0) | (tx_full_ ? 0 : 0x20) |
                                                     (rx_count_ ? rx_flags_[0] : 0));
        case Ucsrb: return static_cast<std::uint8_t>((ucsrb_ & ~2) | (rx_count_ && rx_nine_[0] ? 2 : 0));
        case Ucsrc: return ucsrc_;
        case Ubrrl: return static_cast<std::uint8_t>(ubrr_);
        case Ubrrh: return static_cast<std::uint8_t>(ubrr_ >> 8);
        case UbrrhUcsrc: // UCSRC when read twice in a row
            if (ucsrc_read_ == count_ - 1 || ucsrc_read_ == count_) {
                ucsrc_read_ = ~std::uint64_t(0) >> 1;
                return static_cast<std::uint8_t>(0x80 | ucsrc_);
            }
            ucsrc_read_ = count_;
            return static_cast<std::uint8_t>(ubrr_ >> 8);
        case Udr: return receive();
        case None: break;
        }
        return d_[a]; // a register that does not exist
    }

    // TIFR and TIMSK of the 8515: timer 1 in bits 7 to 3, timer 0 in bits 1 and 0.
    static std::uint8_t combined(const std::uint8_t (&v)[3]) {
        return static_cast<std::uint8_t>((v[1] & 1) << 7 | (v[1] & 2) << 5 | (v[1] & 4) << 3 | (v[1] & 0x20) >> 2 |
                                         (v[0] & 1) << 1 | (v[0] >> 1 & 1));
    }
    static void split(std::uint8_t (&v)[3], std::uint8_t x) {
        v[1] = static_cast<std::uint8_t>((x >> 7 & 1) | (x >> 5 & 2) | (x >> 3 & 4) | (x << 2 & 0x20));
        v[0] = static_cast<std::uint8_t>((x >> 1 & 1) | (x << 1 & 2));
    }

    void write_io(int a, std::uint8_t v) {
        touching(0, std::uint64_t(a), 1, true, v);
        const Reg r = reg_[a];
        irq_dirty_ = true;
        switch (r) {
        case PinA: case PinB: case PinC: case PinD: case PinE:
            if (c_.m328) { // writing ones toggles the port
                port_[r - PinA] ^= v;
                late_ = dirty_ = true;
            }
            break;
        case DdrA: case DdrB: case DdrC: case DdrD: case DdrE: ddr_[r - DdrA] = v, late_ = dirty_ = true; break;
        case PortA: case PortB: case PortC: case PortD: case PortE: port_[r - PortA] = v, late_ = dirty_ = true; break;
        case Sreg: sreg_ = v; break;
        case Spl: sp_ = static_cast<std::uint16_t>((sp_ & 0xff00) | v); break;
        case Sph: sp_ = static_cast<std::uint16_t>((sp_ & 0xff) | v << 8); break;
        case Tifr0: case Tifr1: case Tifr2: tifr_[r - Tifr0] &= ~v; break;
        case Timsk0: case Timsk1: case Timsk2: timsk_[r - Timsk0] = v; break;
        case Tifr: {
            std::uint8_t x[3] = {};
            split(x, v);
            tifr_[0] &= ~x[0], tifr_[1] &= ~x[1];
            break;
        }
        case Timsk: split(timsk_, v); break;
        case Pcifr: pcifr_ &= ~v; break;
        case Pcicr: pcicr_ = v & 7; listen(); break;
        case Pcmsk0: case Pcmsk1: case Pcmsk2: pcmsk_[r - Pcmsk0] = v; listen(); break;
        case Eifr: eifr_ &= ~v; break;
        case Eimsk: eimsk_ = v & 3; break;
        case Eicra: eicra_ = v & 15; break;
        case Gifr: eifr_ &= ~((v >> 6 & 1) | (v >> 6 & 2) | (v >> 3 & 4)); break;
        case Gicr:
            eimsk_ = static_cast<std::uint8_t>((v >> 6 & 1) | (v >> 6 & 2) | (v >> 3 & 4));
            if (ivce_open_ > count_)
                ivsel_ = v & 2;
            ivce_open_ = v & 1 ? count_ + 4 : 0;
            break;
        case Gpior0: case Gpior1: case Gpior2: gpior_[r - Gpior0] = v; break;
        case Eecr: eeprom_control(v); break;
        case Eedr: eedr_ = v; break;
        case Eearl: eear_ = static_cast<std::uint16_t>((eear_ & 0xff00) | v); break;
        case Eearh: eear_ = static_cast<std::uint16_t>((eear_ & 0xff) | v << 8); break;
        case Gtccr:
            gtccr_ = v & 0x80 ? v & 0x83 : 0;
            if (v & 1) pre_ = 0;
            if (v & 2) pre2_ = 0;
            break;
        case Tccr0a: tccr0a_ = v & 0xf3, late_ = dirty_ = true; break;
        case Tccr0b: force8(0, v); tccr0b_ = v & 0x0f; break;
        case Tccr0:
            tccr0a_ = static_cast<std::uint8_t>((v >> 6 & 1) | (v >> 2 & 2) | (v << 2 & 0xc0));
            tccr0b_ = v & 7;
            if (v & 0x80)
                force8(0, 0x80);
            late_ = dirty_ = true;
            break;
        case Tcnt0: tcnt0_ = v, t8_[0].block = true; break;
        case Ocr0a: ocr0a_ = v; if (!pwm8(0)) t8_[0].bufa = v; break;
        case Ocr0b: ocr0b_ = v; if (!pwm8(0)) t8_[0].bufb = v; break;
        case Spcr: spcr_ = v; spi_mode(); break;
        case Spsr: spsr_ = static_cast<std::uint8_t>((spsr_ & 0xc0) | (v & 1)); break;
        case Spdr: // reading SPSR with SPIF set, then reading or writing SPDR, clears SPIF and WCOL
            if (spif_seen_)
                spsr_ &= ~0xc0, spif_seen_ = false, irq_dirty_ = true;
            spi_write(v);
            break;
        case Acsr:
            acsr_ = static_cast<std::uint8_t>((acsr_ & 0x10 & ~v) | (v & 0xcf));
            compare();
            break;
        case Smcr: se_ = v & 1, sm_ = v >> 1 & 7; break;
        case Mcusr: mcusr_ &= v; break;
        case Mcucsr: mcusr_ = static_cast<std::uint8_t>(mcusr_ & v & 15), sm_ = static_cast<std::uint8_t>((sm_ & 3) | (v >> 3 & 4)); break;
        case Mcucr:
            if (c_.m328) {
                pud_ = v & 0x10;
                if (ivce_open_ > count_)
                    ivsel_ = v & 2;
                ivce_open_ = v & 1 ? count_ + 4 : 0;
            } else {
                xmem_on(v & 0x80);
                srw_[1] = static_cast<std::uint8_t>((srw_[1] & 2) | (v >> 6 & 1));
                se_ = v & 0x20;
                sm_ = static_cast<std::uint8_t>((sm_ & 5) | (v >> 3 & 2));
                eicra_ = v & 15;
            }
            late_ = dirty_ = true;
            break;
        case Emcucr:
            sm_ = static_cast<std::uint8_t>((sm_ & 6) | (v >> 7 & 1));
            srl_ = v >> 4 & 7;
            srw_[0] = v >> 2 & 3;
            srw_[1] = static_cast<std::uint8_t>((srw_[1] & 1) | (v & 2));
            isc2_ = v & 1;
            break;
        case Sfior:
            xmbk_ = v & 0x40, xmm_ = v >> 3 & 7, pud_ = v & 4;
            if (v & 1)
                pre_ = 0;
            late_ = dirty_ = true;
            break;
        case Spmcsr:
            spmcsr_ = v;
            if (v & 1)
                warn("not-simulated", "SPM is not simulated: the program cannot write its own flash");
            break;
        case Wdtcsr: watchdog_control(v); break;
        case Clkpr:
            if (v == 0x80) {
                clkpr_open_ = 4;
            } else if (clkpr_open_ && !(v & 0x80)) {
                clkpr_ = v & 15;
                divide_ = 1 << std::min(clkpr_ & 15, 8);
                clkpr_open_ = 0;
            }
            break;
        case Prr: prr_ = v; break;
        case Osccal: break;
        case Adcl: case Adch: break;
        case Adcsra: adc_control(v); break;
        case Adcsrb: adcsrb_ = v & 0x47; break;
        case Admux: admux_ = v & 0xef; break;
        case Didr0: case Didr1: didr_[r - Didr0] = v; break;
        case Tccr1a: tccr1a_ = v, late_ = dirty_ = true; break;
        case Tccr1b: tccr1b_ = v & 0xdf; listen(); break;
        case Tccr1c: force1(v); break;
        case Tcnt1h: case Icr1h: case Ocr1ah: case Ocr1bh: temp_ = v; break;
        case Tcnt1l: tcnt1_ = static_cast<std::uint16_t>(temp_ << 8 | v), block1_ = true; break;
        case Icr1l: icr1_ = static_cast<std::uint16_t>(temp_ << 8 | v); break;
        case Ocr1al:
            ocr1a_ = static_cast<std::uint16_t>(temp_ << 8 | v);
            if (!pwm1()) buf1a_ = ocr1a_;
            break;
        case Ocr1bl:
            ocr1b_ = static_cast<std::uint16_t>(temp_ << 8 | v);
            if (!pwm1()) buf1b_ = ocr1b_;
            break;
        case Tccr2a: tccr2a_ = v & 0xf3, late_ = dirty_ = true; break;
        case Tccr2b: force8(1, v); tccr2b_ = v & 0x0f; break;
        case Tcnt2: tcnt2_ = v, t8_[1].block = true; break;
        case Ocr2a: ocr2a_ = v; if (!pwm8(1)) t8_[1].bufa = v; break;
        case Ocr2b: ocr2b_ = v; if (!pwm8(1)) t8_[1].bufb = v; break;
        case Assr:
            assr_ = v & 0x60;
            if (v & 0x20)
                warn("not-simulated", "timer 2 with its own watch crystal is not simulated");
            break;
        case Twbr: twbr_ = v; break;
        case Twsr: twsr_ = static_cast<std::uint8_t>((twsr_ & 0xf8) | (v & 3)); break;
        case Twar: twar_ = v; break;
        case Twdr:
            if (twcr_ & 0x80)
                twdr_ = v;
            else
                twcr_ |= 8; // write collision
            break;
        case Twcr: twi_control(v); break;
        case Twamr: twamr_ = v & 0xfe; break;
        case Ucsra:
            ucsra_ = static_cast<std::uint8_t>((ucsra_ & 0x40 & ~(v & 0x40)) | (v & 3));
            break;
        case Ucsrb: usart_control(v); break;
        case Ucsrc: ucsrc_ = v; usart_format(); break;
        case Ubrrl: ubrr_ = static_cast<std::uint16_t>((ubrr_ & 0xf00) | v); break;
        case Ubrrh: ubrr_ = static_cast<std::uint16_t>((ubrr_ & 0xff) | (v & 15) << 8); break;
        case UbrrhUcsrc:
            if (v & 0x80)
                ucsrc_ = v & 0x7f, usart_format();
            else
                ubrr_ = static_cast<std::uint16_t>((ubrr_ & 0xff) | (v & 15) << 8);
            break;
        case Udr: transmit(v); break;
        case None: d_[a] = v; break;
        }
    }

    // SBI and CBI. On the 328P they change only their own bit of a register with flags.
    void io_bit(int a, int b, bool set) {
        const Reg r = reg_[a];
        if (c_.m328 && (r == Tifr0 || r == Tifr1 || r == Tifr2 || r == Pcifr || r == Eifr)) {
            if (set)
                write_io(a, static_cast<std::uint8_t>(1 << b));
            return;
        }
        if (c_.m328 && r >= PinA && r <= PinE) {
            if (set)
                write_io(a, static_cast<std::uint8_t>(1 << b));
            return;
        }
        const std::uint8_t v = r >= PinA && r <= PinE ? 0 : read_io(a);
        write_io(a, static_cast<std::uint8_t>(set ? v | 1 << b : v & ~(1 << b)));
    }

    // ------------------------------------------------------------ EEPROM

    void eeprom_control(std::uint8_t v) {
        const int mask = c_.m328 ? 0x3b : 0x0b;
        eecr_ = static_cast<std::uint8_t>((eecr_ & ~mask & ~4) | (v & mask & ~3));
        if (v & 4 && !(v & 2)) {
            ee_open_ = 4;
            return;
        }
        if (v & 1) { // read
            if (ee_busy_)
                warn("eeprom-busy", "an EEPROM read while a write goes on");
            eedr_ = eeprom_[eear_ % c_.eeprom_bytes];
            busy_ += 4;
        }
        if (v & 2) {
            if (!ee_open_) {
                warn("eeprom-sequence", "EEPE set without EEMPE in the four cycles before");
                return;
            }
            if (ee_busy_)
                return;
            std::uint8_t &cell = eeprom_[eear_ % c_.eeprom_bytes];
            const int mode = c_.m328 ? eecr_ >> 4 & 3 : 0;
            double ms = c_.ee_ms;
            if (mode == 0)
                cell = eedr_;
            else if (mode == 1)
                cell = 0xff, ms /= 2;
            else
                cell &= eedr_, ms /= 2;
            ee_busy_ = true;
            ee_until_ = now() + ns(ms * 1e6);
            ee_open_ = 0;
            busy_ += 2;
        }
    }

    // ------------------------------------------------------------ watchdog control

    // The timer starts from zero when the watchdog is switched on; otherwise only WDR resets it.
    void watchdog_control(std::uint8_t v) {
        const bool was = dog_on();
        watchdog_bits(v);
        if (!was && dog_on())
            dog_fed_ = now();
    }
    void watchdog_bits(std::uint8_t v) {
        if (c_.m328) {
            if (v & 0x80)
                wdtcsr_ &= ~0x80; // the flag is cleared by a one
            const bool open = wdt_open_;
            if ((v & 0x18) == 0x18) {
                wdt_open_ = 4;
                wdtcsr_ = static_cast<std::uint8_t>((wdtcsr_ & 0xa7) | (v & 0x40) | 0x18);
                return;
            }
            std::uint8_t keep = static_cast<std::uint8_t>((wdtcsr_ & 0x80) | (v & 0x40));
            if (open) {
                keep |= v & 0x2f;
                wdt_open_ = 0;
            } else {
                keep |= static_cast<std::uint8_t>((wdtcsr_ & 0x2f) | (v & 8)); // WDE can only be set
            }
            if (mcusr_ & 8)
                keep |= 8; // WDRF keeps it on
            wdtcsr_ = keep;
        } else {
            if ((v & 0x18) == 0x18) {
                wdt_open_ = 4;
                wdtcsr_ |= 0x18;
                return;
            }
            if (wdt_open_)
                wdtcsr_ = v & 0x0f, wdt_open_ = 0;
            else
                wdtcsr_ = static_cast<std::uint8_t>((wdtcsr_ & 0x0f) | (v & 8));
        }
    }

    // ------------------------------------------------------------ pins

    // Pins that are watched: INT, pin change, timer inputs and the SPI slave.
    std::uint64_t look() {
        std::uint64_t v = 0;
        for (int at : watched_)
            v |= std::uint64_t(bit(pin_of_[at])) << at;
        return v;
    }
    void listen() {
        std::vector<int> w;
        const Special &s = c_.at;
        for (int at : {s.int0, s.int1, s.int2, s.t0, s.t1, s.icp})
            if (at >= 0 && pin_of_[at] >= 0)
                w.push_back(at);
        if (c_.m328)
            for (int g = 0; g < 3; g++)
                for (int b = 0; b < 8; b++)
                    if (pcmsk_[g] >> b & 1) {
                        const int at = (g + 1) * 8 + b;
                        if (pin_of_[at] >= 0 && std::find(w.begin(), w.end(), at) == w.end())
                            w.push_back(at);
                    }
        if (spi_slave())
            for (int at : {s.ss, s.sck})
                if (std::find(w.begin(), w.end(), at) == w.end())
                    w.push_back(at);
        for (int at : w)
            sensitive(pin_of_[at], Edge::Both);
        watched_ = std::move(w);
        before_ = look();
    }

    void edges(std::uint64_t pins, std::uint64_t moved) {
        auto is = [&](int at) { return at >= 0 && moved >> at & 1; };
        auto high = [&](int at) { return bool(pins >> at & 1); };
        const Special &s = c_.at;
        for (int i = 0; i < 2; i++) {
            const int at = i ? s.int1 : s.int0, mode = eicra_ >> (2 * i) & 3;
            if (is(at) && mode && (mode == 1 || high(at) == (mode == 3)))
                eifr_ |= 1 << i;
        }
        if (is(s.int2) && high(s.int2) == isc2_)
            eifr_ |= 4;
        if (c_.m328)
            for (int g = 0; g < 3; g++)
                if (moved >> ((g + 1) * 8) & pcmsk_[g])
                    pcifr_ |= 1 << g;
        if (is(s.t0) && (tccr0b_ & 7) >= 6 && high(s.t0) == ((tccr0b_ & 7) == 7))
            t0_edges_++;
        if (is(s.t1) && (tccr1b_ & 7) >= 6 && high(s.t1) == ((tccr1b_ & 7) == 7))
            t1_edges_++;
        if (is(s.icp) && !(acsr_ & 4) && high(s.icp) == bool(tccr1b_ & 0x40))
            capture();
        if (spi_slave() && (is(s.ss) || is(s.sck)))
            spi_slave_edge(is(s.ss), high(s.ss), is(s.sck), high(s.sck));
        irq_dirty_ = true;
        if (stopped_ && wake_now())
            wake_up();
    }

    enum Out : std::uint8_t { Low, High, Open, Pulled, Unknown };
    void set(int pin, Out v, Time extra) {
        if (pin < 0 || shown_[pin] == v)
            return;
        shown_[pin] = v;
        if (v == Pulled)
            drive(pin, Level::High, port_delay_ + extra, Strength::Weak, DelayMode::Transport);
        else
            drive(pin, v == Low ? Level::Low : v == High ? Level::High : Level::Z, port_delay_ + extra,
                  Strength::Strong, DelayMode::Transport);
    }

    // What one pin shows, with the functions that take it over.
    Out output(int port, int b) const {
        const int at = port * 8 + b;
        const Special &s = c_.at;
        bool out = ddr_[port] >> b & 1, v = port_[port] >> b & 1;
        if (at == s.oc0a && com8(0, 0)) v = t8_[0].oca;
        else if (at == s.oc0b && com8(0, 1)) v = t8_[0].ocb;
        else if (at == s.oc2a && com8(1, 0)) v = t8_[1].oca;
        else if (at == s.oc2b && com8(1, 1)) v = t8_[1].ocb;
        else if (at == s.oc1a && tccr1a_ & 0xc0) v = oc1_[0];
        else if (at == s.oc1b && tccr1a_ & 0x30) v = oc1_[1];
        if (spcr_ & 0x40) {
            const bool master = spcr_ & 0x10;
            if (at == s.mosi) master ? v = mosi_ : out = false;
            else if (at == s.sck) master ? v = sck_ : out = false;
            else if (at == s.miso) master ? out = false : v = miso_;
            else if (at == s.ss && !master) out = false;
        }
        if (ucsrb_ & 0x08 && at == s.txd)
            out = true, v = tx_line_;
        if (ucsrb_ & 0x10 && at == s.rxd)
            out = false;
        if (twcr_ & 4 && (at == s.sda || at == s.scl)) {
            if (at == s.sda ? sda_low_ : scl_low_)
                return Low;
            out = false;
        }
        if (out)
            return v ? High : Low;
        return v && !pud_ ? Pulled : Open;
    }
    void show_pin(int port, int b, Time extra) {
        const int pin = pin_of_[port * 8 + b];
        if (pin < 0 || owned(port, b))
            return;
        if (c_.m328 && port == 1 && b >= 6 && xtal_pins_)
            return;
        if (c_.m328 && clkout_ && port == 1 && b == 0)
            return;
        set(pin, output(port, b), extra);
    }
    void show_at(int at) {
        if (at >= 0)
            show_pin(at >> 3, at & 7, 0);
    }
    void show(Time extra) {
        dirty_ = false;
        for (int port = 0; port < 5; port++)
            for (int b = 0; b < c_.count[port]; b++)
                show_pin(port, b, extra);
    }

    // ------------------------------------------------------------ peripherals, once in each cycle

    void peripherals() {
        if (!(gtccr_ & 0x80) || !(gtccr_ & 1))
            pre_ = (pre_ + 1) & 1023;
        if (!(gtccr_ & 0x80) || !(gtccr_ & 2))
            pre2_ = (pre2_ + 1) & 1023;
        if (tccr0b_ & 7)
            clock8(0);
        if (tccr1b_ & 7)
            clock1();
        if (c_.m328 && tccr2b_ & 7)
            clock8(1);
        if (ucsrb_ & 0x18)
            usart();
        if (spi_left_ && spcr_ & 0x10)
            spi_master();
        if (twi_op_)
            twi();
        if (acsr_ & 0x0c && !(acsr_ & 0x80) && (cycles_ & 7) == 0)
            compare();
    }

    // ------------------------------------------------------------ timers 0 and 2

    struct Timer8 {
        std::uint8_t bufa = 0, bufb = 0;
        bool down = false, block = false, oca = false, ocb = false;
    };
    std::uint8_t &tccra(int t) { return t ? tccr2a_ : tccr0a_; }
    std::uint8_t &tccrb(int t) { return t ? tccr2b_ : tccr0b_; }
    const std::uint8_t &tccra(int t) const { return t ? tccr2a_ : tccr0a_; }
    const std::uint8_t &tccrb(int t) const { return t ? tccr2b_ : tccr0b_; }
    int wgm8(int t) const { return (tccrb(t) >> 1 & 4) | (tccra(t) & 3); }
    bool pwm8(int t) const { const int w = wgm8(t); return w == 1 || w == 3 || w == 5 || w == 7; }
    bool com8(int t, int ch) const { return tccra(t) >> (ch ? 4 : 6) & 3; }

    void clock8(int t) {
        const int cs = tccrb(t) & 7;
        if (t == 0) {
            if (cs >= 6) {
                if (!t0_edges_)
                    return;
                t0_edges_--;
            } else if (cs > 1) {
                static const int mask[6] = {0, 0, 7, 63, 255, 1023};
                if (pre_ & mask[cs])
                    return;
            }
        } else if (cs > 1) {
            static const int mask[8] = {0, 0, 7, 31, 63, 127, 255, 1023};
            if (pre2_ & mask[cs])
                return;
        }
        Timer8 &s = t8_[t];
        std::uint8_t &cnt = t ? tcnt2_ : tcnt0_;
        const std::uint8_t ocra = t ? ocr2a_ : ocr0a_;
        const int wgm = wgm8(t);
        const int top = wgm == 2 || wgm == 7 ? ocra : wgm == 5 ? s.bufa : 0xff;
        std::uint8_t &flags = tifr_[t ? 2 : 0];
        const std::uint8_t before = flags;
        if (wgm == 1 || wgm == 5) { // phase correct
            if (!s.down) {
                if (cnt >= top) {
                    s.down = true;
                    cnt = static_cast<std::uint8_t>(cnt - 1);
                    s.bufa = ocra, s.bufb = t ? ocr2b_ : ocr0b_;
                } else {
                    cnt++;
                }
            } else if (cnt == 0) {
                s.down = false;
                cnt = 1;
            } else if (--cnt == 0) {
                flags |= 1;
            }
            if (top == 0)
                cnt = 0;
        } else if (cnt == top) {
            cnt = 0;
            if (top == 0xff)
                flags |= 1;
            if (wgm == 3 || wgm == 7)
                s.bufa = ocra, s.bufb = t ? ocr2b_ : ocr0b_;
            if (wgm == 7 && top != 0xff)
                flags |= 1;
        } else {
            cnt++;
        }
        const bool blocked = std::exchange(s.block, false);
        const std::uint8_t a = pwm8(t) ? s.bufa : ocra, b = pwm8(t) ? s.bufb : (t ? ocr2b_ : ocr0b_);
        const bool match_a = cnt == a && !blocked, match_b = cnt == b && !blocked;
        if (match_a)
            flags |= 2;
        if (match_b)
            flags |= 4;
        if (flags != before) {
            irq_dirty_ = true;
            if (t == 0 && adcsra_ & 0x20)
                trigger((flags & ~before & 2) ? 3 : (flags & ~before & 1) ? 4 : -1);
        }
        wave8(t, 0, match_a, cnt, a, top);
        wave8(t, 1, match_b, cnt, b, top);
    }
    void wave8(int t, int ch, bool match, int cnt, int ocr, int top) {
        const int com = tccra(t) >> (ch ? 4 : 6) & 3, wgm = wgm8(t);
        if (!com)
            return;
        Timer8 &s = t8_[t];
        bool &oc = ch ? s.ocb : s.oca, v = oc;
        if (!pwm8(t) || com == 1) {
            if (com == 1 && pwm8(t) && (ch || !(tccrb(t) & 8)))
                return; // no output in this mode
            if (match)
                v = com == 1 ? !oc : com == 3;
        } else if (wgm == 3 || wgm == 7) {
            v = (cnt <= ocr) != (com == 3);
        } else {
            v = (cnt < ocr || ocr >= top) != (com == 3);
        }
        if (v == oc)
            return;
        oc = v;
        const Special &sp = c_.at;
        show_at(t ? (ch ? sp.oc2b : sp.oc2a) : (ch ? sp.oc0b : sp.oc0a));
    }
    // FOC bits: a compare match without a flag.
    void force8(int t, std::uint8_t v) {
        if (!(v & 0xc0) || pwm8(t))
            return;
        for (int ch = 0; ch < 2; ch++)
            if (v & (0x80 >> ch)) {
                const int com = tccra(t) >> (ch ? 4 : 6) & 3;
                bool &oc = ch ? t8_[t].ocb : t8_[t].oca;
                if (com)
                    oc = com == 1 ? !oc : com == 3;
            }
        dirty_ = true;
    }

    // ------------------------------------------------------------ timer 1

    int wgm1() const { return (tccr1b_ >> 1 & 12) | (tccr1a_ & 3); }
    bool pwm1() const { const int w = wgm1(); return w != 0 && w != 4 && w != 12 && w != 13; }
    int top1() const {
        switch (wgm1()) {
        case 1: case 5: return 0xff;
        case 2: case 6: return 0x1ff;
        case 3: case 7: return 0x3ff;
        case 4: return ocr1a_;
        case 9: case 11: case 15: return buf1a_;
        case 8: case 10: case 12: case 14: return icr1_;
        default: return 0xffff;
        }
    }

    void clock1() {
        const int cs = tccr1b_ & 7;
        if (cs >= 6) {
            if (!t1_edges_)
                return;
            t1_edges_--;
        } else if (cs > 1) {
            static const int mask[6] = {0, 0, 7, 63, 255, 1023};
            if (pre_ & mask[cs])
                return;
        }
        const int wgm = wgm1(), top = top1();
        const bool phase = (wgm >= 1 && wgm <= 3) || (wgm >= 8 && wgm <= 11);
        std::uint8_t &flags = tifr_[1];
        const std::uint8_t before = flags;
        auto at_top = [&] {
            if (wgm == 8 || wgm == 10 || wgm == 12 || wgm == 14)
                flags |= 0x20;
            if (wgm == 9 || wgm == 11 || wgm == 15)
                flags |= 2;
        };
        if (phase) {
            if (up1_) {
                if (tcnt1_ >= top) {
                    up1_ = false;
                    tcnt1_ = static_cast<std::uint16_t>(tcnt1_ - 1);
                    at_top();
                    if (wgm == 1 || wgm == 2 || wgm == 3 || wgm == 10 || wgm == 11)
                        buf1a_ = ocr1a_, buf1b_ = ocr1b_;
                } else {
                    tcnt1_++;
                }
            } else if (tcnt1_ == 0) {
                up1_ = true;
                tcnt1_ = 1;
            } else if (--tcnt1_ == 0) {
                flags |= 1;
                if (wgm == 8 || wgm == 9)
                    buf1a_ = ocr1a_, buf1b_ = ocr1b_;
            }
            if (top == 0)
                tcnt1_ = 0;
        } else if (tcnt1_ == top) {
            tcnt1_ = 0;
            if (wgm == 0 || wgm == 4 || wgm == 12 ? top == 0xffff : true)
                flags |= 1;
            if (wgm == 4 || wgm == 12 || pwm1())
                at_top();
            if (pwm1())
                buf1a_ = ocr1a_, buf1b_ = ocr1b_;
        } else {
            tcnt1_++;
        }
        const bool blocked = std::exchange(block1_, false);
        const int a = pwm1() ? buf1a_ : ocr1a_, b = pwm1() ? buf1b_ : ocr1b_;
        const bool match_a = tcnt1_ == a && !blocked, match_b = tcnt1_ == b && !blocked;
        if (match_a)
            flags |= 2;
        if (match_b)
            flags |= 4;
        if (flags != before) {
            irq_dirty_ = true;
            if (adcsra_ & 0x20)
                trigger((flags & ~before & 4) ? 5 : (flags & ~before & 1) ? 6 : (flags & ~before & 0x20) ? 7 : -1);
        }
        wave1(0, match_a, a, top, phase);
        wave1(1, match_b, b, top, phase);
    }
    void wave1(int ch, bool match, int ocr, int top, bool phase) {
        const int com = tccr1a_ >> (ch ? 4 : 6) & 3, wgm = wgm1();
        if (!com)
            return;
        bool v = oc1_[ch];
        if (!pwm1() || com == 1) {
            if (com == 1 && pwm1() && (ch || !(wgm == 9 || wgm == 11 || wgm == 14 || wgm == 15)))
                return;
            if (match)
                v = com == 1 ? !v : com == 3;
        } else if (!phase) {
            v = (tcnt1_ <= ocr) != (com == 3);
        } else {
            v = (tcnt1_ < ocr || ocr >= top) != (com == 3);
        }
        if (v == oc1_[ch])
            return;
        oc1_[ch] = v;
        show_at(ch ? c_.at.oc1b : c_.at.oc1a);
    }
    void force1(std::uint8_t v) {
        if (pwm1())
            return;
        for (int ch = 0; ch < 2; ch++)
            if (v & (0x80 >> ch)) {
                const int com = tccr1a_ >> (ch ? 4 : 6) & 3;
                if (com)
                    oc1_[ch] = com == 1 ? !oc1_[ch] : com == 3;
            }
        dirty_ = true;
    }
    void capture() {
        const int wgm = wgm1();
        if (wgm == 8 || wgm == 10 || wgm == 12 || wgm == 14)
            return; // ICR1 is the top
        icr1_ = tcnt1_;
        tifr_[1] |= 0x20;
        irq_dirty_ = true;
    }

    // ------------------------------------------------------------ USART

    int bit_cycles() const { return (ucsra_ & 2 ? 8 : 16) * (ubrr_ + 1); }
    int data_bits() const {
        const int size = (ucsrb_ & 4) | (ucsrc_ >> 1 & 3);
        return size == 7 ? 9 : size < 4 ? 5 + size : 8;
    }
    void usart_format() {
        if (ucsrc_ & (c_.m328 ? 0xc0 : 0x40))
            warn("not-simulated", "only the asynchronous mode of the USART is simulated");
    }
    void usart_control(std::uint8_t v) {
        const std::uint8_t was = ucsrb_;
        ucsrb_ = static_cast<std::uint8_t>((ucsrb_ & 2) | (v & 0xfd));
        if (!(v & 0x10))
            rx_count_ = 0, rx_left_ = 0;
        if (!(v & 0x08) && was & 0x08)
            tx_bits_ = 0, tx_full_ = false, tx_line_ = true;
        dirty_ = late_ = true;
    }
    void transmit(std::uint8_t v) {
        if (!(ucsrb_ & 0x08))
            return;
        if (tx_full_) {
            warn("usart-overrun", "UDR was written while the transmit buffer was full");
            return;
        }
        tx_data_ = v;
        tx_nine_ = ucsrb_ & 1;
        tx_full_ = true;
        ucsra_ &= ~0x40;
    }
    std::uint8_t receive() {
        if (!rx_count_)
            return rx_last_;
        rx_last_ = rx_fifo_[0];
        rx_fifo_[0] = rx_fifo_[1], rx_flags_[0] = rx_flags_[1], rx_nine_[0] = rx_nine_[1];
        rx_count_--;
        irq_dirty_ = true;
        return rx_last_;
    }
    void usart() {
        if (ucsrb_ & 0x08) {
            if (tx_bits_ && --tx_wait_ <= 0) {
                tx_shift_ >>= 1;
                tx_wait_ = bit_cycles();
                if (--tx_bits_) {
                    tx_line_ = tx_shift_ & 1;
                    show_at(c_.at.txd);
                } else if (!tx_full_) {
                    ucsra_ |= 0x40; // sent, and nothing more to send
                    irq_dirty_ = true;
                }
            }
            if (!tx_bits_ && tx_full_)
                start_frame();
        }
        if (!(ucsrb_ & 0x10))
            return;
        const bool line = bit(pin_of_[c_.at.rxd]);
        if (!rx_left_) {
            if (!line && rx_high_) {
                const int bits = data_bits(), parity = ucsrc_ >> 4 & 3;
                rx_left_ = 2 + bits + (parity >= 2);
                rx_wait_ = bit_cycles() / 2;
                rx_shift_ = 0, rx_at_ = 0;
            }
            rx_high_ = line;
            return;
        }
        if (--rx_wait_ > 0)
            return;
        rx_wait_ = bit_cycles();
        if (rx_at_ == 0 && line) { // a spike, not a start bit
            rx_left_ = 0;
            rx_high_ = true;
            return;
        }
        if (rx_at_ > 0)
            rx_shift_ |= unsigned(line) << (rx_at_ - 1);
        rx_at_++;
        if (--rx_left_)
            return;
        rx_high_ = line;
        const int bits = data_bits(), parity = ucsrc_ >> 4 & 3;
        const unsigned data = rx_shift_ & ((1u << bits) - 1);
        bool bad_parity = false;
        if (parity >= 2)
            bad_parity = (std::popcount(data) + (rx_shift_ >> bits & 1) + (parity == 3)) & 1;
        const bool nine = bits == 9 && data >> 8 & 1;
        if (ucsra_ & 1 && bits == 9 && !nine) // waits for an address
            return;
        if (rx_count_ == 2) {
            rx_flags_[1] |= 8; // data overrun
            return;
        }
        rx_fifo_[rx_count_] = static_cast<std::uint8_t>(data);
        rx_nine_[rx_count_] = nine;
        rx_flags_[rx_count_] = static_cast<std::uint8_t>((line ? 0 : 0x10) | (bad_parity ? 4 : 0));
        rx_count_++;
        irq_dirty_ = true;
    }
    void start_frame() {
        const int bits = data_bits(), parity = ucsrc_ >> 4 & 3, stops = ucsrc_ & 8 ? 2 : 1;
        unsigned frame = tx_data_ | (bits == 9 ? unsigned(tx_nine_) << 8 : 0);
        frame &= (1u << bits) - 1;
        int n = bits;
        if (parity >= 2)
            frame |= unsigned((std::popcount(frame) + (parity == 3)) & 1) << n++;
        frame |= ((1u << stops) - 1) << n;
        n += stops;
        tx_shift_ = frame << 1; // the start bit
        tx_bits_ = n + 1;
        tx_wait_ = bit_cycles();
        tx_full_ = false;
        irq_dirty_ = true;
        tx_line_ = false;
        show_at(c_.at.txd);
    }

    // ------------------------------------------------------------ SPI

    bool spi_slave() const { return (spcr_ & 0x50) == 0x40; }
    void spi_mode() {
        sck_ = spcr_ & 8;
        if (!(spcr_ & 0x40))
            spi_left_ = 0;
        listen();
        dirty_ = late_ = true;
    }
    int spi_half_cycles() const {
        static const int div[4] = {4, 16, 64, 128};
        return std::max(1, div[spcr_ & 3] / (spsr_ & 1 ? 2 : 1) / 2);
    }
    void spi_write(std::uint8_t v) {
        if (spi_left_ && (spcr_ & 0x10 || spi_selected_)) {
            spsr_ |= 0x40; // write collision
            return;
        }
        spi_shift_ = v;
        if (!(spcr_ & 0x40))
            return;
        if (spcr_ & 0x10) {
            spi_left_ = 16;
            spi_wait_ = spi_half_cycles();
            if (!(spcr_ & 4))
                spi_out();
        } else if (!(spcr_ & 4)) {
            spi_out();
        }
    }
    void spi_out() {
        const bool b = spcr_ & 0x20 ? spi_shift_ & 1 : spi_shift_ >> 7 & 1;
        if (spcr_ & 0x10)
            mosi_ = b, show_at(c_.at.mosi);
        else
            miso_ = b, show_at(c_.at.miso);
    }
    void spi_in(bool b) {
        spi_in_ = spcr_ & 0x20 ? static_cast<std::uint8_t>(spi_in_ >> 1 | b << 7)
                               : static_cast<std::uint8_t>(spi_in_ << 1 | b);
    }
    void spi_shift() { spi_shift_ = spcr_ & 0x20 ? spi_shift_ >> 1 : static_cast<std::uint8_t>(spi_shift_ << 1); }
    void spi_done() {
        spdr_in_ = spi_in_;
        spsr_ |= 0x80;
        irq_dirty_ = true;
    }
    void spi_master() {
        // SS as an input that goes low makes it a slave.
        const int ss = pin_of_[c_.at.ss];
        if (!(ddr_[c_.at.ss >> 3] >> (c_.at.ss & 7) & 1) && !bit(ss)) {
            spcr_ &= ~0x10;
            spi_left_ = 0;
            spsr_ |= 0x80;
            irq_dirty_ = true;
            spi_mode();
            return;
        }
        if (--spi_wait_ > 0)
            return;
        spi_wait_ = spi_half_cycles();
        sck_ = !sck_;
        show_at(c_.at.sck);
        const bool leading = spi_left_ & 1 ? false : true, cpha = spcr_ & 4;
        // Leading edge: sample when CPHA is 0, set up when it is 1.
        if (leading != cpha) {
            spi_in(bit(pin_of_[c_.at.miso]));
        } else {
            if (spi_left_ < 16) // the first bit is out already, or goes out now
                spi_shift();
            spi_out();
        }
        if (--spi_left_ == 0) {
            sck_ = spcr_ & 8;
            spi_done();
        }
    }
    void spi_slave_edge(bool ss_moved, bool ss_high, bool sck_moved, bool sck_high) {
        if (ss_moved) {
            spi_selected_ = !ss_high;
            spi_left_ = spi_selected_ ? 16 : 0;
            if (spi_selected_ && !(spcr_ & 4))
                spi_out();
            dirty_ = true;
            return;
        }
        if (!sck_moved || !spi_selected_)
            return;
        const bool leading = sck_high != bool(spcr_ & 8), cpha = spcr_ & 4;
        if (leading != cpha) {
            spi_in(bit(pin_of_[c_.at.mosi]));
        } else {
            if (spi_left_ < 16) // the first bit is out already, or goes out now
                spi_shift();
            spi_out();
        }
        if (--spi_left_ == 0) {
            spi_done();
            spi_left_ = 16;
        }
    }

    // ------------------------------------------------------------ TWI master of the 328P

    enum { TwStart = 1, TwSend, TwReceive, TwStop };
    void twi_control(std::uint8_t v) {
        const bool go = v & 0x80;
        twcr_ = static_cast<std::uint8_t>((twcr_ & 0x80 & ~(v & 0x80)) | (v & 0x75));
        if (!(v & 4)) {
            twi_op_ = 0, sda_low_ = scl_low_ = false;
            dirty_ = late_ = true;
            return;
        }
        dirty_ = late_ = true;
        if (!go)
            return;
        twi_phase_ = 0, twi_wait_ = 0;
        if (v & 0x20)
            twi_op_ = TwStart;
        else if (v & 0x10)
            twi_op_ = TwStop;
        else if (twi_reading_)
            twi_op_ = TwReceive;
        else
            twi_op_ = TwSend;
        twi_bit_ = 0;
        if ((v & 0x60) == 0x40 && twi_op_ == TwSend && twsr_ == 0xf8)
            warn("not-simulated", "the TWI as a slave is not simulated");
    }
    int twi_half() const {
        const int pre = 1 << 2 * (twsr_ & 3);
        return std::max(1, (16 + 2 * twbr_ * pre) / 2);
    }
    void sda(bool low) { if (sda_low_ != low) sda_low_ = low, show_at(c_.at.sda); }
    void scl(bool low) { if (scl_low_ != low) scl_low_ = low, show_at(c_.at.scl); }
    void twi_status(std::uint8_t s) {
        twsr_ = static_cast<std::uint8_t>(s | (twsr_ & 3));
        twcr_ |= 0x80;
        twi_op_ = 0;
        irq_dirty_ = true;
    }
    // One step of the master each half period of SCL. Waits while another device holds SCL low.
    void twi() {
        if (twi_wait_ > 0) {
            twi_wait_--;
            return;
        }
        const bool line_scl = bit(pin_of_[c_.at.scl]), line_sda = bit(pin_of_[c_.at.sda]);
        const int half = twi_half();
        switch (twi_op_) {
        case TwStart:
            switch (twi_phase_) {
            case 0: // free SDA, then SCL, for a repeated start; the bus stays free for a while
                sda(false), twi_phase_ = 1, twi_wait_ = half;
                break;
            case 1:
                scl(false), twi_phase_ = 2, twi_wait_ = half;
                break;
            case 2:
                if (!line_scl)
                    return;
                if (!line_sda) {
                    if (twsr_ >> 3 != 0x1f) { // the bus is busy
                        twi_phase_ = 2;
                        return;
                    }
                    return;
                }
                sda(true), twi_phase_ = 3, twi_wait_ = half;
                break;
            case 3:
                scl(true), twi_phase_ = 4, twi_wait_ = half;
                break;
            case 4: {
                const bool repeated = twsr_ >> 3 != 0x1f;
                twcr_ &= ~0x20;
                twi_reading_ = false;
                twi_status(repeated ? 0x10 : 0x08);
                break;
            }
            }
            break;
        case TwSend:
            if (twi_phase_ == 0) { // SCL is low: set the bit
                if (twi_bit_ < 8)
                    sda(!(twdr_ >> (7 - twi_bit_) & 1));
                else
                    sda(false);
                twi_phase_ = 1, twi_wait_ = half;
            } else if (twi_phase_ == 1) {
                scl(false);
                twi_phase_ = 2;
            } else if (twi_phase_ == 2) {
                if (!line_scl)
                    return; // stretched
                if (twi_bit_ < 8 && twdr_ >> (7 - twi_bit_) & 1 && !line_sda) {
                    sda(false);
                    twi_status(0x38); // arbitration lost
                    return;
                }
                if (twi_bit_ == 8)
                    twi_ack_ = !line_sda;
                twi_phase_ = 3, twi_wait_ = half;
            } else {
                scl(true);
                twi_phase_ = 0;
                if (++twi_bit_ == 9) {
                    const int was = twsr_ & 0xf8;
                    const bool address = was == 0x08 || was == 0x10;
                    if (address) {
                        twi_reading_ = twdr_ & 1;
                        twi_status(twi_reading_ ? (twi_ack_ ? 0x40 : 0x48) : (twi_ack_ ? 0x18 : 0x20));
                    } else {
                        twi_status(twi_ack_ ? 0x28 : 0x30);
                    }
                }
            }
            break;
        case TwReceive:
            if (twi_phase_ == 0) {
                sda(twi_bit_ == 8 && twcr_ & 0x40);
                twi_phase_ = 1, twi_wait_ = half;
            } else if (twi_phase_ == 1) {
                scl(false);
                twi_phase_ = 2;
            } else if (twi_phase_ == 2) {
                if (!line_scl)
                    return;
                if (twi_bit_ < 8)
                    twi_in_ = static_cast<std::uint8_t>(twi_in_ << 1 | line_sda);
                twi_phase_ = 3, twi_wait_ = half;
            } else {
                scl(true);
                twi_phase_ = 0;
                if (++twi_bit_ == 9) {
                    twdr_ = twi_in_;
                    twi_status(twcr_ & 0x40 ? 0x50 : 0x58);
                    sda(false);
                }
            }
            break;
        case TwStop:
            if (twi_phase_ == 0) {
                sda(true), twi_phase_ = 1, twi_wait_ = half;
            } else if (twi_phase_ == 1) {
                scl(false), twi_phase_ = 2;
            } else if (twi_phase_ == 2) {
                if (!line_scl)
                    return;
                twi_phase_ = 3, twi_wait_ = half;
            } else {
                sda(false);
                twcr_ &= ~0x10;
                twsr_ = static_cast<std::uint8_t>(0xf8 | (twsr_ & 3));
                twi_op_ = 0;
                twi_reading_ = false;
            }
            break;
        }
    }

    // ------------------------------------------------------------ analog comparator and ADC

    bool adlar() const { return admux_ & 0x20; }
    double reference() const {
        switch (admux_ >> 6) {
        case 0: return voltage(c_.aref) - voltage(c_.gnd);
        case 1: return voltage(c_.avcc) - voltage(c_.gnd);
        default: return 1.1;
        }
    }
    double channel_voltage(int ch) const {
        if (ch < 6) {
            const int pin = pin_of_[2 * 8 + ch];
            return pin < 0 ? NAN : voltage(pin) - voltage(c_.gnd);
        }
        if (ch == 8)
            return 0.314; // the temperature sensor at 25 degrees
        if (ch == 14)
            return c_.bandgap;
        if (ch == 15)
            return 0;
        return NAN; // ADC6 and ADC7 are not on the DIP package
    }
    void compare() {
        if (acsr_ & 0x80)
            return;
        const double plus = acsr_ & 0x40 ? c_.bandgap : voltage(pin_of_[c_.at.ain0]);
        double minus;
        if (c_.m328 && adcsrb_ & 0x40 && !(adcsra_ & 0x80))
            minus = channel_voltage(admux_ & 7);
        else
            minus = voltage(pin_of_[c_.at.ain1]);
        if (std::isnan(plus) || std::isnan(minus))
            return;
        const bool v = plus > minus;
        if (v == aco_)
            return;
        aco_ = v;
        const int mode = acsr_ & 3;
        if (mode == 0 || (mode == 2 && !v) || (mode == 3 && v)) {
            acsr_ |= 0x10;
            irq_dirty_ = true;
            if (adcsra_ & 0x20)
                trigger(1);
        }
        if (acsr_ & 4 && v == bool(tccr1b_ & 0x40))
            capture();
    }

    void adc_control(std::uint8_t v) {
        const bool was_on = adcsra_ & 0x80;
        adcsra_ = static_cast<std::uint8_t>((adcsra_ & 0x10 & ~(v & 0x10)) | (v & 0xef) | (adcsra_ & 0x40));
        if (!(v & 0x80)) {
            adcsra_ &= ~0x40;
            adc_left_ = 0;
            adc_first_ = true;
            return;
        }
        if (!was_on)
            adc_first_ = true;
        if (v & 0x40 && !adc_left_)
            start_conversion();
    }
    void trigger(int source) {
        if (source < 0 || (adcsrb_ & 7) != source || !(adcsra_ & 0x80) || adc_left_)
            return;
        start_conversion();
    }
    void start_conversion() {
        const int div = 1 << std::max(1, adcsra_ & 7);
        if (div * length_ < ns(1000))
            warn("adc-clock", "the clock of the A/D converter is above 1 MHz", div * length_, ns(1000));
        adcsra_ |= 0x40;
        adc_left_ = div * (adc_first_ ? 25 : 13);
        adc_first_ = false;
        const double ref = reference();
        const double v = channel_voltage(admux_ & 15);
        if (std::isnan(v) || std::isnan(ref) || ref <= 0) {
            adc_next_ = static_cast<int>(random() & 1023);
            return;
        }
        adc_next_ = static_cast<int>(std::clamp(std::floor(v / ref * 1024), 0.0, 1023.0));
    }
    void converted() {
        if (!adc_locked_)
            adc_ = static_cast<std::uint16_t>(adc_next_);
        adcsra_ |= 0x10;
        adcsra_ &= ~0x40;
        irq_dirty_ = true;
        if (adcsra_ & 0x20 && (adcsrb_ & 7) == 0)
            start_conversion(); // free running
        if (sleeping_ == 1 && sm_ == 1 && adcsra_ & 8)
            wake(4);
    }

    // ------------------------------------------------------------ instructions

    void flags(int mask, int value) { sreg_ = static_cast<std::uint8_t>((sreg_ & ~mask) | (value & mask)); }
    // N, Z and S from a result, with V given.
    void nzs(unsigned r, bool v, bool keep_z = false) {
        const bool n = r >> 7 & 1;
        const bool z = keep_z ? (r & 0xff) == 0 && sreg_ & Z : (r & 0xff) == 0;
        flags(N | Z | V | S, (n ? N : 0) | (z ? Z : 0) | (v ? V : 0) | (n != v ? S : 0));
    }
    std::uint8_t add(unsigned a, unsigned b, unsigned c) {
        const unsigned r = (a + b + c) & 0xff;
        const unsigned carries = (a & b) | (b & ~r) | (~r & a);
        nzs(r, ((a & b & ~r) | (~a & ~b & r)) >> 7 & 1);
        flags(H | C, (carries >> 3 & 1 ? H : 0) | (carries >> 7 & 1 ? C : 0));
        return static_cast<std::uint8_t>(r);
    }
    std::uint8_t sub(unsigned a, unsigned b, unsigned c, bool keep_z) {
        const unsigned r = (a - b - c) & 0xff;
        const unsigned borrows = (~a & b) | (b & r) | (r & ~a);
        nzs(r, ((a & ~b & ~r) | (~a & b & r)) >> 7 & 1, keep_z);
        flags(H | C, (borrows >> 3 & 1 ? H : 0) | (borrows >> 7 & 1 ? C : 0));
        return static_cast<std::uint8_t>(r);
    }
    std::uint8_t logic(unsigned r) {
        nzs(r, false);
        return static_cast<std::uint8_t>(r);
    }
    void product(unsigned r, bool fractional) { // R1:R0
        const bool carry = r >> 15 & 1;
        if (fractional)
            r <<= 1;
        r &= 0xffff;
        set_pair(0, r);
        flags(C | Z, (carry ? C : 0) | (r == 0 ? Z : 0));
    }
    // Skips the next instruction: one more cycle, or two for one of two words.
    int skip() {
        const int more = avr_two_words(word(pc_)) ? 2 : 1;
        pc_ = static_cast<std::uint16_t>((pc_ + more) % c_.flash_words);
        return more;
    }
    void bad() {
        if (op_ == 0xffff)
            warn("erased", "the program ran into erased flash (FFFF); a programmed BOOTRST fuse without a boot loader does that");
        else
            warn("opcode", "an instruction that this chip does not have");
    }

    int execute() {
        const unsigned w = op_;
        const int d = w >> 4 & 31, r = (w >> 5 & 16) | (w & 15), hi = 16 + (w >> 4 & 15);
        const unsigned k = (w >> 4 & 0xf0) | (w & 15);
        std::uint8_t &rd = d_[d];
        const std::uint8_t rr = d_[r];
        const unsigned carry = sreg_ & C;
        switch (w >> 12) {
        case 0:
            switch (w >> 8) {
            case 0:
                if (w)
                    bad();
                return 1;
            case 1:
                set_pair((w >> 4 & 15) * 2, pair((w & 15) * 2));
                return 1;
            case 2:
                product(static_cast<unsigned>(static_cast<std::int8_t>(d_[hi]) * static_cast<std::int8_t>(d_[16 + (w & 15)])), false);
                return 2;
            case 3: {
                const int a = 16 + (w >> 4 & 7), b = 16 + (w & 7), kind = (w >> 6 & 2) | (w >> 3 & 1);
                const int sa = static_cast<std::int8_t>(d_[a]), sb = static_cast<std::int8_t>(d_[b]);
                const int ua = d_[a], ub = d_[b];
                const int v = kind == 0 ? sa * ub : kind == 1 ? ua * ub : kind == 2 ? sa * sb : sa * ub;
                product(static_cast<unsigned>(v), kind != 0);
                return 2;
            }
            default:
                switch (w >> 10 & 3) {
                case 1: sub(rd, rr, carry, true); return 1;      // CPC
                case 2: rd = sub(rd, rr, carry, true); return 1; // SBC
                default: rd = add(rd, rr, 0); return 1;          // ADD
                }
            }
        case 1:
            switch (w >> 10 & 3) {
            case 0: return rd == rr ? 1 + skip() : 1; // CPSE
            case 1: sub(rd, rr, 0, false); return 1;  // CP
            case 2: rd = sub(rd, rr, 0, false); return 1;
            default: rd = add(rd, rr, carry); return 1; // ADC
            }
        case 2:
            switch (w >> 10 & 3) {
            case 0: rd = logic(rd & rr); return 1;
            case 1: rd = logic(rd ^ rr); return 1;
            case 2: rd = logic(rd | rr); return 1;
            default: rd = rr; return 1;
            }
        case 3: sub(d_[hi], k, 0, false); return 1;                 // CPI
        case 4: d_[hi] = sub(d_[hi], k, carry, true); return 1;    // SBCI
        case 5: d_[hi] = sub(d_[hi], k, 0, false); return 1;       // SUBI
        case 6: d_[hi] = logic(d_[hi] | k); return 1;              // ORI
        case 7: d_[hi] = logic(d_[hi] & k); return 1;              // ANDI
        case 8: case 10: { // LDD and STD
            const int q = (w >> 8 & 0x20) | (w >> 7 & 0x18) | (w & 7);
            const int a = pair(w & 8 ? 28 : 30) + q;
            if (w & 0x200)
                store(a, rd);
            else
                load(a, d);
            return 2;
        }
        case 9: return group9(w, d, r);
        case 11: {
            const int a = 0x20 + ((w >> 5 & 0x30) | (w & 15));
            if (w & 0x800)
                write_io(a, rd);
            else
                rd = read_io(a);
            return 1;
        }
        case 12: case 13: {
            const int off = static_cast<int>(w << 20) >> 20;
            if (w & 0x1000) {
                push_pc(pc_);
                pc_ = static_cast<std::uint16_t>((pc_ + off + c_.flash_words) % c_.flash_words);
                return 3;
            }
            pc_ = static_cast<std::uint16_t>((pc_ + off + c_.flash_words) % c_.flash_words);
            return 2;
        }
        case 14: d_[hi] = static_cast<std::uint8_t>(k); return 1;
        default: {
            const int b = w & 7;
            if (!(w & 0x800)) { // BRBS, BRBC
                const bool set = sreg_ >> b & 1;
                if (set == !(w & 0x400)) {
                    const int off = static_cast<int>(w << 22) >> 25;
                    pc_ = static_cast<std::uint16_t>((pc_ + off + c_.flash_words) % c_.flash_words);
                    return 2;
                }
                return 1;
            }
            if (w & 8) {
                bad();
                return 1;
            }
            switch (w >> 9 & 3) {
            case 0: rd = static_cast<std::uint8_t>((rd & ~(1 << b)) | (sreg_ & T ? 1 << b : 0)); return 1; // BLD
            case 1: flags(T, rd >> b & 1 ? T : 0); return 1;                                             // BST
            case 2: return rd >> b & 1 ? 1 : 1 + skip();                                                 // SBRC
            default: return rd >> b & 1 ? 1 + skip() : 1;                                                // SBRS
            }
        }
        }
    }

    int group9(unsigned w, int d, int r) {
        std::uint8_t &rd = d_[d];
        if ((w & 0xfc00) == 0x9000) { // loads and stores
            const bool st = w & 0x200;
            const unsigned how = w & 15;
            auto indirect = [&](int reg, int change) {
                int a = pair(reg);
                if (change < 0)
                    a = (a - 1) & 0xffff, set_pair(reg, static_cast<unsigned>(a));
                if (st)
                    store(a, rd);
                else
                    load(a, d);
                if (change > 0)
                    set_pair(reg, static_cast<unsigned>(a + 1));
                return 2;
            };
            switch (how) {
            case 0: {
                const int a = word(pc_);
                pc_ = static_cast<std::uint16_t>((pc_ + 1) % c_.flash_words);
                if (st)
                    store(a, rd);
                else
                    load(a, d);
                return 2;
            }
            case 1: return indirect(30, 1);
            case 2: return indirect(30, -1);
            case 9: return indirect(28, 1);
            case 10: return indirect(28, -1);
            case 12: return indirect(26, 0);
            case 13: return indirect(26, 1);
            case 14: return indirect(26, -1);
            case 15:
                if (st)
                    push(rd);
                else
                    pop(d);
                return 2;
            case 4: case 5:
                if (st)
                    break;
                rd = flash_[pair(30) % flash_.size()];
                if (how == 5)
                    set_pair(30, pair(30) + 1u);
                return 3;
            default: break;
            }
            bad();
            return 1;
        }
        if ((w & 0xfe00) == 0x9400 && (w & 15) < 8 && (w & 15) != 4) {
            const unsigned v = rd, c = sreg_ & C;
            switch (w & 15) {
            case 0: rd = logic(~v & 0xff), flags(C, C); return 1; // COM
            case 1:                                                // NEG
                rd = static_cast<std::uint8_t>(-static_cast<int>(v));
                nzs(rd, rd == 0x80);
                flags(H | C, ((rd | v) >> 3 & 1 ? H : 0) | (rd ? C : 0));
                return 1;
            case 2: rd = static_cast<std::uint8_t>(v << 4 | v >> 4); return 1;
            case 3: rd = static_cast<std::uint8_t>(v + 1), nzs(rd, rd == 0x80); return 1;
            default: { // ASR, LSR, ROR
                const unsigned top = (w & 15) == 5 ? v & 0x80 : (w & 15) == 7 ? c << 7 : 0;
                rd = static_cast<std::uint8_t>(v >> 1 | top);
                const bool cc = v & 1, n = rd >> 7 & 1;
                flags(C, cc ? C : 0);
                nzs(rd, n != cc);
                return 1;
            }
            }
        }
        if ((w & 0xfe0f) == 0x940a) {
            rd = static_cast<std::uint8_t>(rd - 1);
            nzs(rd, rd == 0x7f);
            return 1;
        }
        if ((w & 0xff8f) == 0x9408) {
            const int b = w >> 4 & 7;
            sreg_ |= static_cast<std::uint8_t>(1 << b);
            if (b == 7)
                hold_ = true; // SEI: the next instruction comes first
            return 1;
        }
        if ((w & 0xff8f) == 0x9488) {
            sreg_ &= static_cast<std::uint8_t>(~(1 << (w >> 4 & 7)));
            return 1;
        }
        if ((w & 0xfe0c) == 0x940c) { // JMP, CALL
            if (!c_.m328) {
                bad();
                return 1;
            }
            const unsigned target = word(pc_);
            pc_ = static_cast<std::uint16_t>((pc_ + 1) % c_.flash_words);
            if (w & 2) {
                push_pc(pc_);
                pc_ = static_cast<std::uint16_t>(target % c_.flash_words);
                return 4;
            }
            pc_ = static_cast<std::uint16_t>(target % c_.flash_words);
            return 3;
        }
        if ((w & 0xfe00) == 0x9600) { // ADIW, SBIW
            const int p = 24 + (w >> 3 & 6);
            const unsigned k = (w >> 2 & 0x30) | (w & 15), v = pair(p);
            const bool minus = w & 0x100;
            const unsigned res = (minus ? v - k : v + k) & 0xffff;
            set_pair(p, res);
            const bool r15 = res >> 15 & 1, h7 = v >> 15 & 1;
            const bool vv = minus ? h7 && !r15 : !h7 && r15, cc = minus ? r15 && !h7 : !r15 && h7;
            flags(C | Z | N | V | S, (cc ? C : 0) | (res == 0 ? Z : 0) | (r15 ? N : 0) | (vv ? V : 0) | (r15 != vv ? S : 0));
            return 2;
        }
        if ((w & 0xfc00) == 0x9800) { // CBI, SBIC, SBI, SBIS
            const int a = 0x20 + (w >> 3 & 31), b = w & 7;
            switch (w >> 8 & 3) {
            case 0: io_bit(a, b, false); return 2;
            case 2: io_bit(a, b, true); return 2;
            case 1: return read_io(a) >> b & 1 ? 1 : 1 + skip();
            default: return read_io(a) >> b & 1 ? 1 + skip() : 1;
            }
        }
        if ((w & 0xfc00) == 0x9c00) {
            product(unsigned(rd) * d_[r], false);
            return 2;
        }
        switch (w) {
        case 0x9508: pop_pc(); return 4;                          // RET
        case 0x9518: pop_pc(); sreg_ |= I, hold_ = true; return 4; // RETI
        case 0x9588: sleep(); return 1;
        case 0x9598: return 1; // BREAK, without the debugger
        case 0x95a8: dog_fed_ = now(); return 1;
        case 0x95c8: d_[0] = flash_[pair(30) % flash_.size()]; return 3;
        case 0x95e8:
            warn("not-simulated", "SPM is not simulated: the program cannot write its own flash");
            return 1;
        case 0x9409: pc_ = static_cast<std::uint16_t>(pair(30) % c_.flash_words); return 2;
        case 0x9509:
            push_pc(pc_);
            pc_ = static_cast<std::uint16_t>(pair(30) % c_.flash_words);
            return 3;
        default: bad(); return 1;
        }
    }

    const Chip &c_;
    std::vector<std::uint8_t> flash_, eeprom_, d_;
    const Time fastest_;
    std::array<Reg, 256> reg_{};
    int pin_of_[40];
    std::array<Out, 64> shown_{};
    std::vector<int> watched_;
    std::uint64_t before_ = 0;

    std::uint8_t lfuse_ = 0xff, hfuse_ = 0xff, efuse_ = 0xff;
    bool crystal_ = true, xtal_pins_ = true, clkout_ = false, bootrst_ = false, wdton_ = false, fuse_rstdisbl_ = false;
    bool echo_ = false;
    int boot_words_ = 0, startup_clocks_ = 0, divide_ = 1, div_count_ = 0;
    Time rc_period_ = 0, timeout_ = 0, port_delay_ = 0, edge_ = -kSec, length_ = kUs, ready_ = 0;

    std::uint16_t pc_ = 0, at_ = 0, op_ = 0, sp_ = 0;
    std::uint8_t sreg_ = 0;
    int busy_ = 0, starting_ = 0, sleeping_ = 0, accesses_ = 0, extra_ = 0, irq_ = -1;
    bool held_ = false, hold_ = false, stopped_ = false, dirty_ = false, late_ = false, irq_dirty_ = true;
    std::uint64_t count_ = 0, cycles_ = 0, ivce_open_ = 0;

    std::uint8_t port_[5] = {}, ddr_[5] = {};
    std::uint8_t tifr_[3] = {}, timsk_[3] = {}, pcmsk_[3] = {}, gpior_[3] = {}, didr_[2] = {};
    std::uint8_t pcicr_ = 0, pcifr_ = 0, eicra_ = 0, eimsk_ = 0, eifr_ = 0, mcusr_ = 0, gtccr_ = 0, sm_ = 0;
    bool isc2_ = false, pud_ = false, ivsel_ = false, se_ = false;
    int pre_ = 0, pre2_ = 0, t0_edges_ = 0, t1_edges_ = 0;

    bool sre_ = false, xmbk_ = false;
    int srl_ = 0, xmm_ = 0;
    std::uint8_t srw_[2] = {}, bus_value_ = 0;
    int reads_[4] = {};

    std::uint8_t tccr0a_ = 0, tccr0b_ = 0, tcnt0_ = 0, ocr0a_ = 0, ocr0b_ = 0;
    std::uint8_t tccr2a_ = 0, tccr2b_ = 0, tcnt2_ = 0, ocr2a_ = 0, ocr2b_ = 0, assr_ = 0;
    Timer8 t8_[2];
    std::uint8_t tccr1a_ = 0, tccr1b_ = 0, temp_ = 0;
    std::uint16_t tcnt1_ = 0, icr1_ = 0, ocr1a_ = 0, ocr1b_ = 0, buf1a_ = 0, buf1b_ = 0;
    bool up1_ = true, block1_ = false, oc1_[2] = {};

    std::uint8_t eecr_ = 0, eedr_ = 0;
    std::uint16_t eear_ = 0;
    int ee_open_ = 0;
    bool ee_busy_ = false;
    Time ee_until_ = 0;

    std::uint8_t wdtcsr_ = 0, clkpr_ = 0, prr_ = 0, spmcsr_ = 0;
    int wdt_open_ = 0, clkpr_open_ = 0;
    Time dog_fed_ = 0;

    std::uint8_t spcr_ = 0, spsr_ = 0, spi_shift_ = 0, spi_in_ = 0, spdr_in_ = 0;
    int spi_left_ = 0, spi_wait_ = 0;
    bool sck_ = false, mosi_ = false, miso_ = false, spi_selected_ = false, spif_seen_ = false;

    std::uint8_t acsr_ = 0;
    bool aco_ = false;

    std::uint8_t admux_ = 0, adcsra_ = 0, adcsrb_ = 0;
    std::uint16_t adc_ = 0;
    int adc_left_ = 0, adc_next_ = 0;
    bool adc_first_ = true, adc_locked_ = false;

    std::uint8_t twbr_ = 0, twsr_ = 0xf8, twar_ = 0xfe, twdr_ = 0xff, twcr_ = 0, twamr_ = 0, twi_in_ = 0;
    int twi_op_ = 0, twi_phase_ = 0, twi_wait_ = 0, twi_bit_ = 0;
    bool sda_low_ = false, scl_low_ = false, twi_reading_ = false, twi_ack_ = false;

    std::uint8_t ucsra_ = 0x20, ucsrb_ = 0, ucsrc_ = 6, tx_data_ = 0, rx_last_ = 0;
    std::uint16_t ubrr_ = 0;
    std::uint64_t ucsrc_read_ = ~std::uint64_t(0) >> 1;
    unsigned tx_shift_ = 1, rx_shift_ = 0;
    int tx_bits_ = 0, tx_wait_ = 0, rx_left_ = 0, rx_wait_ = 0, rx_at_ = 0, rx_count_ = 0;
    bool tx_full_ = false, tx_nine_ = false, tx_line_ = true, rx_high_ = true;
    std::uint8_t rx_fifo_[2] = {}, rx_flags_[2] = {};
    bool rx_nine_[2] = {};
};

} // namespace theseus::avr
