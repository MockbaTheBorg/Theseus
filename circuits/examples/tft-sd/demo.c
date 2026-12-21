// The 1.8 inch TFT board with its SD card, on an ATmega328P at 3.3 V and 8 MHz. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The display and the card share SCK and MOSI; each has its own CS. The program wakes the ST7735S, draws
// colour bars and a title, starts the card at 250 kHz, counts the starts in block 0 and shows the picture
// that the card holds in blocks 1 to 48: 128 x 96 dots in RGB565, the high byte first.
#define F_CPU 8000000UL

#include <avr/io.h>
#include <avr/fuse.h>
#include <util/delay.h>

#include "font.h"

#define TFT_CS PB2 // also SS, which must be an output for the SPI to stay master
#define TFT_A0 PB1
#define TFT_RESET PB0
#define SD_CS PD4

FUSES = {.low = 0xff, .high = 0xd9, .extended = 0xfd}; // the 8 MHz crystal, brown-out at 2.7 V

static unsigned char spi(unsigned char b) {
    SPDR = b;
    while (!(SPSR & (1 << SPIF)))
        ;
    return SPDR;
}

// ------------------------------------------------------------------ display

static void command(unsigned char c) {
    PORTB &= ~(1 << TFT_A0);
    PORTB &= ~(1 << TFT_CS);
    spi(c);
    PORTB |= 1 << TFT_A0;
}
static void done(void) { PORTB |= 1 << TFT_CS; }

static void window(unsigned char x0, unsigned char y0, unsigned char x1, unsigned char y1) {
    command(0x2a); // CASET
    spi(0), spi(x0), spi(0), spi(x1);
    command(0x2b); // RASET
    spi(0), spi(y0), spi(0), spi(y1);
    command(0x2c); // RAMWR: the dots follow
}

static void fill(unsigned char x, unsigned char y, unsigned char w, unsigned char h, unsigned int colour) {
    window(x, y, x + w - 1, y + h - 1);
    for (unsigned int n = (unsigned int)w * h; n; n--)
        spi(colour >> 8), spi(colour);
    done();
}

static void text(unsigned char x, unsigned char y, const char *s, unsigned int ink, unsigned int paper) {
    for (; *s; s++, x += 6) {
        window(x, y, x + 5, y + 7);
        for (unsigned char row = 0; row < 8; row++)
            for (unsigned char col = 0; col < 6; col++) {
                unsigned char bits = col < 5 && *s >= 32 && *s <= 90 ? pgm_read_byte(&font[*s - 32][col]) : 0;
                unsigned int c = bits >> row & 1 ? ink : paper;
                spi(c >> 8), spi(c);
            }
        done();
    }
}

static void start_display(void) {
    PORTB &= ~(1 << TFT_RESET);
    _delay_us(20);
    PORTB |= 1 << TFT_RESET;
    _delay_ms(10);
    command(0x01), done(); // SWRESET
    _delay_ms(10);
    command(0x11), done(); // SLPOUT
    _delay_ms(120);
    command(0x3a), spi(0x05), done(); // 16 bits for each dot
    command(0x36), spi(0xc0), done(); // MX and MY: upright, the first row at the top
    command(0x29), done();            // DISPON
}

// ------------------------------------------------------------------ card

static unsigned char card_command(unsigned char cmd, unsigned long arg, unsigned char crc) {
    PORTD &= ~(1 << SD_CS);
    spi(0xff);
    spi(0x40 | cmd);
    spi(arg >> 24), spi(arg >> 16), spi(arg >> 8), spi(arg);
    spi(crc);
    unsigned char r = 0xff;
    for (unsigned char i = 0; i < 10 && r == 0xff; i++)
        r = spi(0xff);
    return r; // CS stays low for the data that may follow
}
static void card_done(void) {
    PORTD |= 1 << SD_CS;
    spi(0xff);
}

static unsigned char sdhc;

static unsigned char start_card(void) {
    SPCR = (1 << SPE) | (1 << MSTR) | (1 << SPR1) | (1 << SPR0); // 8 MHz / 128 = 62.5 kHz, below 400 kHz
    PORTD |= 1 << SD_CS;
    for (unsigned char i = 0; i < 10; i++) // 80 clocks with CS high
        spi(0xff);
    unsigned char r = card_command(0, 0, 0x95);
    card_done();
    if (r != 0x01)
        return 0;
    r = card_command(8, 0x1aa, 0x87);
    spi(0xff), spi(0xff), spi(0xff), spi(0xff);
    card_done();
    for (unsigned int i = 0; i < 2000; i++) {
        card_command(55, 0, 1), card_done();
        r = card_command(41, 0x40000000UL, 1);
        card_done();
        if (r == 0)
            break;
        _delay_ms(1);
    }
    if (r != 0)
        return 0;
    r = card_command(58, 0, 1);
    sdhc = spi(0xff) & 0x40;
    spi(0xff), spi(0xff), spi(0xff);
    card_done();
    SPCR = (1 << SPE) | (1 << MSTR); // 4 MHz from now on
    SPSR = 1 << SPI2X;
    return 1;
}

