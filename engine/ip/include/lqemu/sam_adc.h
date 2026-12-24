/* Original SAM3X ADC model from Rev C chapters 43 and 45.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_SAM_ADC_H
#define LQEMU_SAM_ADC_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqSamAdc {
    uint32_t mr, seq[2], channels, emr, cwr, cgr, acr, imr, status, over, last, wpsr;
    uint32_t data[16], input_uv[15], reference_uv;
    uint64_t now, mck_hz, sample_due[16], finish_due[16];
    uint16_t sampled[16];
    uint8_t order[16], count, sampling, finishing, last_channel;
    bool clock_enabled, wp, warm;
} LqSamAdc;
/* Explicit single-ended, gain-one, software-triggered profile. Channels 0..14
 * are external; temperature, gain/offset/differential, window comparator,
 * hardware triggers, sleep/free-run and active PDC are refused. Sequence
 * slots, including repeated channels, TAG, 10/12-bit, IRQ and read-to-clear
 * status are modeled. No analog source impedance/noise/silicon calibration.
 * Times are nominal ADC periods, rounded UP from the sequence's common
 * origin, never wall time. First tracking overlaps startup; later tracking
 * overlaps the previous 20-period conversion. TRANSFER is not overlapped. */
bool lq_sam_adc_init(LqSamAdc *,uint64_t origin,uint32_t reference_uv);
/* Idle clock changes only; disabling/retiming an in-flight conversion is a
 * separate clock-domain gate, explicitly refused rather than losing samples. */
bool lq_sam_adc_clock(LqSamAdc *,bool enabled,uint64_t mck_hz,uint64_t now);
bool lq_sam_adc_input_at(LqSamAdc *,unsigned channel,uint32_t microvolts,uint64_t now);
bool lq_sam_adc_inputs_at(LqSamAdc *,const uint32_t microvolts[15],uint64_t now);
bool lq_sam_adc_advance(LqSamAdc *,uint64_t now);
uint64_t lq_sam_adc_deadline(const LqSamAdc *);
bool lq_sam_adc_irq(const LqSamAdc *);
/* False leaves the complete object and read destination unchanged. */
bool lq_sam_adc_read(LqSamAdc *,uint32_t offset,unsigned size,uint32_t *,uint64_t now);
bool lq_sam_adc_write(LqSamAdc *,uint32_t offset,unsigned size,uint32_t,uint64_t now);
#ifdef __cplusplus
}
#endif
#endif
