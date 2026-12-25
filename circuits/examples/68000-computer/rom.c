/* The ROM of the 68000 computer: a monitor, with BASIC and the files of the CompactFlash card.

   The monitor's commands, with numbers in hexadecimal:

     D address [count]     shows memory
     M address byte...     writes bytes to memory
     G address             runs a program there, which can end with RTS
     B                     BASIC
     T                     the time since the reset
     ?                     this list

   The console is channel A of the MC68681 at 38400 baud, 8 bits, no parity. The DUART interrupts at level 5 with
   the vector 64: for each character received, kept until it is read, and 100 times a second for the clock. */
#include "hardware.h"
#include "basic.h"

volatile u32 ticks;
static volatile u8 typed[256], typed_in, typed_out; /* the characters received, not yet read */
static volatile u8 stop;

/* The vectors, then the start: the initialized data copied to RAM, the rest cleared, and main. Exceptions other than
   the DUART's print their name and go back to the monitor. */
__asm__(
    "    .section .vectors,\"ax\"\n"
    "    .long _stack, _start\n"
    "    .long vector2, vector3, vector4, vector5, vector6, vector7, vector8, vector9, vector10, vector11\n"
    "    .rept 52\n"
    "    .long vector12\n"
    "    .endr\n"
    "    .long duart_interrupt\n"
    "    .rept 191\n"
    "    .long vector12\n"
    "    .endr\n"
    "    .text\n"
    "    .globl _start\n"
    "_start:\n"
    "    move.w #0x2700, %sr\n"
    "    lea _data_rom, %a0\n"
    "    lea _data, %a1\n"
    "    lea _edata, %a2\n"
    "1:  cmp.l %a2, %a1\n"
    "    bcc.s 2f\n"
    "    move.w (%a0)+, (%a1)+\n"
    "    bra.s 1b\n"
    "2:  lea _bss, %a1\n"
    "    lea _ebss, %a2\n"
    "3:  cmp.l %a2, %a1\n"
    "    bcc.s 4f\n"
    "    clr.w (%a1)+\n"
    "    bra.s 3b\n"
    "4:  jsr main\n"
    "    bra.s 4b\n"
    "    .irp n, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12\n"
    "vector\\n:\n"
    "    move.l #\\n, %d0\n"
    "    bra.w fault\n"
    "    .endr\n"
    "fault:\n"
    "    move.l 2(%sp), %d1\n"           /* the PC; for bus and address errors, the address of the access */
    "    lea _stack, %sp\n"
    "    move.w #0x2000, %sr\n"
    "    move.l %d1, -(%sp)\n"
    "    move.l %d0, -(%sp)\n"
    "    jsr exception\n"
    "    bra.s 4b\n");

__attribute__((interrupt_handler)) void duart_interrupt(void) {
    const u8 status = DUART(ISR);
    while (DUART(SRA) & 1) {
        const u8 c = DUART(RBA);
        if (c == 3)
            stop = 1;
        else if ((u8)(typed_in + 1) != typed_out)
            typed[typed_in++] = c;
    }
    if (status & 8) {
        ticks++;
        (void)DUART(STOP_TIMER); /* clears the interrupt of the counter/timer; in timer mode it goes on */
    }
}

/* The 32-bit multiply and divide of the C compiler: the libgcc of some m68k compilers is made for the 68020. */
static u32 divu(u32 n, u16 d) { /* DIVU: the quotient in the low word, the remainder in the high one */
    __asm__("divu.w %1, %0" : "+d"(n) : "d"(d));
    return n;
}

static u32 udivmod(u32 n, u32 d, u32 *remainder) {
    u32 q = 0;
    if (d < 0x10000) {
        const u32 high = divu(n >> 16, d), low = divu((high & 0xffff0000) | (n & 0xffff), d);
        q = (high << 16) | (low & 0xffff);
        *remainder = low >> 16;
        return q;
    }
    u32 r = 0;
    for (int i = 31; i >= 0; i--) {
        r = r << 1 | ((n >> i) & 1);
        if (r >= d)
            r -= d, q |= 1UL << i;
    }
    *remainder = r;
    return q;
}

static u32 mulu(u16 a, u16 b) { /* MULU: 16 by 16 bits */
    u32 p = a;
    __asm__("mulu.w %1, %0" : "+d"(p) : "d"(b));
    return p;
}

u32 __mulsi3(u32 a, u32 b) { return mulu(a, b) + ((mulu(a >> 16, b) + mulu(a, b >> 16)) << 16); }

u32 __udivsi3(u32 n, u32 d) {
    u32 r;
    return udivmod(n, d, &r);
}

u32 __umodsi3(u32 n, u32 d) {
    u32 r;
    udivmod(n, d, &r);
    return r;
}

long __divsi3(long n, long d) {
    u32 r, q = udivmod(n < 0 ? -(u32)n : (u32)n, d < 0 ? -(u32)d : (u32)d, &r);
    return (n < 0) != (d < 0) ? -(long)q : (long)q;
}

long __modsi3(long n, long d) {
    u32 r;
    udivmod(n < 0 ? -(u32)n : (u32)n, d < 0 ? -(u32)d : (u32)d, &r);
    return n < 0 ? -(long)r : (long)r;
}

void *memcpy(void *to, const void *from, unsigned long n) {
    u8 *t = to;
    const u8 *f = from;
    if (t < f)
        while (n--)
            *t++ = *f++;
    else
        while (n--)
            t[n] = f[n];
    return to;
}

