// ATmega328P. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../avr.h"

namespace {

using namespace theseus::avr;

constexpr const char *kPins[] = {"PB0", "PB1", "PB2", "PB3", "PB4", "PB5", "PB6", "PB7", "PC0", "PC1",
                                 "PC2", "PC3", "PC4", "PC5", "RESET", "PD0", "PD1", "PD2", "PD3", "PD4",
                                 "PD5", "PD6", "PD7", "AVCC", "AREF", "VCC", "GND", "GND2"};

// Port and bit as port * 8 + bit, port A being 0.
constexpr int b(int i) { return 8 + i; }
constexpr int c(int i) { return 16 + i; }
constexpr int d(int i) { return 24 + i; }

const Chip kChip = {
    .m328 = true, .flash_words = 16384, .ram_start = 0x100, .ram_end = 0x8ff, .eeprom_bytes = 1024, .page_words = 64,
    .ports = 0x0e, .first = {0, 0, 8, 15, 0}, .count = {0, 8, 6, 8, 0},
    .reset = 14, .xtal1 = 6, .xtal2 = 7, .aref = 24, .avcc = 23, .gnd = 26,
    .at = {.int0 = d(2), .int1 = d(3), .int2 = -1, .t0 = d(4), .t1 = d(5), .icp = b(0), .oc0a = d(6), .oc0b = d(5),
           .oc1a = b(1), .oc1b = b(2), .oc2a = b(3), .oc2b = d(3), .rxd = d(0), .txd = d(1), .ss = b(2), .mosi = b(3),
           .miso = b(4), .sck = b(5), .ain0 = d(6), .ain1 = d(7), .sda = c(4), .scl = c(5), .clko = b(0), .ale = -1,
           .rd = -1, .wr = -1},
    .vectors = {Int0, Int1, Pcint0, Pcint1, Pcint2, Wdt, T2CompA, T2CompB, T2Ovf, T1Capt, T1CompA, T1CompB, T1Ovf,
                T0CompA, T0CompB, T0Ovf, Spi, Rxc, Udre, Txc, Adc, EeReady, AnaComp, Twi, SpmReady},
    .regs = {{0x23, PinB}, {0x24, DdrB}, {0x25, PortB}, {0x26, PinC}, {0x27, DdrC}, {0x28, PortC}, {0x29, PinD},
             {0x2a, DdrD}, {0x2b, PortD}, {0x35, Tifr0}, {0x36, Tifr1}, {0x37, Tifr2}, {0x3b, Pcifr}, {0x3c, Eifr},
             {0x3d, Eimsk}, {0x3e, Gpior0}, {0x3f, Eecr}, {0x40, Eedr}, {0x41, Eearl}, {0x42, Eearh}, {0x43, Gtccr},
             {0x44, Tccr0a}, {0x45, Tccr0b}, {0x46, Tcnt0}, {0x47, Ocr0a}, {0x48, Ocr0b}, {0x4a, Gpior1},
             {0x4b, Gpior2}, {0x4c, Spcr}, {0x4d, Spsr}, {0x4e, Spdr}, {0x50, Acsr}, {0x53, Smcr}, {0x54, Mcusr},
             {0x55, Mcucr}, {0x57, Spmcsr}, {0x5d, Spl}, {0x5e, Sph}, {0x5f, Sreg}, {0x60, Wdtcsr}, {0x61, Clkpr},
             {0x64, Prr}, {0x66, Osccal}, {0x68, Pcicr}, {0x69, Eicra}, {0x6b, Pcmsk0}, {0x6c, Pcmsk1},
             {0x6d, Pcmsk2}, {0x6e, Timsk0}, {0x6f, Timsk1}, {0x70, Timsk2}, {0x78, Adcl}, {0x79, Adch},
             {0x7a, Adcsra}, {0x7b, Adcsrb}, {0x7c, Admux}, {0x7e, Didr0}, {0x7f, Didr1}, {0x80, Tccr1a},
             {0x81, Tccr1b}, {0x82, Tccr1c}, {0x84, Tcnt1l}, {0x85, Tcnt1h}, {0x86, Icr1l}, {0x87, Icr1h},
             {0x88, Ocr1al}, {0x89, Ocr1ah}, {0x8a, Ocr1bl}, {0x8b, Ocr1bh}, {0xb0, Tccr2a}, {0xb1, Tccr2b},
             {0xb2, Tcnt2}, {0xb3, Ocr2a}, {0xb4, Ocr2b}, {0xb6, Assr}, {0xb8, Twbr}, {0xb9, Twsr}, {0xba, Twar},
             {0xbb, Twdr}, {0xbc, Twcr}, {0xbd, Twamr}, {0xc0, Ucsra}, {0xc1, Ucsrb}, {0xc2, Ucsrc}, {0xc4, Ubrrl},
             {0xc5, Ubrrh}, {0xc6, Udr}},
    .fuses = {0x62, 0xd9, 0xff}, .sp = 0x8ff, .ee_ms = 3.4, .bandgap = 1.1,
};

class Chip328 : public Avr {
  public:
    explicit Chip328(const theseus::Params &p) : Avr(kChip, p, 20) {}
};

} // namespace

THESEUS_MODULE("atmega328p", Chip328, kPins)
