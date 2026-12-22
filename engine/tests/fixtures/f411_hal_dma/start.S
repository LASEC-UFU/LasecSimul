/* SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .vectors,"a"
.word 0x20020000
.word reset
.rept 13
.word fault
.endr
.word SysTick_Handler
.rept 16
.word fault
.endr
.word DMA1_Stream5_IRQHandler
.word DMA1_Stream6_IRQHandler
.rept 10
.word fault
.endr
.word TIM2_IRQHandler
.rept 9
.word fault
.endr
.word USART2_IRQHandler
.rept 47
.word fault
.endr
.section .text.reset,"ax"
.thumb_func
.global reset
reset:
    ldr r0,=_sidata
    ldr r1,=_sdata
    ldr r2,=_edata
1:  cmp r1,r2
    bhs 2f
    ldr r3,[r0],#4
    str r3,[r1],#4
    b 1b
2:  ldr r1,=_sbss
    ldr r2,=_ebss
    movs r3,#0
3:  cmp r1,r2
    bhs 4f
    str r3,[r1],#4
    b 3b
4:  bl SystemInit
    bl main
5:  wfi
    b 5b
.thumb_func
fault:
    b fault
