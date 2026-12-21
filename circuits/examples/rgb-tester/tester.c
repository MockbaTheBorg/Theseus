// RGB LED tester with an ATmega328P at 16 MHz, as on an Arduino.
//
// A chain of WS2812B at PB0 (Arduino D8), one RGB LED with a common cathode at PD6, PD5 and PB1 (D6, D5, D9)
// and one with a common anode at PB2, PB3 and PD3 (D10, D11, D3). All of them show red, green, blue and
// white for a second each, so that every colour of every LED can be seen, and then a rainbow that runs
// along the chain, which shows that each WS2812B passes the data on.
#define F_CPU 16000000UL
#include <avr/interrupt.h>
#include <avr/io.h>
#include <util/delay.h>

FUSES = {.low = 0xff, .high = 0xd9, .extended = 0xfd}; // the crystal, no boot loader

#define LEDS 8     // more than are there does no harm: the last one passes the rest to nobody
#define BRIGHT 64 // of 255: eight white WS2812B at full brightness would take half an ampere

static uint8_t grb[LEDS * 3];

// One byte, highest bit first: each bit is 20 cycles (1.25 us), high for 6 (0.375 us) or 13 (0.8125 us).
static void ws2812_byte(uint8_t v, uint8_t high, uint8_t low) {
    uint8_t count;
    __asm__ volatile("    ldi %[count], 8\n"
                     "1:  out %[port], %[high]\n" // 0
                     "    nop\n"
                     "    nop\n"
                     "    nop\n"
                     "    nop\n"
                     "    sbrs %[v], 7\n"         // 5
                     "    out %[port], %[low]\n"  // 6: a zero ends here
                     "    lsl %[v]\n"             // 7
                     "    nop\n"
                     "    nop\n"
                     "    nop\n"
                     "    nop\n"
                     "    out %[port], %[low]\n"  // 12: a one ends here
                     "    nop\n"
                     "    nop\n"
                     "    nop\n"
                     "    nop\n"
                     "    dec %[count]\n"         // 17
                     "    brne 1b\n"              // 18, 19
                     : [count] "=&d"(count), [v] "+r"(v)
                     : [port] "I"(_SFR_IO_ADDR(PORTB)), [high] "r"(high), [low] "r"(low));
}

static void ws2812_show(void) {
    const uint8_t high = PORTB | 1 << PB0, low = PORTB & ~(1 << PB0);
    cli();
    for (uint8_t i = 0; i < sizeof grb; i++)
        ws2812_byte(grb[i], high, low);
    sei();
    _delay_us(300); // the reset, long enough for the WS2812B-V5 too
}

static void set_led(uint8_t i, uint8_t r, uint8_t g, uint8_t b) {
    grb[i * 3] = g, grb[i * 3 + 1] = r, grb[i * 3 + 2] = b;
}

// The two ordinary RGB LEDs by PWM; the common anode one is on while its pins are low.
static void set_plain(uint8_t r, uint8_t g, uint8_t b) {
    OCR0A = r, OCR0B = g, OCR1A = b; // common cathode
    OCR1B = r, OCR2A = g, OCR2B = b; // common anode: inverting outputs
}

static void show_all(uint8_t r, uint8_t g, uint8_t b) {
    for (uint8_t i = 0; i < LEDS; i++)
        set_led(i, (uint16_t)r * BRIGHT / 255, (uint16_t)g * BRIGHT / 255, (uint16_t)b * BRIGHT / 255);
    ws2812_show();
    set_plain(r, g, b);
}

// A hue from 0 to 767: red, green, blue and back to red.
static void wheel(uint16_t hue, uint8_t *r, uint8_t *g, uint8_t *b) {
    const uint8_t x = hue & 255, y = 255 - x;
    switch (hue >> 8) {
    case 0:
        *r = y, *g = x, *b = 0;
        break;
    case 1:
        *r = 0, *g = y, *b = x;
        break;
    default:
        *r = x, *g = 0, *b = y;
        break;
    }
}

int main(void) {
    DDRB = 1 << PB0 | 1 << PB1 | 1 << PB2 | 1 << PB3;
    DDRD = 1 << PD3 | 1 << PD5 | 1 << PD6;
    PORTB = 1 << PB2 | 1 << PB3; // the common anode LED off until PWM starts
    PORTD = 1 << PD3;
    TCCR0A = 1 << COM0A1 | 1 << COM0B1 | 1 << WGM01 | 1 << WGM00; // fast PWM, about 1 kHz
    TCCR0B = 1 << CS01 | 1 << CS00;
    TCCR1A = 1 << COM1A1 | 1 << COM1B1 | 1 << COM1B0 | 1 << WGM10; // 8-bit fast PWM, B inverted
    TCCR1B = 1 << WGM12 | 1 << CS11 | 1 << CS10;
    TCCR2A = 1 << COM2A1 | 1 << COM2A0 | 1 << COM2B1 | 1 << COM2B0 | 1 << WGM21 | 1 << WGM20; // inverted
    TCCR2B = 1 << CS22;
    for (;;) {
        static const uint8_t steps[][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
        for (uint8_t s = 0; s < 4; s++) {
            show_all(steps[s][0], steps[s][1], steps[s][2]);
            _delay_ms(1000);
        }
        for (uint16_t t = 0; t < 768 * 2; t += 8) { // twice around, about three seconds
            uint8_t r, g, b;
            for (uint8_t i = 0; i < LEDS; i++) {
                wheel((t + i * 96) % 768, &r, &g, &b);
                set_led(i, (uint16_t)r * BRIGHT / 255, (uint16_t)g * BRIGHT / 255, (uint16_t)b * BRIGHT / 255);
            }
            ws2812_show();
            wheel(t % 768, &r, &g, &b);
            set_plain(r, g, b);
            _delay_ms(15);
        }
    }
}
