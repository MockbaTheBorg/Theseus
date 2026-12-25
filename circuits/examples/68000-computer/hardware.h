/* The devices of the 68000 computer: the MC68681 at 400000 and the CompactFlash card at 600000. */
#ifndef HARDWARE_H
#define HARDWARE_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

/* The DUART is on D0 to D7: its registers are at the odd addresses. */
#define DUART(n) (*(volatile u8 *)(0x400001 + 2 * (n)))
enum { MRA = 0, SRA = 1, CSRA = 1, CRA = 2, RBA = 3, TBA = 3, ACR = 4, ISR = 5, IMR = 5, CTUR = 6, CTLR = 7,
       IVR = 12, OPCR = 13, START_TIMER = 14, STOP_TIMER = 15 };

/* The card is on D8 to D15 for its registers, at the even addresses; its data register is a word. */
#define CF(n) (*(volatile u8 *)(0x600000 + 2 * (n)))
#define CF_DATA (*(volatile u16 *)0x600000)

#define DUART_VECTOR 64 /* the timer and the receiver of channel A */
#define TICKS_PER_SECOND 100

extern volatile u32 ticks;

void *memcpy(void *to, const void *from, unsigned long n);
void *memset(void *to, int c, unsigned long n);
int memcmp(const void *a, const void *b, unsigned long n);

void putch(int c);
int getch(void);
int key_ready(void);
int stopped(void); /* control-C was typed since the last call */
void puts_(const char *s);
void put_number(long n);
void put_hex(u32 v, int digits);

#endif
