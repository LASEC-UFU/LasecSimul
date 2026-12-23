/* Experimental AVRe instruction slice, NOT a registered CPU/chip backend.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_PROTOTYPE_H
#define LQ_AVR_PROTOTYPE_H
#include <stddef.h>
#include <stdint.h>
typedef struct LqAvrPrototype {
    uint8_t r[32],sreg;
    uint16_t pc; /* word address, 14 bits; only the 32-KiB flash experiment */
    uint64_t cycles;
} LqAvrPrototype;
/* NOP/LDI/ADD/ADC/SUB/SBC/RJMP only. Borrowed read-only 32-KiB flash.
 * One instruction, no partial mutation: insufficient budget => EAGAIN;
 * unsupported opcode => ENOTSUP. Failed calls preserve state and used.
 * No data-space/MMIO/IRQ/reset/fuses, no production timing claim. */
int lq_avr_prototype_step(LqAvrPrototype*,const uint8_t*,size_t,unsigned,unsigned*);
#endif
