/* SAM PIO digital domain, original implementation from SAM3X/A Rev C ch.31.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_SAM_PIO_H
#define LQEMU_SAM_PIO_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqSamPioConfig {
    uint32_t pins, fixed_pio, reset_psr, reset_odsr;
} LqSamPioConfig;
typedef struct LqSamPio {
    LqSamPioConfig config;
    uint32_t psr, osr, odsr, pdsr, imr, isr, mdsr, pusr, absr, owsr;
    uint32_t aimmr, elsr, frlhsr, wpsr;
    bool clock, wp;
} LqSamPio;
typedef struct LqSamPioPad { bool enabled, high, pullup; } LqSamPioPad;
/* Config and all pin masks are explicit: this IP does not infer a package,
 * MATRIX/system-pad ownership or a peripheral A/B producer. */
bool lq_sam_pio_init(LqSamPio *, LqSamPioConfig);
void lq_sam_pio_reset(LqSamPio *);
void lq_sam_pio_clock(LqSamPio *, bool);
/* One accepted electrical solve. No invented latch-to-pad loopback. Clock
 * disabled freezes PDSR and detection; output control is asynchronous. Core
 * scheduling/synchronizer latency and input filters are separate concerns. */
void lq_sam_pio_sample(LqSamPio *, uint32_t pads);
bool lq_sam_pio_irq(const LqSamPio *);
LqSamPioPad lq_sam_pio_pad(const LqSamPio *, unsigned pin);
/* Word aligned only; output untouched on invalid read, model untouched on
 * unsupported write. Filters are deliberately refused on enable; no debounce
 * or glitch-filter timing is claimed. WO reads/RO writes are refused. WP
 * violations are successful bus writes ignored by hardware, with WPSR report.
 * WPVSRC uses the relative register byte offset (Rev C allows offset or code). */
bool lq_sam_pio_read(LqSamPio *, uint32_t offset, unsigned size, uint32_t *);
bool lq_sam_pio_write(LqSamPio *, uint32_t offset, unsigned size, uint32_t);
#ifdef __cplusplus
}
#endif
#endif
