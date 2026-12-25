/* Own ALU/MMIO boundary oracle. SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x20001000
.word reset
#if VARIANT >= 6
.org 0x40
.word irq_handler
#endif
.org 0x100
.global reset
.thumb_func
reset:
#if VARIANT >= 6
    movs r5, #1
    ldr r6, irq_enable
    str r5, [r6]
#endif
    movs r0, #7
    movs r1, #1
    adds r0, #2
    ldr r2, io_address
    .rept 32
    adds r0, #1
    .endr
#if VARIANT == 1
    str r0, [r2], #4
    adds r0, #3
    ldr r3, [r2], #4
    adds r3, #1
    strb r3, [r2], #4
    ldrh r4, [r2], #4
#elif VARIANT == 2
    str r0, [r2, #4]!
    adds r0, #3
    ldr r3, [r2, #4]!
    adds r3, #1
    strb r3, [r2, #4]!
    ldrh r4, [r2, #4]!
#elif VARIANT == 3
    cmp r1, #1
    itt eq
    streq r0, [r2]
    addeq r0, #3
    ldr r3, [r2, #4]
    adds r3, #1
    strb r3, [r2, #8]
    ldrh r4, [r2, #12]
#elif VARIANT == 4
    stmia r2!, {r0,r1}
    adds r0, #3
    ldmia r2!, {r3,r4}
    adds r3, #1
#elif VARIANT == 5
    ldr r0, [r2]
    adds r0, #3
    str r0, [r2, #4]
    adds r0, #1
    ldrb r3, [r2, #8]
    strh r3, [r2, #12]
#else
    str r0, [r2]
    adds r0, #3
    ldr r3, [r2, #4]
    adds r3, #1
    strb r3, [r2, #8]
    ldrh r4, [r2, #12]
#endif
    wfi
1:  b 1b
#if VARIANT >= 6
.thumb_func
irq_handler:
    adds r7, #1
    str r7, [r2, #16]
    bx lr
.balign 4
irq_enable:
    .word 0xe000e100
#endif
.balign 4
io_address:
#if VARIANT == 2
    .word 0x3ffffffc
#else
    .word 0x40000000
#endif
