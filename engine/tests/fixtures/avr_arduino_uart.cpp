/* Original HardwareSerial client, own CRT entry, electrical loopback required.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <Arduino.h>
#include <avr/interrupt.h>
#if defined(__AVR_ATmega32U4__)
#define serialPort Serial1
#else
#define serialPort Serial
#endif
extern "C" {
volatile uint8_t avr_uart_results[8] __attribute__((section(".noinit")));
volatile uint8_t avr_uart_count __attribute__((section(".noinit")));
}
void setup(){serialPort.begin(250000,SERIAL_8E2);}
void loop(){
    const uint8_t bytes[]={0,255,85,166,10,13,127,128};avr_uart_count=0;
    serialPort.write(bytes,sizeof(bytes));serialPort.flush();
    while(serialPort.available()<8){}
    for(uint8_t i=0;i<8;++i){avr_uart_results[i]=(uint8_t)serialPort.read();avr_uart_count=i+1;}
}
#ifdef LQ_AVR_LIBRARY_ENTRY
int main(){setup();sei();loop();for(;;){}}
#endif
