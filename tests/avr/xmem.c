// The external memory bus of the ATmega8515 with a 74HC573 and a 62256: writes, reads back, for each wait state.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <avr/io.h>
#include <stdio.h>

FUSES = {.low = 0xe4, .high = 0xd9}; // internal 8 MHz

static int put(char c, FILE *f) {
    (void)f;
    while (!(UCSRA & 1 << UDRE)) {
    }
    UDR = c;
    return 0;
}
static FILE out = FDEV_SETUP_STREAM(put, NULL, _FDEV_SETUP_WRITE);

int main(void) {
    UCSRA = 1 << U2X;
    UBRRL = 25;
    UCSRB = 1 << TXEN;
    stdout = &out;
    MCUCR = 1 << SRE;
    for (uint8_t waits = 0; waits < 4; waits++) {
        MCUCR = (uint8_t)(1 << SRE | (waits & 1) << SRW10);
        EMCUCR = (uint8_t)((waits >> 1) << SRW11);
        volatile uint8_t *ram = (volatile uint8_t *)0x0260;
        uint16_t bad = 0, n = 0x7fff - 0x0260;
        uint8_t v = waits * 17;
        for (uint16_t i = 0; i < n; i += 61)
            ram[i] = (uint8_t)(v + i * 7);
        for (uint16_t i = 0; i < n; i += 61)
            if (ram[i] != (uint8_t)(v + i * 7))
                bad++;
        printf("waits %u bad %u\r\n", waits, bad);
    }
    printf("xmem done\r\n");
    for (;;) {
    }
}
