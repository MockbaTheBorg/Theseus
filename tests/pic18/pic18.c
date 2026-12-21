// The checksums as a PIC18F4550 finds them, sent at 115200 baud, then interrupts of both priorities, the EEPROM,
// a PWM output and the multiplier. A 20 MHz crystal and the PLL give 48 MHz. SPDX-License-Identifier: AGPL-3.0-or-later
#include <xc.h>
#include <stdio.h>
#include <stdlib.h>

#include "../check/check.h"

#pragma config PLLDIV = 5, CPUDIV = OSC1_PLL2, FOSC = HSPLL_HS, PWRT = ON, WDT = OFF, LVP = OFF, PBADEN = OFF, MCLRE = ON

void putch(char c) {
    while (!TXSTAbits.TRMT)
        continue;
    TXREG = c;
}

static volatile uint16_t fast_ticks, slow_ticks;

void __interrupt(high_priority) high(void) {
    if (INTCONbits.TMR0IF) {
        INTCONbits.TMR0IF = 0;
        fast_ticks++;
    }
}
void __interrupt(low_priority) low(void) {
    if (PIR1bits.TMR1IF) {
        PIR1bits.TMR1IF = 0;
        slow_ticks++;
    }
}

static void eeprom_put(uint8_t a, uint8_t v) {
    EEADR = a;
    EEDATA = v;
    EECON1 = 0x04; // WREN, the EEPROM
    INTCONbits.GIEH = 0;
    EECON2 = 0x55;
    EECON2 = 0xaa;
    EECON1bits.WR = 1;
    INTCONbits.GIEH = 1;
    while (EECON1bits.WR)
        continue;
    EECON1bits.WREN = 0;
}
static uint8_t eeprom_get(uint8_t a) {
    EEADR = a;
    EECON1 = 0;
    EECON1bits.RD = 1;
    return EEDATA;
}

void main(void) {
    TXSTA = 0x24; // TXEN, BRGH
    BAUDCON = 0x08; // BRG16
    SPBRGH = 0;
    SPBRG = 103; // 48 MHz / 4 / 104
    RCSTA = 0x80;
    printf("8 %08lx\r\n16 %08lx\r\n32 %08lx\r\nmem %08lx\r\n", (unsigned long)test8(1), (unsigned long)test16(2),
           (unsigned long)test32(3), (unsigned long)test_memory(4));

    eeprom_put(3, 42);
    printf("eeprom %u %u\r\n", 3, eeprom_get(3));
    volatile float x = 5.0f, y = 6.0f;
    printf("float %.4f\r\n", x / y);

    // Timer0 at high priority, Timer1 at low priority.
    RCONbits.IPEN = 1;
    T0CON = 0xc5;           // on, 8 bits, internal, prescaler 1:64: 12 MHz / 64 / 256 = 732 Hz
    INTCON2bits.TMR0IP = 1;
    INTCONbits.TMR0IE = 1;
    T1CON = 0xb1;           // on, 16 bits read, prescaler 1:8: 12 MHz / 8 / 65536 = 22.9 Hz
    IPR1bits.TMR1IP = 0;
    PIE1bits.TMR1IE = 1;
    INTCONbits.GIEL = 1;
    INTCONbits.GIEH = 1;
    while (slow_ticks < 4)
        continue;
    INTCONbits.GIEH = 0;
    printf("ticks %u %u\r\n", fast_ticks / 32, slow_ticks);

    // PWM at CCP1 (RC2): 12 MHz / 16 / 150 = 5 kHz, half the time high.
    PR2 = 149;
    CCPR1L = 75;
    CCP1CON = 0x0c;
    TRISCbits.TRISC2 = 0;
    T2CON = 0x06;
    printf("done\r\n");
    for (;;)
        continue;
}
