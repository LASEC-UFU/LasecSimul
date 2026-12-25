/* Own library client; analogRead/analogReference come from the original SDK.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <Arduino.h>
extern "C" {
volatile uint16_t avr_adc_results[4] __attribute__((section(".noinit")));
volatile uint8_t avr_adc_count __attribute__((section(".noinit")));
}
void setup(){ADCSRA=_BV(ADEN)|_BV(ADPS2)|_BV(ADPS1)|_BV(ADPS0);DIDR0=15;}
void loop(){
    avr_adc_count=0;analogReference(DEFAULT);
    for(uint8_t pin=0;pin<4;++pin){avr_adc_results[pin]=(uint16_t)analogRead((uint8_t)(A0+pin));avr_adc_count=pin+1;}
}
#ifdef LQ_AVR_LIBRARY_ENTRY
int main(){setup();loop();for(;;){}}
#endif
