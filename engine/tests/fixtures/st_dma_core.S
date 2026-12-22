/* Actual DMA2 registers, NVIC IRQ and executable SRAM coherence.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
#ifndef DMA_PSIZE
#define DMA_PSIZE 0
#define DMA_MSIZE 0
#define DMA_STREAM 0
#define DMA_FTH 0
#endif
#ifndef DMA_BYTES
#define DMA_BYTES 64
#endif
#ifndef DMA_PBURST
#define DMA_PBURST 0
#define DMA_MBURST 0
#endif
#ifndef DMA_FE
#define DMA_FE 0
#endif
#if DMA_STREAM < 5
#define DMA_IRQ (56+DMA_STREAM)
#else
#define DMA_IRQ (63+DMA_STREAM)
#endif
.section .text
.word 0x2001f000
.word reset
.rept (14+DMA_IRQ)
.word fault
.endr
.word dma_irq
.rept (81-DMA_IRQ)
.word fault
.endr
.thumb_func
.global reset
reset:
    ldr r8,=0x20000000
    ldr r0,=0x40023830
    ldr r1,=0x00500001
    str r1,[r0]
    ldr r0,=0x40020000
    ldr r1,[r0]
    bic r1,r1,#3
    orr r1,r1,#1
    str r1,[r0]
    ldr r0,=0x20001000
    ldr r1,=0x47702001
    str r1,[r0]
    adds r0,#1
    blx r0
    str r0,[r8]
    ldr r0,=0x21001001
    blx r0
    str r0,[r8,#4]
    ldr r0,=(0xe000e100+4*(DMA_IRQ/32))
    ldr r1,=(1<<(DMA_IRQ%32))
    str r1,[r0]
    ldr r9,=(0x40026410+24*DMA_STREAM)
    ldr r0,=patch
    ldr r1,=0x20001000
    bl transfer
wait_first:
    cpsid i
    ldr r0,[r8,#40]
    cmp r0,#1
    bhs first_done
    dsb
    wfi
    cpsie i
    b wait_first
first_done:
    cpsie i
    ldr r0,=0x20001001
    blx r0
    str r0,[r8,#8]
    ldr r0,=0x21001001
    blx r0
    str r0,[r8,#12]
    ldr r0,=0x20002000
    ldr r1,=0x11223300
    movs r2,#16
fill:
    str r1,[r0],#4
    adds r1,#1
    subs r2,#1
    bne fill
    ldr r0,=0x20002000
    ldr r1,=0x20002100
#if DMA_ERROR == 1
    ldr r0,=0x10000000
#elif DMA_ERROR == 2
    ldr r1,=0x08000000
#elif DMA_ERROR == 3
    ldr r0,=0x40020000
#elif DMA_ERROR == 4
    adds r0,#1
#endif
    bl transfer
wait_second:
    cpsid i
    ldr r0,[r8,#40]
    cmp r0,#2
    bhs second_done
    dsb
    wfi
    cpsie i
    b wait_second
second_done:
    cpsie i
    movs r0,#0x5a
    str r0,[r8,#16]
    ldr r0,=0x40020018
    movs r1,#1
    str r1,[r0]
idle:
    wfi
    b idle
.thumb_func
transfer:
    str r0,[r9,#8]
    str r1,[r9,#12]
    movs r0,#(DMA_BYTES/(1<<DMA_PSIZE))
    str r0,[r9,#4]
#if DMA_AUTO_FIFO
    movs r0,#DMA_FTH
#else
    movs r0,#(4|DMA_FTH|(DMA_FE<<7))
#endif
    str r0,[r9,#20]
    ldr r0,=(0x695|(DMA_PSIZE<<11)|(DMA_MSIZE<<13)|(DMA_PBURST<<21)|(DMA_MBURST<<23))
    str r0,[r9]
#if DMA_CLOCK
    ldr r0,=0x40023808
    movs r1,#0x80
    str r1,[r0]
#endif
    bx lr
.thumb_func
dma_irq:
#if DMA_STREAM < 4
    ldr r0,=0x40026400
#else
    ldr r0,=0x40026404
#endif
    ldr r1,[r0]
    str r1,[r8,#44]
    str r1,[r0,#8]
    ldr r0,[r9,#4]
    str r0,[r8,#48]
    ldr r0,[r8,#40]
    adds r0,#1
    str r0,[r8,#40]
    bx lr
.thumb_func
fault:
    b fault
.align 2
patch:
    .word 0x47702007
    .space 60
