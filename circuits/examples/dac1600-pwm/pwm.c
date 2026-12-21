// An AT89S52 drives a DAC1600 from its ports: type a duty from 0 to 1023 in the terminal and SP gives it as a pulse
// width, which R4 and C5 turn into a voltage; VO gives the same on 12 V, and the lamps show its top three bits.
// The program reads the registers back, with the switches SW2 to SW4.
//
// P1 and P2.0, P2.1 carry IO1 to IO10; P2.2 to P2.4 are FA1 to FA3, P2.5 is CS (low active), P2.6 is IS.
// FA 0 to 3 writes the registers mode, valve, point and lamps at the fall of IS; FA 4 to 7 reads them.
#include <8052.h>

#define CS P2_5
#define IS P2_6

static void write(unsigned char reg, unsigned v) {
    P1 = (unsigned char)v;
    P2 = 0x60 | reg << 2 | (unsigned char)(v >> 8 & 3); // CS and IS high
    CS = 0;
    IS = 0; // loads the register
    IS = 1;
    CS = 1;
}

static unsigned read(unsigned char reg) {
    unsigned v;
    P1 = 0xff; // the port pins become inputs
    P2 = 0x63 | (reg + 4) << 2;
    CS = 0;
    v = P1 | (unsigned)(P2 & 3) << 8; // the chip drives the bus within 0.5 us
    CS = 1;
    return v;
}

static void put(char c) {
    TI = 0;
    SBUF = c;
    while (!TI) {
    }
}
static void text(const char *s) {
    while (*s)
        put(*s++);
}
static void number(unsigned v) {
    char b[6];
    unsigned char n = 0;
    do
        b[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        put(b[--n]);
}
static char get(void) {
    while (!RI) {
    }
    RI = 0;
    return (char)SBUF;
}

void main(void) {
    unsigned duty, back, lamps;
    unsigned char i, digits;
    char c;
    SCON = 0x50; // 8 bits, receiver on
    TMOD = 0x20; // timer 1 reloads: 9600 baud at 11.0592 MHz
    TH1 = 0xfd;
    TR1 = 1;
    TI = 1;
    write(0, 2); // the first mode
    write(3, 0);
    text("DAC1600 ready\r\n");
    for (;;) {
        text("duty? ");
        duty = 0;
        digits = 0;
        while ((c = get()) != '\r')
            if (c >= '0' && c <= '9' && digits < 4) {
                put(c);
                duty = duty * 10 + (unsigned)(c - '0');
                digits++;
            }
        text("\r\n");
        if (duty > 1023)
            duty = 1023;
        write(1, 1023 - duty); // a larger number gives a shorter pulse
        write(2, 1023 - duty);
        write(3, duty >> 7);
        back = read(2);
        lamps = read(3);
        text("read back ");
        number(1023 - back);
        text(" lamps ");
        number(lamps & 7);
        text(" switches ");
        for (i = 0; i < 6; i++)
            put(lamps & 0x100 >> i ? '1' : '0');
        text("\r\n");
    }
}
