/* Own nominal ATmega328P/32U4 ADC, CPU-cycle clock and accepted inputs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_ADC_H
#define LQ_AVR_ADC_H
#include <stdbool.h>
#include <stdint.h>
typedef struct LqAvrAdc {
    uint64_t cycle,start_due,sample_due,finish_due;
    uint32_t input_uv[14];
    uint16_t result,held;
    uint8_t control,mux,didr,phase,stage,selected,control_b,selected_b,didr2;
    bool cold,first_active,locked,leonardo;
} LqAvrAdc;
int lq_avr_adc_init(LqAvrAdc*,const char*);
int lq_avr_adc_advance(LqAvrAdc*,uint64_t);
int lq_avr_adc_inputs_at(LqAvrAdc*,const uint32_t[6],uint64_t);
/* Physical ADC numbering: 0..5 on 328P; 0,1,4..13 on 32U4.
 * Count must be 6 or 14 respectively; absent 32U4 ADC2/3 are ignored. */
int lq_avr_adc_channels_at(LqAvrAdc*,const uint32_t*,unsigned,uint64_t);
int lq_avr_adc_read(void*,uint16_t,uint64_t,uint8_t*);
int lq_avr_adc_write(void*,uint16_t,uint8_t,uint64_t);
int lq_avr_adc_irqs(const LqAvrAdc*,uint64_t*);
int lq_avr_adc_accept_irq(LqAvrAdc*,unsigned,uint64_t);
int lq_avr_adc_deadline(const LqAvrAdc*,uint64_t*);
/* 328P: 10-bit nominal floor(Vin*1024/Vref), AVCC=5 V or ideal 1.1 V.
 * PC0..PC5, internal bandgap and ground; /2..128 (ADPS=0/1 both /2).
 * The divided clock starts low; its first rise is a half period after ADEN.
 * Next ADC rising edge starts a conversion; sample at 13.5/1.5 clocks and
 * completion at 25/13 clocks after that edge. Free-running starts the next
 * normal conversion immediately on completion, regardless of ADIF.
 * ADCL locks both result bytes; completions while locked lose the new data
 * but still set ADIF. ADCH unlocks; no deferred result is published.
 * ADLAR changes read alignment immediately. DIDR0 controls digital readback.
 * AREF pad, ADC6/7, temperature, analog settling/noise, auto triggers other
 * than free-running, ACME/power reduction and busy prescaler changes refuse.
 * Accepted input update precedes a sample at the same unprocessed timestamp.
 * Time UINT64_MAX is reserved. Failures preserve complete state and output.
 * Free-running advances skip stable periods with constant accepted inputs.
 * 32U4: twelve single-ended channels ADC0/1/4..13, MUX5 in ADCSRB,
 * DIDR0=F3 and DIDR2=3F; bandgap/ground at mux 30/31. AVCC=5 V or
 * ideal internal 2.56 V. Uses floor(Vin*1023/Vref), saturated, following
 * the single-ended equation in 7766J section 24.8; physical transfer
 * thresholds/accuracy are not certified by this nominal profile.
 * IRQ=28 (vector 29, reset excluded) instead of 20. Same 25/13 and 13.5/1.5 clock timeline.
 * Idle unsupported MUX combinations may be configured, but starting an
 * unsupported differential/temperature/absent-channel conversion refuses.
 * ADHSM, ACME, non-free-run triggers and AREF conversions still refuse. */
#endif
