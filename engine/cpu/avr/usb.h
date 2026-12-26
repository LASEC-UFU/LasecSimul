/* Own ATmega32U4 USB/PLL startup profile without a connected host.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_USB_H
#define LQ_AVR_USB_H
#include <stdint.h>
#define LQ_AVR_USB_PLL_LOCK_CYCLES UINT64_C(80000)
typedef struct LqAvrUsb {
    uint64_t cycle,lock_due;
    uint8_t pllcsr,pllfrq,uhwcon,usbcon,usbint,udcon,udint,udien,udaddr,profile;
} LqAvrUsb;
int lq_avr_usb_init(LqAvrUsb*,const char*);
int lq_avr_usb_advance(LqAvrUsb*,uint64_t);
int lq_avr_usb_read(void*,uint16_t,uint64_t,uint8_t*);
int lq_avr_usb_write(void*,uint16_t,uint8_t,uint64_t);
int lq_avr_usb_deadline(const LqAvrUsb*,uint64_t*);
/* Fixed external 16 MHz input, PLL prescaler /2, PLLFRQ 0x04 or 0x4a
 * (USB 48 MHz, Timer4 PLL output disconnected). Lock delay is a NOMINAL
 * 5 ms lab parameter, not a silicon timing certificate. PLOCK is read-only.
 * No VBUS/host: USBSTA.ID=1, VBUS=0; no SOF/reset/suspend or endpoint events
 * are invented. Implements byte registers 0x49,0x52,0xd7..0xda,0xe0..0xe3.
 * UDINT/USBINT use write-zero-to-clear. USB disable resets device registers.
 * Bus traffic, endpoints, nonzero address, remote wakeup, low speed, reset
 * CPU, RC input, Timer4 PLL routing and live PLL retuning refuse explicitly.
 * Observe the PLL deadline for wakeups; no allocation or host-time input.
 * Errors preserve the complete state and read/deadline outputs. MAX is
 * reserved; the Core maps data addresses using its AVR 0x800000 tag. */
#endif