void *memset(void *to, int c, unsigned long n) {
    u8 *t = to;
    while (n--)
        *t++ = c;
    return to;
}

int memcmp(const void *a, const void *b, unsigned long n) {
    const u8 *x = a, *y = b;
    for (; n--; x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

/* ---- the console */
void putch(int c) {
    while (!(DUART(SRA) & 4))
        ;
    DUART(TBA) = c;
}

int key_ready(void) { return typed_in != typed_out; }

int getch(void) {
    while (!key_ready())
        ;
    return typed[typed_out++];
}

int stopped(void) {
    const int s = stop;
    stop = 0;
    return s;
}

void puts_(const char *s) {
    while (*s)
        putch(*s++);
}

void put_number(long n) {
    char d[12];
    int k = 0;
    u32 v = n < 0 ? -(u32)n : (u32)n;
    do
        d[k++] = '0' + v % 10;
    while (v /= 10);
    if (n < 0)
        putch('-');
    while (k)
        putch(d[--k]);
}

void put_hex(u32 v, int digits) {
    while (digits--)
        putch("0123456789ABCDEF"[(v >> (4 * digits)) & 15]);
}

/* A line typed, with backspace, in `buf`. */
static void read_line(char *buf, int room) {
    int n = 0;
    for (;;) {
        stop = 0;
        int c = getch();
        if (c == '\r' || c == '\n') {
            puts_("\r\n");
            break;
        }
        if ((c == 8 || c == 127) && n) {
            n--;
            puts_("\b \b");
        } else if (c >= ' ' && n < room - 1) {
            buf[n++] = c;
            putch(c);
        }
    }
    buf[n] = 0;
}

void exception(u32 vector, u32 at) {
    static const char *const names[] = {"bus error", "address error", "illegal instruction", "division by zero",
                                        "CHK", "TRAPV", "privilege violation", "trace", "line A", "line F"};
    puts_("\r\n");
    puts_(vector < 12 ? names[vector - 2] : "unexpected interrupt or trap");
    puts_(vector < 4 ? " reaching " : " at ");
    put_hex(at, 6);
    puts_("\r\n");
}

/* ---- the monitor */
static const char *at;

static int hex_digit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    c &= ~32;
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* A number in hexadecimal at `at`; 0 when there is none. */
static int hex(u32 *v) {
    while (*at == ' ')
        at++;
    if (hex_digit(*at) < 0)
        return 0;
    *v = 0;
    while (hex_digit(*at) >= 0)
        *v = *v << 4 | hex_digit(*at++);
    return 1;
}

static void dump(u32 address, u32 count) {
    for (u32 row = address & ~15UL; row < address + count; row += 16) {
        put_hex(row, 6);
        puts_(" ");
        for (int i = 0; i < 16; i++) {
            putch(' ');
            put_hex(*(volatile u8 *)(row + i), 2);
        }
        puts_("  ");
        for (int i = 0; i < 16; i++) {
            u8 c = *(volatile u8 *)(row + i);
            putch(c >= ' ' && c < 127 ? c : '.');
        }
        puts_("\r\n");
        if (stopped())
            break;
    }
}

static void duart_init(void) {
    DUART(CRA) = 0x10;            /* MR1A next */
    DUART(MRA) = 0x13;            /* 8 bits, no parity */
    DUART(MRA) = 0x07;            /* one stop bit */
    DUART(ACR) = 0x70;            /* rates of set 1; the timer counts X1/16 */
    DUART(CSRA) = 0xcc;           /* 38400 baud */
    DUART(CTUR) = 1152 >> 8;      /* 3.6864 MHz / 16 / 1152 / 2 = 100 Hz */
    DUART(CTLR) = 1152 & 255;
    DUART(IVR) = DUART_VECTOR;
    DUART(IMR) = 0x0a;            /* the counter/timer and the receiver of channel A */
    (void)DUART(START_TIMER);
    DUART(CRA) = 0x05;            /* the receiver and the transmitter on */
}

int main(void) {
    static char line[80];
    duart_init();
    __asm__ volatile("move.w #0x2000, %sr"); /* interrupts on */
    puts_("\r\n68000 monitor. ? lists the commands.\r\n");
    for (;;) {
        puts_("> ");
        read_line(line, sizeof line);
        at = line;
        while (*at == ' ')
            at++;
        char c = *at++;
        if (c >= 'a' && c <= 'z')
            c -= 32;
        u32 a, n;
        switch (c) {
        case 'D':
            if (!hex(&a))
                break;
            dump(a, hex(&n) ? n : 128);
            continue;
        case 'M':
            if (!hex(&a))
                break;
            while (hex(&n))
                *(volatile u8 *)a++ = n;
            continue;
        case 'G':
            if (!hex(&a))
                break;
            ((void (*)(void))a)();
            continue;
        case 'B':
            basic();
            continue;
        case 'T':
            put_number(ticks / TICKS_PER_SECOND);
            putch('.');
            put_number(ticks % TICKS_PER_SECOND / 10);
            put_number(ticks % 10);
            puts_(" seconds\r\n");
            continue;
        case '?':
            puts_("D address [count]  dump\r\nM address byte...  modify\r\nG address  go\r\nB  BASIC\r\n"
                  "T  time\r\n");
            continue;
        case 0:
            continue;
        default: break;
        }
        puts_("?\r\n");
    }
}
