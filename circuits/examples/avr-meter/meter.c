// A voltmeter with an ATmega328P: RV1 at ADC0 is shown on an I2C LCD, sets the brightness of D1 by PWM on PB1,
// and goes out of the serial port. The fuses take the 16 MHz crystal, as on an Arduino.
#define F_CPU 16000000UL
#include <avr/io.h>
#include <stdio.h>
#include <util/delay.h>

FUSES = {.low = 0xff, .high = 0xd9, .extended = 0xfd}; // no boot loader

#define LCD 0x27 // the PCF8574 of the backpack: P0 RS, P2 E, P3 backlight, P4 to P7 the data

static void twi_wait(void) {
    while (!(TWCR & 1 << TWINT)) {
    }
}
static void twi_start(uint8_t address) {
    TWCR = 1 << TWINT | 1 << TWSTA | 1 << TWEN;
    twi_wait();
    TWDR = (uint8_t)(address << 1);
    TWCR = 1 << TWINT | 1 << TWEN;
    twi_wait();
}
static void twi_send(uint8_t v) {
    TWDR = v;
    TWCR = 1 << TWINT | 1 << TWEN;
    twi_wait();
}
static void twi_stop(void) { TWCR = 1 << TWINT | 1 << TWSTO | 1 << TWEN; }

// Four bits with a pulse on E.
static void nibble(uint8_t v, uint8_t rs) {
    const uint8_t out = (uint8_t)((v << 4) | 8 | rs);
    twi_start(LCD);
    twi_send(out); // RS before E
    twi_send(out | 4);
    twi_send(out);
    twi_stop();
    _delay_us(50);
}
static void lcd(uint8_t v, uint8_t rs) {
    nibble(v >> 4, rs);
    nibble(v & 15, rs);
}
static void lcd_text(const char *s) {
    while (*s)
        lcd((uint8_t)*s++, 1);
}

static int put(char c, FILE *f) {
    (void)f;
    while (!(UCSR0A & 1 << UDRE0)) {
    }
    UDR0 = c;
    return 0;
}
static FILE out = FDEV_SETUP_STREAM(put, NULL, _FDEV_SETUP_WRITE);

int main(void) {
    UBRR0L = 8; // 115200 baud at 16 MHz
    UCSR0B = 1 << TXEN0;
    stdout = &out;
    TWBR = 72; // 100 kHz
    _delay_ms(50);
    for (uint8_t i = 0; i < 3; i++) // into four-bit mode
        nibble(3, 0), _delay_ms(5);
    nibble(2, 0);
    lcd(0x28, 0);
    lcd(0x0c, 0);
    lcd(0x01, 0);
    _delay_ms(2);
    lcd_text("AVR voltmeter");
    ADMUX = 1 << REFS0; // AVCC, ADC0
    ADCSRA = 1 << ADEN | 7; // 125 kHz
    TCCR1A = 1 << COM1A1 | 1 << WGM10; // 8-bit fast PWM at PB1
    TCCR1B = 1 << WGM12 | 1;
    DDRB = 2;
    for (;;) {
        ADCSRA |= 1 << ADSC;
        while (ADCSRA & 1 << ADSC) {
        }
        const uint16_t v = ADC;
        OCR1A = v >> 2;
        const uint16_t mv = (uint16_t)((uint32_t)v * 5000 / 1024);
        char s[17];
        snprintf(s, sizeof s, "%u.%03u V   ", mv / 1000, mv % 1000);
        lcd(0xc0, 0);
        lcd_text(s);
        printf("%u mV\r\n", mv);
        _delay_ms(100);
    }
}
