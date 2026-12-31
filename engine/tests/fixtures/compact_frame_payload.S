/* Original M4F frame stress payloads; not a physical-cycle calibration.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.fpu fpv4-sp-d16
.thumb
.section .text
.global compact_fpu
.thumb_func
compact_fpu:
    vmov.f32 s0,#1.0
    vmov.f32 s1,#2.0
    vmov.f32 s31,#0.5
.global compact_fpu_loop
.thumb_func
compact_fpu_loop:
    vadd.f32 s0,s0,s1
    vmul.f32 s2,s0,s1
    vadd.f32 s31,s31,s2
    vmrs r5,fpscr
    eor r5,r5,#0x00400000
    vmsr fpscr,r5
    vdiv.f32 s10,s0,s31
    vmrs r4,fpscr
    ldr r1,=0x20000000
    vstr s31,[r1]
    adds r0,#1
    str r0,[r1,#4]
    b compact_fpu_loop
.ltorg
.global compact_system
.thumb_func
compact_system:
    ldr r2,=0x20001000
    msr psp,r2
    movs r0,#1
    msr primask,r0
    msr faultmask,r0
    movs r0,#64
    msr basepri,r0
    mrs r8,control
    ldr r1,=0x20000000
    str r0,[r1]
1:  b 1b
.ltorg
.global compact_fault
.thumb_func
compact_fault:
    udf #0
2:  b 2b
