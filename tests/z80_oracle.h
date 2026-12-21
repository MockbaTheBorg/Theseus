/* SPDX-License-Identifier: AGPL-3.0-or-later */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ORACLE_MAX_WRITES 64
struct oracle_regs {
    uint16_t pc, sp, af, bc, de, hl, ix, iy, af1, bc1, de1, hl1;
};
extern uint8_t oracle_mem[65536];
extern int oracle_write_count;
extern uint16_t oracle_writes[ORACLE_MAX_WRITES];
void oracle_reset(void);
void oracle_step(void);
void oracle_get(struct oracle_regs *);
void oracle_set(const struct oracle_regs *);

/* provided by the test */
uint8_t oracle_in(uint8_t port);
void oracle_out(uint8_t port, uint8_t value);

#ifdef __cplusplus
}
#endif
