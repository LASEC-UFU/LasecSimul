/* Original SAM3X UOTGHS device control plane, Rev C chapter 39.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_SAM_UOTGHS_H
#define LQEMU_SAM_UOTGHS_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqSamUotghs {
    uint32_t ctrl, devctrl, status, devisr, devimr, frame;
    bool peripheral_clock, utmi_ready, usb48_ready, vbus;
} LqSamUotghs;
typedef enum LqSamUsbEvent {LQ_SAM_USB_RESET,LQ_SAM_USB_SOF,LQ_SAM_USB_SUSPEND,LQ_SAM_USB_WAKEUP,LQ_SAM_USB_RESUME} LqSamUsbEvent;
/* Device mode and global interrupts only. Starts with ID=1, VBUS absent,
 * detached and frozen. Endpoint/FIFO/DMA, host mode, SRP/HNP, test packets,
 * low-speed and remote wakeup are explicitly refused. No invented host,
 * enumeration, packets, SOF timer or USB PHY electrical/cycle fidelity. */
void lq_sam_uotghs_init(LqSamUotghs *);
void lq_sam_uotghs_clock(LqSamUotghs *,bool peripheral,bool utmi,bool usb48);
void lq_sam_uotghs_vbus(LqSamUotghs *,bool high);
bool lq_sam_uotghs_event(LqSamUotghs *,LqSamUsbEvent);
bool lq_sam_uotghs_attached(const LqSamUotghs *);
bool lq_sam_uotghs_irq(const LqSamUotghs *);
bool lq_sam_uotghs_read(const LqSamUotghs *,uint32_t offset,unsigned size,uint32_t *);
/* No mutation on false, including unsupported feature requests. */
bool lq_sam_uotghs_write(LqSamUotghs *,uint32_t offset,unsigned size,uint32_t);
#ifdef __cplusplus
}
#endif
#endif
