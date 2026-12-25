/* Own editor/IPC GPIO echo: PA0 input -> PC13 output, nominal HSI 16 MHz.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x20020000
.word reset + 1
.org 0x100
.global reset
reset:
    ldr r0, =0x40023800
    movs r1, #5
    str r1, [r0, #0x30]
    ldr r2, =0x40020000
    ldr r3, =0x40020800
    ldr r1, =0x04000000
    str r1, [r3]
echo:
    ldr r1, [r2, #16]
    tst r1, #1
    ite ne
    movne r1, #0x2000
    moveq r1, #0x20000000
    str r1, [r3, #24]
    b echo
.ltorg
