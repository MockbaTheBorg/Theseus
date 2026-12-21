// ATmega8515 and ATmega8515L. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../avr.h"

namespace {

using namespace theseus::avr;

constexpr const char *kPins[] = {"PA0", "PA1", "PA2", "PA3", "PA4", "PA5", "PA6", "PA7", "PB0", "PB1",
                                 "PB2", "PB3", "PB4", "PB5", "PB6", "PB7", "PC0", "PC1", "PC2", "PC3",
                                 "PC4", "PC5", "PC6", "PC7", "PD0", "PD1", "PD2", "PD3", "PD4", "PD5",
                                 "PD6", "PD7", "PE0", "PE1", "PE2", "RESET", "XTAL1", "XTAL2", "VCC", "GND"};

// Port and bit as port * 8 + bit, port A being 0.
constexpr int b(int i) { return 8 + i; }
constexpr int d(int i) { return 24 + i; }
constexpr int e(int i) { return 32 + i; }

const Chip kChip = {
    .m328 = false, .flash_words = 4096, .ram_start = 0x60, .ram_end = 0x25f, .eeprom_bytes = 512, .page_words = 32,
    .ports = 0x1f, .first = {0, 8, 16, 24, 32}, .count = {8, 8, 8, 8, 3},
    .reset = 35, .xtal1 = 36, .xtal2 = 37, .aref = -1, .avcc = -1, .gnd = 39,
    .at = {.int0 = d(2), .int1 = d(3), .int2 = e(0), .t0 = b(0), .t1 = b(1), .icp = e(0), .oc0a = b(0), .oc0b = -1,
           .oc1a = d(5), .oc1b = e(2), .oc2a = -1, .oc2b = -1, .rxd = d(0), .txd = d(1), .ss = b(4), .mosi = b(5),
           .miso = b(6), .sck = b(7), .ain0 = b(2), .ain1 = b(3), .sda = -1, .scl = -1, .clko = -1, .ale = e(1),
           .rd = d(7), .wr = d(6)},
    .vectors = {Int0, Int1, T1Capt, T1CompA, T1CompB, T1Ovf, T0Ovf, Spi, Rxc, Udre, Txc, AnaComp, Int2, T0CompA,
                EeReady, SpmReady},
    .regs = {{0x24, Osccal}, {0x25, PinE}, {0x26, DdrE}, {0x27, PortE}, {0x28, Acsr}, {0x29, Ubrrl}, {0x2a, Ucsrb},
             {0x2b, Ucsra}, {0x2c, Udr}, {0x2d, Spcr}, {0x2e, Spsr}, {0x2f, Spdr}, {0x30, PinD}, {0x31, DdrD},
             {0x32, PortD}, {0x33, PinC}, {0x34, DdrC}, {0x35, PortC}, {0x36, PinB}, {0x37, DdrB}, {0x38, PortB},
             {0x39, PinA}, {0x3a, DdrA}, {0x3b, PortA}, {0x3c, Eecr}, {0x3d, Eedr}, {0x3e, Eearl}, {0x3f, Eearh},
             {0x40, UbrrhUcsrc}, {0x41, Wdtcsr}, {0x44, Icr1l}, {0x45, Icr1h}, {0x48, Ocr1bl}, {0x49, Ocr1bh},
             {0x4a, Ocr1al}, {0x4b, Ocr1ah}, {0x4c, Tcnt1l}, {0x4d, Tcnt1h}, {0x4e, Tccr1b}, {0x4f, Tccr1a},
             {0x50, Sfior}, {0x51, Ocr0a}, {0x52, Tcnt0}, {0x53, Tccr0}, {0x54, Mcucsr}, {0x55, Mcucr},
             {0x56, Emcucr}, {0x57, Spmcsr}, {0x58, Tifr}, {0x59, Timsk}, {0x5a, Gifr}, {0x5b, Gicr}, {0x5d, Spl},
             {0x5e, Sph}, {0x5f, Sreg}},
    .fuses = {0xe1, 0xd9, 0xff}, .sp = 0, .ee_ms = 8.5, .bandgap = 1.22,
};

class Chip8515 : public Avr {
  public:
    explicit Chip8515(const theseus::Params &p) : Avr(kChip, p, p.str("type", "8515L") == "8515" ? 16 : 8) {}
};

} // namespace

THESEUS_MODULE("atmega8515", Chip8515, kPins)
