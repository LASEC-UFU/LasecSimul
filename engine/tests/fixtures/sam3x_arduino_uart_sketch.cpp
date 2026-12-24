// SPDX-License-Identifier: GPL-3.0-or-later
// SDK main/init/variant/UART handler/ring buffers/Serial/USB stay unmodified.
#include <Arduino.h>
extern "C" {
volatile uint32_t sam_arduino_state[32];
uint32_t sam_arduino_initialized=0x13579bdf;
}
namespace {
struct Witness {Witness(){sam_arduino_state[0]=0x43544f52;}} witness;
const uint8_t bytes[]={0x00,0x55,0xa6,0xff,0x80,0x01,0x7f,0xaa,0x10,0x08,0x04,0x02,0xfe,0x81,0x33,0xcc};
void edge(){++sam_arduino_state[20];}
void fail(unsigned code){
    sam_arduino_state[15]=code;
    PIOA->PIO_PER=1u<<14;PIOA->PIO_OER=1u<<14;PIOA->PIO_SODR=1u<<14;
    for(;;)__WFI();
}
}
void setup(){
    if(sam_arduino_state[0]!=0x43544f52 || sam_arduino_initialized!=0x13579bdf)fail(1);
    if(SystemCoreClock!=84000000 || millis()<1)fail(2);
    sam_arduino_state[1]=0x41524455;sam_arduino_state[2]=millis();
    pinMode(LED_BUILTIN,OUTPUT);pinMode(22,INPUT);attachInterrupt(digitalPinToInterrupt(22),edge,RISING);
    digitalWrite(LED_BUILTIN,HIGH);
    const UARTClass::UARTModes modes[]={SERIAL_8E1,SERIAL_8O1,SERIAL_8S1,SERIAL_8M1,SERIAL_8N1};
    for(unsigned p=0;p<5;++p){
        Serial.begin(115200,modes[p]);sam_arduino_state[5]=p+1;
        if(Serial.write(bytes,sizeof(bytes))!=sizeof(bytes))fail(10+p);
        Serial.flush();++sam_arduino_state[6];
        const auto begin=millis();
        while(Serial.available()<16)if(millis()-begin>20)fail(20+p);
        for(unsigned i=0;i<16;++i){const int value=Serial.read();if(value!=bytes[i])fail(30+p);++sam_arduino_state[7];}
        if(Serial.available()!=0 || Serial.read()!=-1)fail(40+p);
        sam_arduino_state[8+p]=UART->UART_BRGR;Serial.end();
    }
    detachInterrupt(digitalPinToInterrupt(22));sam_arduino_state[3]=millis();sam_arduino_state[4]=2;
    digitalWrite(LED_BUILTIN,LOW);
}
void loop(){__WFI();}
