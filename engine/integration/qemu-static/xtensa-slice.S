/* Own electrical/CPU fixture; no ROM or ESP-IDF reconstruction.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.section .text
.global _start
.begin no-transform
_start:
    movi a2, 0
again:
    addi a2, a2, 1
    j again
.org 0x20
io:
    l32i a2, a3, 0
    addi a2, a2, 1
    s32i a2, a3, 0
stay:
    j stay
.org 0x40
sleep:
    waiti 0
    j sleep
.ifdef LQEMU_S3
.org 0x60
tie:
    ee.zero.accx
    j tie
.endif
.org 0x300
kernel:
    addi a4, a4, 1
    j kernel
.end no-transform
