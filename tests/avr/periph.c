// Peripherals of the ATmega328P: USART receive, SPI looped back, INT0 and a pin change from timer 1, sleep,
// the watchdog and the analog comparator. SPDX-License-Identifier: AGPL-3.0-or-later
#define F_CPU 8000000UL
#include <avr/interrupt.h>
#include <avr/io.h>
#include <avr/sleep.h>
#include <avr/wdt.h>
#include <stdio.h>
#include <util/delay.h>

FUSES = {.low = 0xe2, .high = 0xd9, .extended = 0xff};

static int put(char c, FILE *f) {
    (void)f;
    while (!(UCSR0A & 1 << UDRE0)) {
    }
    UCSR0A |= 1 << TXC0; // TXC tells when this one is out
    UDR0 = c;
    return 0;
}
// Sleep stops the USART too, so the last character has to be out first.
static void flush(void) {
    while (!(UCSR0A & 1 << TXC0)) {
    }
}
static FILE out = FDEV_SETUP_STREAM(put, NULL, _FDEV_SETUP_WRITE);

static volatile uint16_t int0s, pcints, wakes;
ISR(INT0_vect) { int0s++; }
ISR(PCINT1_vect) { pcints++; }
ISR(TIMER0_OVF_vect) { wakes++; }
ISR(WDT_vect) {}

uint8_t resets __attribute__((section(".noinit")));

int main(void) {
    const uint8_t cause = MCUSR;
    MCUSR = 0;
    wdt_disable();
    UCSR0A = 1 << U2X0;
    UBRR0L = 25; // 38400
    UCSR0B = 1 << TXEN0 | 1 << RXEN0;
    stdout = &out;
    if (cause & (1 << WDRF)) {
        printf("watchdog reset %u\r\n", ++resets);
        for (;;) {
        }
    }
    resets = 0;
    printf("ready\r\n");

    // USART: an echo of three characters, in capitals
    for (uint8_t i = 0; i < 3; i++) {
        while (!(UCSR0A & 1 << RXC0)) {
        }
        const char c = UDR0;
        put(c >= 'a' && c <= 'z' ? c - 32 : c, 0);
    }
    printf("\r\n");

    // SPI master with MOSI wired to MISO: what goes out comes back, in all four modes
    DDRB |= 1 << PB2 | 1 << PB3 | 1 << PB5;
    uint8_t good = 0;
    for (uint8_t mode = 0; mode < 4; mode++) {
        SPCR = (uint8_t)(1 << SPE | 1 << MSTR | mode << CPHA | 1);
        SPDR = 0xa5 + mode;
        while (!(SPSR & 1 << SPIF)) {
        }
        good += SPDR == 0xa5 + mode;
    }
    printf("spi %u\r\n", good);
    SPCR = 0;

    // Timer 1 toggles OC1A at 1 kHz; PB1 goes to INT0 (rising edges) and to PC0 (pin change)
    EICRA = 3;
    EIMSK = 1;
    PCMSK1 = 1;
    PCICR = 2;
    TCCR1A = 1 << COM1A0;
    TCCR1B = 1 << WGM12 | 1;
    OCR1A = 3999;
    DDRB |= 1 << PB1;
    sei();
    _delay_ms(100);
    cli();
    printf("int0 %u pcint %u\r\n", int0s / 10, pcints / 10);
    TCCR1B = 0;

    // Idle sleep, woken by timer 0 overflows: 100 of them take 100 * 256 * 8 / 8 MHz = 25.6 ms
    TCCR0B = 2;
    TIMSK0 = 1;
    sei();
    set_sleep_mode(SLEEP_MODE_IDLE);
    while (wakes < 100) {
        sleep_mode();
    }
    printf("woke %u\r\n", wakes);
    put(' ', 0);
    flush();
    TIMSK0 = 0;

    // Power-down, woken by the watchdog interrupt after 16 ms
    WDTCSR = 1 << WDCE | 1 << WDE;
    WDTCSR = 1 << WDIE;
    set_sleep_mode(SLEEP_MODE_PWR_DOWN);
    sleep_mode();
    printf("watchdog woke\r\n");

    // The comparator: AIN0 (PD6) against the bandgap and AIN1 (PD7)
    ACSR = 1 << ACBG;
    _delay_us(10);
    const uint8_t a = (ACSR >> ACO) & 1;
    ACSR = 0;
    _delay_us(10);
    printf("comparator %u %u\r\n", a, (ACSR >> ACO) & 1);

    // At last the watchdog resets the chip
    flush();
    wdt_enable(WDTO_15MS);
    for (;;) {
    }
}
