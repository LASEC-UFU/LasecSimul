/* Original Thumb firmware; no vendor SDK, ROM, Arduino startup or HAL.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m3
.thumb
.section .text,"ax",%progbits
.global reset
.word 0x20088000
.word reset
.rept 19
.word fault
.endr
.word pmc_irq /* exception 21 = external IRQ 5 */
.rept 6
.word fault
.endr
.word pio_irq /* exception 28 = external IRQ 12 */
.rept 32
.word fault
.endr
.thumb_func
reset:
    ldr r0,=0xe000ed08
    ldr r1,=0x80000
    str r1,[r0]
    ldr r0,=0x400e1a54
    movw r1,#0x8000
    str r1,[r0]              /* WDT disable (write once). */
    ldr r0,=0x400e0a00
    movw r1,#0x400
    str r1,[r0]
    str r1,[r0,#0x200]       /* Both Flash banks, FWS4 before >22.5 MHz. */
    ldr r0,=0xe000e100
    movs r1,#32
    str r1,[r0]
    ldr r4,=0x400e0600
    ldr r1,=0x00370809
    str r1,[r4,#0x20]
    movs r1,#1
    str r1,[r4,#0x60]
    wfi                     /* XTAL ready IRQ, nominal 2 ms. */
    ldr r1,=0x01370809
    str r1,[r4,#0x20]
    movw r1,#0
    movt r1,#1
    str r1,[r4,#0x60]
    wfi                     /* MAINCK select -> 12 MHz. */
    ldr r1,=0x200d3f01
    str r1,[r4,#0x28]
    movs r1,#2
    str r1,[r4,#0x60]
    wfi                     /* PLLA ready, nominal 15.75 ms. */
    movs r1,#0x11
    str r1,[r4,#0x30]
    movs r1,#8
    str r1,[r4,#0x60]
    wfi                     /* MAINCK/2 -> 6 MHz. */
    movs r1,#0x12
    str r1,[r4,#0x30]
    movs r1,#8
    str r1,[r4,#0x60]
    wfi                     /* PLLA/2 -> 84 MHz. */
    movw r1,#0x1000
    str r1,[r4,#0x10]       /* PIOB peripheral clock. */
    ldr r4,=0x400e1000
    ldr r5,=0x08000000      /* PB27 LED-like loaded output. */
    str r5,[r4]
    str r5,[r4,#0x60]
    str r5,[r4,#0x10]
    str r5,[r4,#0x30]
    ldr r6,=0x04000000      /* PB26 external electrical input. */
    str r6,[r4,#0x60]
    str r6,[r4,#0xb0]
    str r6,[r4,#0xc0]
    str r6,[r4,#0xd4]
    ldr r1,[r4,#0x4c]       /* Drop initial input changes. */
    str r6,[r4,#0x40]
    ldr r0,=0xe000e100
    movw r1,#0x1000
    str r1,[r0]
    wfi
.global finished
.thumb_func
finished:
    b finished
.thumb_func
pmc_irq:
    ldr r0,=0x400e0664
    ldr r1,=0x3000b
    str r1,[r0]             /* Ready IRQs are level status, cleared via IDR. */
    ldr r0,=0x20070000
    ldr r1,[r0]
    adds r1,#1
    str r1,[r0]
    bx lr
.thumb_func
pio_irq:
    ldr r0,=0x400e1000
    ldr r1,[r0,#0x4c]
    ldr r2,=0x20070000
    str r1,[r2,#4]
    ldr r1,[r0,#0x3c]
    str r1,[r2,#8]
    mrs r1,ipsr
    str r1,[r2,#12]
    ldr r1,=0x08000000
    str r1,[r0,#0x34]
    bx lr
.thumb_func
fault:
    bkpt #1
    b fault
.ltorg