static unsigned long address(unsigned long block) { return sdhc ? block : block << 9; }

// Waits for the data token of a block, then leaves the card selected for its 512 bytes.
static unsigned char begin_read(unsigned long block) {
    if (card_command(17, address(block), 1) != 0) {
        card_done();
        return 0;
    }
    for (unsigned int i = 0; i < 60000; i++)
        if (spi(0xff) == 0xfe)
            return 1;
    card_done();
    return 0;
}
static void end_read(void) {
    spi(0xff), spi(0xff); // CRC
    card_done();
}

static unsigned char buffer[512];

static unsigned char read_block(unsigned long block) {
    if (!begin_read(block))
        return 0;
    for (unsigned int i = 0; i < 512; i++)
        buffer[i] = spi(0xff);
    end_read();
    return 1;
}

static unsigned char write_block(unsigned long block) {
    if (card_command(24, address(block), 1) != 0) {
        card_done();
        return 0;
    }
    spi(0xff);
    spi(0xfe);
    for (unsigned int i = 0; i < 512; i++)
        spi(buffer[i]);
    spi(0xff), spi(0xff);
    unsigned char r = spi(0xff) & 0x1f;
    while (spi(0xff) == 0) // busy
        ;
    card_done();
    return r == 0x05;
}

// ------------------------------------------------------------------ main

static void number(char *to, unsigned int v) {
    char digits[6];
    unsigned char n = 0;
    do
        digits[n++] = '0' + v % 10;
    while (v /= 10);
    while (n)
        *to++ = digits[--n];
    *to = 0;
}

int main(void) {
    PORTB = (1 << TFT_CS) | (1 << TFT_RESET); // high before they become outputs
    PORTD = 1 << SD_CS;
    DDRB = (1 << TFT_CS) | (1 << TFT_A0) | (1 << TFT_RESET) | (1 << PB3) | (1 << PB5);
    DDRD = 1 << SD_CS;
    SPCR = (1 << SPE) | (1 << MSTR); // 4 MHz for the display
    SPSR = 1 << SPI2X;

    start_display();
    fill(0, 0, 128, 160, 0x0000);
    static const unsigned int bars[8] = {0xffff, 0xffe0, 0x07ff, 0x07e0, 0xf81f, 0xf800, 0x001f, 0x0000};
    for (unsigned char i = 0; i < 8; i++)
        fill(i * 16, 0, 16, 24, bars[i]);
    text(22, 30, "THESEUS TFT", 0xffff, 0x0000);

    if (!start_card()) {
        text(10, 50, "NO SD CARD", 0xf800, 0x0000);
        for (;;)
            ;
    }
    text(4, 42, sdhc ? "SDHC CARD" : "SDSC CARD", 0x07e0, 0x0000);
    char line[20] = "STARTS: ";
    if (read_block(0) && buffer[0] == 'T' && buffer[1] == 'H' && buffer[2] == 'S') {
        unsigned int starts = buffer[4] | buffer[5] << 8;
        starts++;
        buffer[4] = starts, buffer[5] = starts >> 8;
        write_block(0);
        number(line + 8, starts);
    } else {
        line[8] = '?', line[9] = 0;
    }
    text(70, 42, line + 8, 0xffe0, 0x0000);

    window(0, 56, 127, 151); // the picture: 48 blocks of four lines
    PORTB |= 1 << TFT_CS;
    for (unsigned char b = 1; b <= 48; b++) {
        if (!begin_read(b))
            break;
        for (unsigned int i = 0; i < 512; i++)
            buffer[i] = spi(0xff);
        end_read();
        PORTB &= ~(1 << TFT_CS); // RAMWR goes on where it stopped
        for (unsigned int i = 0; i < 512; i++)
            spi(buffer[i]);
        PORTB |= 1 << TFT_CS;
    }
    text(28, 152, "FROM THE CARD", 0x7bef, 0x0000);
    for (;;)
        ;
}
