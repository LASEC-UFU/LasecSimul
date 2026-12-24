/* Own client of the unmodified Arduino AVR digital API.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <Arduino.h>
extern "C" {
volatile uint8_t avr_digital_input_pin __attribute__((section(".noinit")));
volatile uint8_t avr_digital_output_pin __attribute__((section(".noinit")));
volatile uint8_t avr_digital_results[2] __attribute__((section(".noinit")));
}
void setup()
{
    pinMode(avr_digital_output_pin,OUTPUT);
    pinMode(avr_digital_input_pin,INPUT_PULLUP);
}
void loop()
{
    avr_digital_results[0]=digitalRead(avr_digital_input_pin);
    digitalWrite(avr_digital_output_pin,avr_digital_results[0]);
    avr_digital_results[1]=digitalRead(avr_digital_input_pin);
    digitalWrite(avr_digital_output_pin,avr_digital_results[1]);
}
#ifdef LQ_AVR_LIBRARY_ENTRY
/* Library-only oracle. The normal build retains the SDK main/init/USB.
 * This entry intentionally does not claim framework startup acceptance. */
int main()
{
    setup();loop();
#ifndef LQ_AVR_LIBRARY_LOOP
    __asm__ volatile(".word 0xffff");
#endif
    for(;;){}
}
#endif
