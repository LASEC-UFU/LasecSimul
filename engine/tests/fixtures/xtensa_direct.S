/* Direct-ELF cold-loader fixture, not ESP-IDF/ROM boot.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.begin no-transform
.literal .Lsignature, signature
.literal .Lzero, zero_word
.section .text,"ax"
.ifdef ODD_ENTRY
.byte 0
.endif
.global _start
_start:
    movi a2, 0
    wsr a2, ps
    rsync
    movi a7, 255
    wsr a7, cpenable
    rsync
    l32r a3, .Lsignature
    l32i a4, a3, 0
    addi a4, a4, 1
    s32i a4, a3, 0
    l32r a3, .Lzero
    l32i a5, a3, 0
    movi a6, 42
    s32i a6, a3, 0
.ifdef LQEMU_S3
    ee.zero.accx
.endif
    waiti 0
.global after_waiti
after_waiti:
    j after_waiti
.section .data,"aw"
.global signature
signature:
    .word 0x11223344
.section .bss,"aw",@nobits
.align 4
.global zero_word
zero_word:
    .space 4
.end no-transform
