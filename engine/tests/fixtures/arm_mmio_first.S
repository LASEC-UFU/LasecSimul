/* Own first-instruction MMIO admission oracle. SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x20001000
.word reset
.org 0x100
.global reset
.thumb_func
reset:
    ldr r0, [r2]
    str r0, [r2, #4]
    wfi
1:  b 1b
