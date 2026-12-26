/* Experimental AVRe instruction slice; checked ABI registration is separate
 * and opt-in. No chip/board acceptance.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_PROTOTYPE_H
#define LQ_AVR_PROTOTYPE_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
typedef struct LqAvrPrototypeProfile {
    const char *name;
    size_t flash_bytes,sram_bytes;
    uint16_t sram_base,ram_end;
    unsigned irq_count;
    const uint16_t *irq_vectors; /* reserved entries are UINT16_MAX */
} LqAvrPrototypeProfile;
typedef struct LqAvrPrototypeIo {
    void *opaque;
    int (*read)(void*,uint16_t,uint64_t,uint8_t*);
    int (*write)(void*,uint16_t,uint8_t,uint64_t);
} LqAvrPrototypeIo;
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
    const LqAvrPrototypeProfile *profile; /* optional finite CPU experiment */
    LqAvrPrototypeIo io;
    uint64_t io_events;
    uint16_t skip_pc; /* latched SBIC/SBIS retirement target */
    uint8_t skip_cycles; /* 1/2 drain cycles; no second IO sample or IRQ entry */
} LqAvrPrototype;
const LqAvrPrototypeProfile *lq_avr_prototype_profile(const char*);
/* Deterministic CPU initialization / new CPU epoch, serialized, RAM preserved.
 * Zeroing unspecified GP registers is emulator policy, not a silicon guarantee.
 * reset_pc is explicit: no implicit boot fuse/bootloader/IVSEL behavior.
 * Buffers and profile are retained by reset_cpu; counters return to zero.
 * reset_cpu preserves IO callbacks but does not reset their devices.
 * Neither operation resets peripherals or the Core's virtual clock. */
int lq_avr_prototype_init(LqAvrPrototype*,const char*,uint8_t*,size_t,uint16_t);
int lq_avr_prototype_reset_cpu(LqAvrPrototype*,uint16_t);
/* NOP/LDI/ADD/ADC/SUB/SUBI/SBC/RJMP/BRBS/BRBC. Borrowed read-only 32-KiB flash.
 * One instruction or explicit SBIC/SBIS phase; insufficient phase budget => EAGAIN;
 * unsupported opcode => ENOTSUP. Failed calls preserve state and used.
 * Also LDS/STS (two-word AVRe) and LPM implied/Rd/Rd,Z+.
 * LD/ST X/Y/Z, post-increment/pre-decrement, LDD/STD Y/Z+q (0..63)
 * use the same data aliases/callbacks, two cycles and 16-bit addresses.
 * Undefined auto-update operand/pointer overlaps are refused with ENOTSUP.
 * CPSE/SBRC/SBRS skip one/two-word instructions in 1/2/3 total cycles;
 * skipped instructions have no side effects and are not retired.
 * SBIC/SBIS sample IO once in a one-cycle phase. A taken skip retains PC
 * and retires after a further 1/2-cycle phase. IRQ entry and irq_delay wait
 * for retirement. next_cycles is pure and reports the next phase cost.
 * SBI/CBI are restricted to the selected profile's DDR/PORT latches (2 cycles,
 * read/write at the completion cycle). PIN toggles and other SFR bit writes
 * remain ENOTSUP; no generic read/modify/write claim for W1C or consuming IO.
 * IJMP/ICALL use Z as a word address (2/3 cycles). ICALL pushes PC+1,
 * two return bytes. Targets outside the 16-Kword profile are refused;
 * this is the checked-profile policy, not a silicon exception claim.
 * MOV/MOVW preserve SREG; ADIW/SBIW are two-cycle 16-bit operations.
 * MUL/MULS/MULSU/FMUL/FMULS/FMULSU write R1:R0 in two cycles and update
 * only Z/C; fractional C uses the product before the one-bit left shift.
 * AND/OR/EOR/ANDI/ORI/COM/SWAP are one-cycle byte operations.
 * NEG/INC/DEC/ASR/LSR/ROR cover all byte operands and SREG states, one cycle.
 * PUSH/POP/RCALL/RET and IN/OUT of CPU registers are experimental.
 * Data 0..31 aliases r[], 0x5d/0x5e SP, 0x5f SREG; other I/O needs callbacks.
 * IO cycle is the zero-based last instruction cycle. Callbacks must not
 * reenter/mutate this CPU, and must have no effects on a failed status.
 * SEI/CLI (BSET/BCLR) and RETI use a serialized experimental IRQ latch.
 * A step may admit an interrupt with cycles but no retired instruction.
 * No peripheral IRQ controller/reset/fuses, no production timing claim. Flash, SRAM and
 * CPU storage must be separate; memory accesses reject overlapping backing. */
int lq_avr_prototype_step(LqAvrPrototype*,const uint8_t*,size_t,unsigned,unsigned*);
/* Serialized caller only, not a concurrent request API. Index priority is
 * supplied by the caller; this is not a chip vector table or level controller. */
int lq_avr_prototype_irq(LqAvrPrototype*,unsigned,bool);
/* Pure decode/IRQ cost query: no state, backing or callbacks are touched.
 * Execution still validates operands/modes/storage before committing. */
int lq_avr_prototype_next_cycles(const LqAvrPrototype*,const uint8_t*,size_t,unsigned*);
typedef struct LqAvrPrototypeRun {
    uint64_t cycles,instructions;
    int status; /* 0: budget boundary; otherwise explicit step failure */
    bool io; /* serialized IO completed; settle its consequences before run */
} LqAvrPrototypeRun;
/* Block front end. On a late failure, completed instructions remain committed
 * and are always reported. A tail too short for the next instruction consumes
 * nothing; caller retains that unspent budget. Still experimental, not ABI v1. */
LqAvrPrototypeRun lq_avr_prototype_run(LqAvrPrototype*,const uint8_t*,size_t,unsigned);
#endif
