/* Own map/protection fixture. SPDX-License-Identifier: GPL-3.0-or-later */
.section .text
.begin no-transform
    movi a2, VALUE
    waiti 0
.org 0x20
    l32i a2, a3, 0
    waiti 0
.org 0x40
    s32i a2, a3, 0
    waiti 0
.org 0x300
    waiti 0
    j .
.end no-transform
