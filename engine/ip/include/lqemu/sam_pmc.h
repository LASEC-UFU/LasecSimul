/* SAM3X PMC bootstrap subset, original implementation from Rev C ch.27/28.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_SAM_PMC_H
#define LQEMU_SAM_PMC_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqSamPmc {
    uint32_t mor, pllar, mckr, sr, imr, pcsr, wpsr;
    uint64_t now, xtal_due, select_due, pll_due, mck_due, hz, main_hz, pll_hz;
    bool wp;
    uint32_t uckr, usb, scsr, pcsr1;
    uint64_t upll_due;
    bool usb_profile, adc_profile, uart_profile;
} LqSamPmc;
/* Explicit nominal laboratory oscillator: internal RC 4 MHz, external crystal
 * 12 MHz, slow RC 32 kHz. No calibrated silicon/PLL jitter claim. Startup uses
 * XTST*8/COUNT*8 slow cycles; source/MCK switch uses one nominal slow cycle,
 * a profile latency rather than an assertion about physical switching cycles.
 * The default profile refuses RC retuning, source loss, UPLL, PCK, sleep/wait/backup, failure detection,
 * PCR and devices other than PIO A..D (IDs 11..14) are refused. */
void lq_sam_pmc_init(LqSamPmc *,uint64_t origin);
/* Explicit additional domain: UOTGHS ID40, 12 MHz crystal -> 480 MHz UPLL,
 * USB divider/system gate. CPU source remains the bootstrap profile. */
void lq_sam_pmc_init_usb(LqSamPmc *,uint64_t origin);
/* USB profile plus the explicitly implemented ADC peripheral gate ID37. */
void lq_sam_pmc_init_adc(LqSamPmc *,uint64_t origin);
/* ADC/USB profile plus UART peripheral gate ID8. Prior profiles stay strict. */
void lq_sam_pmc_init_uart(LqSamPmc *,uint64_t origin);
bool lq_sam_pmc_utmi_ready(const LqSamPmc *);
uint64_t lq_sam_pmc_usb_hz(const LqSamPmc *);
bool lq_sam_pmc_advance(LqSamPmc *,uint64_t now);
uint64_t lq_sam_pmc_deadline(const LqSamPmc *);
bool lq_sam_pmc_read(const LqSamPmc *,uint32_t offset,unsigned size,uint32_t *);
/* Transactional on false: callers can copy before a write/advance to stage a
 * native clock transaction. A change of hz is committed only after native API
 * success. Invalid key writes are ignored, like hardware. */
bool lq_sam_pmc_write(LqSamPmc *,uint32_t offset,unsigned size,uint32_t value,uint64_t now);
bool lq_sam_pmc_irq(const LqSamPmc *);
#ifdef __cplusplus
}
#endif
#endif
