/* Two physical USART directions driven by DMA1 only, no CPU DR transfers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
#ifndef DMA_MBURST
#define DMA_MBURST 0
#endif
#ifndef DMA_FIFO
#define DMA_FIFO 0
#endif
#ifndef DMA_WIDE
#define DMA_WIDE 0
#endif
#if DMA_WIDE
#define DATA_SIZE 2
#define SIZE_BITS 0x2800
#else
#define DATA_SIZE 1
#if DMA_FIFO && !DMA_MBURST
#define SIZE_BITS 0x4000
#else
#define SIZE_BITS 0
#endif
#endif
#if DMA_DOUBLE
#define CIRC_BITS 0x40000
#elif DMA_CIRCULAR
#define CIRC_BITS 0x100
#else
#define CIRC_BITS 0
#endif
#if DMA_DOUBLE || DMA_CIRCULAR
#define COUNT 4
#define ROUNDS 2
#else
#define COUNT 8
#define ROUNDS 1
#endif
.section .text
.word 0x2001f000
.word reset
.rept 25
.word fault
.endr
.word fault /* IRQ11 */
.word rx3_irq /* IRQ12 */
.word fault /* IRQ13 */
.word tx3_irq /* IRQ14 */
.word tx3_irq /* IRQ15 alternative stream4 */
.word rx2_irq /* IRQ16 */
.word tx2_irq /* IRQ17 */
.rept 64
.word fault
.endr
.thumb_func
.global reset
reset:
    ldr r8,=0x20000000
    ldr r9,=0x40026000
    ldr r0,=0x40023830
    ldr r1,=0x00700003
    str r1,[r0]
    ldr r1,=0x60000
    str r1,[r0,#16]
    ldr r0,=0x40020000
    ldr r1,[r0]
    bic r1,r1,#0xf0
    orr r1,r1,#0xa0
    str r1,[r0]
    ldr r1,[r0,#0x20]
    bic r1,r1,#0xff00
    orr r1,r1,#0x7700
    str r1,[r0,#0x20]
    ldr r0,=0x40020400
    ldr r1,[r0]
    ldr r2,=0x00f00000
    bic r1,r1,r2
    ldr r2,=0x00a00000
    orr r1,r1,r2
    str r1,[r0]
    ldr r1,[r0,#0x24]
    bic r1,r1,#0xff00
    orr r1,r1,#0x7700
    str r1,[r0,#0x24]
    ldr r0,=0xe000e100
    ldr r1,=0x3d000
    str r1,[r0]
    /* Stream5: USART2 RX; stream1: USART3 RX. */
    ldr r4,=0x40026088
    ldr r0,=0x40004404
    ldr r1,=0x20001000
    ldr r2,=0x20001020
    ldr r3,=(0x08020415|SIZE_BITS|CIRC_BITS)
    bl configure
    ldr r4,=0x40026028
    ldr r0,=0x40004804
    ldr r1,=0x20001100
    ldr r2,=0x20001120
    ldr r3,=(0x08020415|SIZE_BITS|CIRC_BITS)
    bl configure
    /* TX streams use flash buffers on the memory port. */
    ldr r4,=0x400260a0
#if DMA_BAD_PAR
    ldr r0,=0x40004400
#else
    ldr r0,=0x40004404
#endif
    ldr r1,=data2
    add r2,r1,#(4*DATA_SIZE)
#if DMA_WRONG_CHANNEL
    ldr r3,=(0x06000455|SIZE_BITS|CIRC_BITS)
#else
    ldr r3,=(0x08000455|SIZE_BITS|CIRC_BITS)
#endif
    bl configure
#if DMA_ALT
    ldr r4,=0x40026070
    ldr r3,=(0x0e000455|SIZE_BITS|CIRC_BITS)
#else
    ldr r4,=0x40026058
    ldr r3,=(0x08000455|SIZE_BITS|CIRC_BITS)
#endif
    ldr r0,=0x40004804
    ldr r1,=data3
    add r2,r1,#(4*DATA_SIZE)
    bl configure
    /* CR3/BRR/CR1: USARTs become active after all streams are armed. */
    ldr r0,=0x40004400
    bl usart
    ldr r0,=0x40004800
    bl usart
wait:
    cpsid i
    ldr r0,[r8]
    ldr r1,[r8,#4]
    add r0,r1
    ldr r1,[r8,#8]
    add r0,r1
    ldr r1,[r8,#12]
    add r0,r1
    cmp r0,#(4*ROUNDS)
    bhs received
    dsb
    wfi
    cpsie i
    b wait
received:
    cpsie i
    ldr r0,=0x40004400
    ldr r1,[r0]
    tst r1,#64
    beq received
    ldr r0,=0x40004800
    ldr r1,[r0]
    tst r1,#64
    beq received
    movs r0,#0x5a
    str r0,[r8,#16]
idle:
    wfi
    b idle
.thumb_func
configure:
    str r0,[r4,#8]
    str r1,[r4,#12]
    str r2,[r4,#16]
    movs r0,#COUNT
    str r0,[r4,#4]
#if DMA_MBURST
    movs r0,#(3+DMA_MBURST)
#elif DMA_FIFO
    movs r0,#7
#else
    movs r0,#0
#endif
    str r0,[r4,#20]
    orr r3,r3,#(DMA_MBURST<<23)
    str r3,[r4]
    bx lr
.thumb_func
usart:
    movs r1,#0xc0
    str r1,[r0,#20]
#if DMA_WIDE
    movs r1,#17
#else
    movs r1,#16
#endif
    str r1,[r0,#8]
    movs r1,#0
    str r1,[r0] /* Clear old TC before DMA writes. */
    ldr r1,=(0x200c|(DMA_WIDE*0x1000))
    str r1,[r0,#12]
    bx lr
.thumb_func
rx2_irq:
    movs r2,#0
    ldr r3,=0x40026088
    b interrupt
.thumb_func
rx3_irq:
    movs r2,#4
    ldr r3,=0x40026028
    b interrupt
.thumb_func
tx2_irq:
    movs r2,#8
    ldr r3,=0x400260a0
    b interrupt
.thumb_func
tx3_irq:
    movs r2,#12
#if DMA_ALT
    ldr r3,=0x40026070
#else
    ldr r3,=0x40026058
#endif
interrupt:
    ldr r0,[r8,r2]
    adds r0,#1
    str r0,[r8,r2]
    cmp r2,#4
    bhi tx_status
#if DMA_CIRCULAR
    /* Archive each four-byte circular RX block before it is overwritten. */
    ldr r1,[r3,#12]
    add r12,r8,#0x100
    add r12,r12,r2,lsl #4
    subs r0,#1
    add r12,r12,r0,lsl #2
    ldr r0,[r1]
    str r0,[r12]
#endif
    b acknowledge
tx_status:
    ldr r1,[r3,#8]
    bic r1,r1,#7
    ldr r0,[r1]
    add r1,r8,#32
    str r0,[r1,r2] /* TX DMA completion precedes final serial TC. */
acknowledge:
    cmp r2,#0
    beq clear_rx2
    cmp r2,#4
    beq clear_rx3
    cmp r2,#8
    beq clear_tx2
#if DMA_ALT
    movs r0,#0x3d
    str r0,[r9,#12]
#else
    ldr r0,=0x0f400000
    str r0,[r9,#8]
#endif
    b cleared
clear_rx2:
    ldr r0,=0xf40
    str r0,[r9,#12]
    b cleared
clear_rx3:
    ldr r0,=0xf40
    str r0,[r9,#8]
    b cleared
clear_tx2:
    ldr r0,=0x003d0000
    str r0,[r9,#12]
cleared:
#if DMA_DOUBLE || DMA_CIRCULAR
    ldr r0,[r8,r2]
    cmp r0,#ROUNDS
    blo return
    ldr r0,[r3]
    bic r0,r0,#31
    str r0,[r3]
#endif
return:
    bx lr
.thumb_func
fault:
    b fault
.align 2
data2:
#if DMA_WIDE
    .hword 0x155,0x0a6,0x1ff,0x100,0x12,0x1e3,0x184,0x27
#else
    .byte 0x55,0xa6,0xff,0,0x12,0xe3,0x84,0x27
#endif
.align 2
data3:
#if DMA_WIDE
    .hword 0x10f,0x1e1,0x3c,0x1c3,0x196,0x169,0x55,0x1aa
#else
    .byte 0x0f,0xe1,0x3c,0xc3,0x96,0x69,0x55,0xaa
#endif
