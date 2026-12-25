/* Own nominal ATmega328P ADC, CPU-cycle clock and accepted electrical inputs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_ADC_H
#define LQ_AVR_ADC_H
#include <stdbool.h>
#include <stdint.h>
typedef struct LqAvrAdc {
    uint64_t cycle,start_due,sample_due,finish_due;
    uint32_t input_uv[6];
    uint16_t result,held;
    uint8_t control,mux,didr,phase,stage,selected;
    bool cold,first_active,locked;
} LqAvrAdc;
int lq_avr_adc_init(LqAvrAdc*,const char*);
int lq_avr_adc_advance(LqAvrAdc*,uint64_t);
int lq_avr_adc_inputs_at(LqAvrAdc*,const uint32_t[6],uint64_t);
int lq_avr_adc_read(void*,uint16_t,uint64_t,uint8_t*);
int lq_avr_adc_write(void*,uint16_t,uint8_t,uint64_t);
int lq_avr_adc_irqs(const LqAvrAdc*,uint64_t*);
int lq_avr_adc_accept_irq(LqAvrAdc*,unsigned,uint64_t);
int lq_avr_adc_deadline(const LqAvrAdc*,uint64_t*);
/* 10-bit nominal floor(Vin*1024/Vref), saturated; AVCC=5 V or ideal 1.1 V.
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
 * Free-running advances skip stable periods with constant accepted inputs. */
#endif
