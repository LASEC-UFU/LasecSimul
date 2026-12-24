/* Own register-level GPIO/IRQ firmware. No ROM or bootloader material.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.section .literal,"a"
.balign 4
.Lvec: .word CODE_BASE
.Lgpio: .word GPIO_BASE
.Lmap: .word MAP_BASE + 4 * GPIO_SOURCE
.Lmap1: .word MAP1_BASE + 4 * GPIO_SOURCE
.Lmux4: .word MUX4
.Lmux5: .word MUX5
.Lmux21: .word MUX21
.Lmux33: .word MUX33
.Lout21: .word GPIO_BASE + OUTPUT_MATRIX + 4 * 21
.Lout33: .word GPIO_BASE + OUTPUT_MATRIX + 4 * 33
.Lpin4: .word GPIO_BASE + PIN_OFFSET + 4 * 4
.Linput: .word 1 << 9
.Loutput: .word GPIO_FUNCTION << 12
.Lroute: .word 256 | (1 << 10)
.Linterrupt: .word (1 << 7) | (GPIO_INT_ENABLE << 13)
.Lbit21: .word 1 << 21
.Lready: .word ready
.Lpro: .word 0xcdcd
.section .text.entry,"ax"
.global _start
.begin no-transform
_start:
    movi a2,0
    wsr a2,PS
    rsync
    l32r a2,.Lvec
    wsr a2,VECBASE
    l32r a4,.Lgpio
    l32r a5,.Lready
    l32r a6,.Lbit21
    rsr a10,PRID
    l32r a11,.Lpro
    beq a10,a11,pro_setup
app_setup:
    l32r a2,.Lmap1
    movi a3,0
    s32i a3,a2,0
    movi a2,1
    wsr a2,INTENABLE
wait_ready:
    l32i a2,a5,0
    beqz a2,wait_ready
    movi a2,2
    s32i a2,a4,0x14
    waiti 0
    j .
pro_setup:
    l32r a2,.Lmap
    movi a3,0
    s32i a3,a2,0
    l32r a2,.Lmux4
    l32r a3,.Linput
    s32i a3,a2,0
    l32r a2,.Lmux5
    s32i a3,a2,0
    l32r a2,.Lmux21
    l32r a3,.Loutput
    s32i a3,a2,0
    l32r a2,.Lmux33
    s32i a3,a2,0
    l32r a2,.Lout21
    l32r a3,.Lroute
    s32i a3,a2,0
    l32r a2,.Lout33
    s32i a3,a2,0
    l32r a2,.Lpin4
    l32r a3,.Linterrupt
    s32i a3,a2,0
    s32i a6,a4,0x24
    movi a2,2
    s32i a2,a4,0x30
    s32i a6,a4,8
    movi a2,1
    wsr a2,INTENABLE
    s32i a2,a5,0
    waiti 0
    j .
.section .text.vector,"ax"
.global interrupt_vector
interrupt_vector:
    l32i a2,a4,0x3c
    rsr a10,PRID
    beq a10,a11,pro_handler
app_handler:
    s32i a2,a5,8
wait_ack:
    l32i a2,a5,12
    beqz a2,wait_ack
    movi a2,2
    s32i a2,a4,0x18
wait_continue:
    l32i a2,a4,0x3c
    bbci a2,5,wait_continue
    movi a2,2
    s32i a2,a4,0x14
    .rept 16
    nop
    .endr
    s32i a2,a4,0x18
    waiti 0
    j .
pro_handler:
    s32i a2,a5,4
wait_app:
    l32i a2,a5,8
    beqz a2,wait_app
    movi a2,16
    s32i a2,a4,0x4c
    s32i a2,a5,12
    s32i a6,a4,12
    waiti 0
    j .
.end no-transform
.section .data
.global ready
ready: .word 0,0,0,0
