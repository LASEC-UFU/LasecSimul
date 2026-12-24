/* Own C++ startup/function-pointer client of the original Arduino digital API.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <Arduino.h>
extern "C" {
volatile uint8_t avr_digital_input_pin __attribute__((section(".noinit")));
volatile uint8_t avr_digital_output_pin __attribute__((section(".noinit")));
volatile uint8_t avr_digital_results[2] __attribute__((section(".noinit")));
volatile uint8_t avr_ctor_cookie __attribute__((section(".noinit")));
volatile uint8_t avr_ctor_calls __attribute__((section(".noinit")));
}
struct StartupWitness {
    StartupWitness(){avr_ctor_cookie=0x6d;avr_ctor_calls=0;}
};
static StartupWitness witness;
extern "C" __attribute__((noinline)) int avr_read_pin_ctor(uint8_t pin)
{
    ++avr_ctor_calls;return digitalRead(pin);
}
typedef int (*ReadPin)(uint8_t);
static ReadPin volatile read_pin=avr_read_pin_ctor;
void setup()
{
    pinMode(avr_digital_output_pin,OUTPUT);pinMode(avr_digital_input_pin,INPUT_PULLUP);
}
__attribute__((noinline)) void loop()
{
    ReadPin first=read_pin;avr_digital_results[0]=(uint8_t)first(avr_digital_input_pin);
    digitalWrite(avr_digital_output_pin,avr_digital_results[0]);
    ReadPin second=read_pin;avr_digital_results[1]=(uint8_t)second(avr_digital_input_pin);
    digitalWrite(avr_digital_output_pin,avr_digital_results[1]);
}
#ifdef LQ_AVR_LIBRARY_ENTRY
int main()
{
    setup();loop();
#ifndef LQ_AVR_LIBRARY_LOOP
    __asm__ volatile(".word 0xffff");
#endif
    for(;;){}
}
#endif
