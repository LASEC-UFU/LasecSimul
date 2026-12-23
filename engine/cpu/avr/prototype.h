/* Experimental AVRe instruction slice, NOT a registered CPU/chip backend.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_PROTOTYPE_H
#define LQ_AVR_PROTOTYPE_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
typedef struct LqAvrPrototype {
    uint8_t r[32],sreg;
    uint16_t pc; /* word address, 14 bits; only the 32-KiB flash experiment */
    uint16_t sp; /* explicitly initialized by caller; no reset profile yet */
    uint64_t cycles;
    uint8_t *sram; /* borrowed, separate backing, starts at data address 0x100 */
    size_t sram_size; /* zero: no SRAM; maximum data address is 0xffff */
    uint64_t instructions,irq_pending;
    const uint16_t *irq_vectors; /* borrowed word addresses, priority by index */
    unsigned irq_count;
    uint8_t irq_delay; /* completed guest instructions before next admission */
} LqAvrPrototype;
/* NOP/LDI/ADD/ADC/SUB/SBC/RJMP/BRBS/BRBC only. Borrowed read-only 32-KiB flash.
 * One instruction, no partial mutation: insufficient budget => EAGAIN;
 * unsupported opcode => ENOTSUP. Failed calls preserve state and used.
 * Also LDS/STS (two-word AVRe) and LPM implied/Rd/Rd,Z+.
 * PUSH/POP/RCALL/RET and IN/OUT of CPU registers are experimental.
 * Data 0..31 aliases r[], 0x5d/0x5e SP, 0x5f SREG; other I/O is ENOTSUP.
 * SEI/CLI (BSET/BCLR) and RETI use a serialized experimental IRQ latch.
 * A step may admit an interrupt with cycles but no retired instruction.
 * No peripheral IRQ controller/reset/fuses, no production timing claim. Flash, SRAM and
 * CPU storage must be separate; memory accesses reject overlapping backing. */
int lq_avr_prototype_step(LqAvrPrototype*,const uint8_t*,size_t,unsigned,unsigned*);
/* Serialized caller only, not a concurrent request API. Index priority is
 * supplied by the caller; this is not a chip vector table or level controller. */
int lq_avr_prototype_irq(LqAvrPrototype*,unsigned,bool);
typedef struct LqAvrPrototypeRun {
    uint64_t cycles,instructions;
    int status; /* 0: budget boundary; otherwise explicit step failure */
} LqAvrPrototypeRun;
/* Block front end. On a late failure, completed instructions remain committed
 * and are always reported. A tail too short for the next instruction consumes
 * nothing; caller retains that unspent budget. Still experimental, not ABI v1. */
LqAvrPrototypeRun lq_avr_prototype_run(LqAvrPrototype*,const uint8_t*,size_t,unsigned);
#endif
