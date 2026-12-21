/* Runs RunCPM's Z80 one instruction at a time. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef uint64_t uint64;
typedef int32_t int32;
typedef uint32_t uint32;
typedef uint16_t uint16;
typedef uint8_t uint8;
typedef int16_t int16;
typedef int8_t int8;
#define STATUS_EXIT 1
#define STATUS_RUNNING 0
#define TRUE 1
#define FALSE 0
#define LOW_DIGIT(x) ((x) & 0xf)
#define HIGH_DIGIT(x) (((x) >> 4) & 0xf)
#define LOW_REGISTER(x) ((x) & 0xff)
#define HIGH_REGISTER(x) (((x) >> 8) & 0xff)
#define SET_LOW_REGISTER(x, v) x = (((x) & 0xff00) | ((v) & 0xff))
#define SET_HIGH_REGISTER(x, v) x = (((x) & 0xff) | (((v) & 0xff) << 8))

#include "z80_oracle.h"

uint8_t oracle_mem[65536];
int oracle_write_count;
uint16_t oracle_writes[ORACLE_MAX_WRITES];

extern int32 Status;

static uint8 _RamRead(uint16 a) {
    Status = 1; /* leave the loop after the instruction that has just been fetched */
    return oracle_mem[a];
}
static void _RamWrite(uint16 a, uint8 v) {
    oracle_mem[a] = v;
    if (oracle_write_count < ORACLE_MAX_WRITES)
        oracle_writes[oracle_write_count++] = a;
}
static void _puts(const char *s) { (void)s; }
static uint32 millis(void) { return 1; }
static void _HardwareOut(uint32 p, uint32 v) { oracle_out(p & 0xff, v & 0xff); }
static uint32 _HardwareIn(uint32 p) { return oracle_in(p & 0xff); }

/* Port FF is special in RunCPM. Make it an ordinary port again. */
#define _Bios() _HardwareOut(p, v)
#define _Bdos() return _HardwareIn(p)

#include "cpu1.h"

void oracle_reset(void) { Z80reset(); }

void oracle_step(void) {
    Status = 0;
    oracle_write_count = 0;
    Z80run(0);
}

#define REGS(OP)                                                                                                       \
    OP(PC, pc) OP(SP, sp) OP(AF, af) OP(BC, bc) OP(DE, de) OP(HL, hl) OP(IX, ix) OP(IY, iy) OP(AF1, af1) OP(BC1, bc1)  \
        OP(DE1, de1) OP(HL1, hl1)
void oracle_get(struct oracle_regs *r) {
#define GET(G, f) r->f = G & 0xffff;
    REGS(GET)
}
void oracle_set(const struct oracle_regs *r) {
#define SET(G, f) G = r->f;
    REGS(SET)
}
