// The checksums as an ATmega finds them, sent at 38400 baud, then an interrupt, EEPROM and timer test.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <avr/eeprom.h>
#include <avr/interrupt.h>
#include <avr/io.h>
#include <stdio.h>
#include <stdlib.h>

#include "../check/check.h"

#if defined(UDR0) // ATmega328P
FUSES = {.low = 0xe2, .high = 0xd9, .extended = 0xff}; // internal 8 MHz, not divided
#define UDR_ UDR0
#define UCSRA_ UCSR0A
#define UDRE_ UDRE0
static void serial(void) {
    UCSR0A = 1 << U2X0;
    UBRR0L = 25;
    UCSR0B = 1 << TXEN0;
}
#define TIMER0_VECTOR TIMER0_OVF_vect
static void timers(void) {
    TCCR0B = 3; // /64
    TIMSK0 = 1;
    TCCR1A = 1 << COM1A0; // toggle OC1A, CTC
    TCCR1B = 1 << WGM12 | 1;
    OCR1A = 3999; // 1 kHz at PB1
    DDRB |= 2;
}
#else // ATmega8515
FUSES = {.low = 0xe4, .high = 0xd9}; // internal 8 MHz
#define UDR_ UDR
#define UCSRA_ UCSRA
#define UDRE_ UDRE
static void serial(void) {
    UCSRA = 1 << U2X;
    UBRRL = 25;
    UCSRB = 1 << TXEN;
}
#define TIMER0_VECTOR TIMER0_OVF_vect
static void timers(void) {
    TCCR0 = 3;
    TIMSK = 1 << TOIE0;
    TCCR1A = 1 << COM1A0;
    TCCR1B = 1 << WGM12 | 1;
    OCR1A = 3999; // 1 kHz at PD5
    DDRD |= 1 << 5;
}
#endif

static int put(char c, FILE *f) {
    (void)f;
    while (!(UCSRA_ & 1 << UDRE_)) {
    }
    UDR_ = c;
    return 0;
}
static FILE out = FDEV_SETUP_STREAM(put, NULL, _FDEV_SETUP_WRITE);

static volatile uint16_t ticks;
ISR(TIMER0_VECTOR) { ticks++; }

uint8_t EEMEM kept[4] = {1, 2, 3, 4};

int main(void) {
    serial();
    stdout = &out;
    printf("8 %08lx\r\n16 %08lx\r\n32 %08lx\r\nmem %08lx\r\n", (unsigned long)test8(1), (unsigned long)test16(2),
           (unsigned long)test32(3), (unsigned long)test_memory(4));
    printf("eeprom %u", eeprom_read_byte(&kept[2]));
    eeprom_write_byte(&kept[2], 42);
    printf(" %u\r\n", eeprom_read_byte(&kept[2]));
#if defined(UDR0) // the floating point printf does not fit in 8K
    printf("float %.4f\r\n", 1.0 / 3.0 * 2.5);
#endif
    timers();
    sei();
    uint16_t t;
    do {
        cli();
        t = ticks;
        sei();
    } while (t < 125); // 125 * 256 * 64 cycles at 8 MHz: 256 ms
    printf("ticks done\r\n");
    for (;;) {
    }
}
