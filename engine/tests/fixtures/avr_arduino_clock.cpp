/* Original SDK main/init; ordinary Arduino sketch, no host-injected SRAM.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <Arduino.h>
extern "C" {
volatile uint32_t avr_clock_results[12];
volatile uint8_t avr_clock_count;
}
void setup(){pinMode(LED_BUILTIN,OUTPUT);digitalWrite(LED_BUILTIN,LOW);}
void loop()
{
    if(avr_clock_count>=6){delay(1);return;}
    const uint8_t index=avr_clock_count;
    const uint32_t duration=(index&1)?3:2;
    digitalWrite(LED_BUILTIN,(index&1)?LOW:HIGH);
    const uint32_t us=micros(),ms=millis();
#ifdef LQ_AVR_CLOCK_NO_DELAY
    delay(0); /* Negative control: executable firmware, wrong temporal behavior. */
#else
    delay(duration);
#endif
    const uint32_t elapsedUs=micros()-us,elapsedMs=millis()-ms;
    avr_clock_results[index*2]=elapsedUs;avr_clock_results[index*2+1]=elapsedMs;
    if(elapsedUs<duration*1000 || elapsedUs>duration*1000+100 || elapsedMs<duration-1 || elapsedMs>duration+1){
        digitalWrite(LED_BUILTIN,HIGH);for(;;){} /* Visible failure, no fake success. */
    }
    ++avr_clock_count;
}
