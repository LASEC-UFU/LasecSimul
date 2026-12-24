/* Own IRAM cross-core interrupt handshake; no ROM/ESP-IDF boot reconstruction.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.section .literal,"a"
.balign 4
.Lvec: .word CODE_BASE
.Lsw: .word SOFTWARE_BASE
.Lmap0: .word MAP0_BASE + 4 * (SOFTWARE_SOURCE + 1)
.Lmap1: .word MAP1_BASE + 4 * SOFTWARE_SOURCE
.Lready: .word ready
.Lgpio: .word 0x40000000
.Lpro: .word 0xcdcd
.Lstatus1: .word STATUS1_BASE + 4 * (SOFTWARE_SOURCE / 32)
.Lstatus0: .word STATUS0_BASE + 4 * ((SOFTWARE_SOURCE + 1) / 32)
.section .text.entry,"ax"
.global _start,send_to_app,readback_to_app,app_wait,pro_wait
.begin no-transform
_start:
    movi a2,0
    wsr a2,PS
    rsync
    l32r a3,.Lvec
    wsr a3,VECBASE
    l32r a4,.Lsw
    l32r a5,.Lmap0
    l32r a6,.Lmap1
    l32r a7,.Lready
    l32r a8,.Lgpio
    movi a9,1
    rsr a10,PRID
    l32r a11,.Lpro
    l32r a12,.Lstatus1
    l32r a13,.Lstatus0
    beq a10,a11,pro_start
app_start:
    l32i a2,a6,0
    movi a2,0
    s32i a2,a6,0
    wsr a9,INTENABLE
    s32i a9,a7,0
app_wait:
    waiti 0
    j .
pro_start:
    l32i a2,a5,0
    movi a2,0
    s32i a2,a5,0
    wsr a9,INTENABLE
wait_ready:
    l32i a2,a7,0
    beqz a2,wait_ready
    .rept 16
    nop
    .endr
send_to_app:
    s32i a9,a4,0
readback_to_app:
    l32i a2,a4,0
    s32i a2,a7,4
pro_wait:
    waiti 0
    j .
.section .text.vector,"ax"
.global interrupt_vector,app_ack,send_to_pro,pro_ack
interrupt_vector:
    rsr a10,PRID
    beq a10,a11,pro_handler
app_handler:
    l32i a2,a12,0
    movi a2,0
app_ack:
    s32i a2,a4,0
    l32i a2,a8,4
    s32i a2,a8,0
send_to_pro:
    s32i a9,a4,4
    s32i a2,a8,8
    waiti 0
    j .
pro_handler:
    l32i a2,a13,0
    movi a2,0
pro_ack:
    s32i a2,a4,4
    l32i a2,a8,4
    s32i a2,a8,0
    s32i a2,a8,8
    waiti 0
    j .
.end no-transform
.section .data
.global ready
ready: .word 0
readback: .word 0
