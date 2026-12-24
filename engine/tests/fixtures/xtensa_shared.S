/* Own coherent shared-RAM/TB and core identity fixture.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.section .text.shared,"ax"
.global shared_entry,identity_entry
.begin no-transform
shared_entry:
    movi a2,77
    j shared_entry
.balign 16
identity_entry:
    rsr a2,PRID
    j .
.section .literal.patch,"a"
.balign 4
.Lalias: .word SHARED_ALIAS
/* movi a2,88 plus the existing branch's first byte; checked by assembler. */
.Lword: .word 0x4658a022
.section .text.patch,"ax"
.global patch_entry
patch_entry:
    l32r a3,.Lalias
    l32r a4,.Lword
    s32i a4,a3,0
    waiti 0
    j .
.section .text.replacement,"ax"
.global replacement_entry
replacement_entry:
    movi a2,88
    j replacement_entry
.end no-transform
