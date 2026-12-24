// SPDX-License-Identifier: GPL-3.0-or-later
// Owned application. Arduino main/init/USB/time/GPIO/analog APIs stay original.
#include <Arduino.h>
#include <stdint.h>
extern "C" {
volatile uint32_t sam_arduino_state[96];
uint32_t sam_arduino_initialized=0x13579bdf;
void ADC_Handler(void) {
    const uint32_t status=ADC->ADC_ISR;
    if(status&ADC_ISR_DRDY){
        sam_arduino_state[14]=ADC->ADC_LCDR;
        sam_arduino_state[13]=__get_IPSR();
        ADC->ADC_IDR=ADC_IDR_DRDY;
        ++sam_arduino_state[12];
    }
}
}
namespace {
struct Witness {Witness(){sam_arduino_state[0]=0x43544f52;}} witness;
uint32_t expected(unsigned ch){return ch%5==4?4095:(ch%5)*1024;}
void fail(uint32_t code){sam_arduino_state[15]=code;digitalWrite(23,HIGH);for(;;)__WFI();}
void edge(){if(digitalRead(22)!=HIGH)return;++sam_arduino_state[6];sam_arduino_state[7]=__get_IPSR();}
void adcProfile(){
    if(adc_init(ADC,SystemCoreClock,ADC_FREQ_MAX,ADC_STARTUP_FAST))fail(10);
    adc_configure_timing(ADC,0,ADC_SETTLING_TIME_3,1);
    adc_configure_trigger(ADC,ADC_TRIG_SW,0);
    adc_disable_interrupt(ADC,0xffffffff);adc_disable_all_channel(ADC);
}
}
void setup(){
    pinMode(23,OUTPUT);digitalWrite(23,LOW);
    if(sam_arduino_state[0]!=0x43544f52 || sam_arduino_initialized!=0x13579bdf)fail(1);
    if(SystemCoreClock!=84000000 || millis()<1)fail(2);
    sam_arduino_state[1]=0x41524455;sam_arduino_state[2]=millis();sam_arduino_state[3]=micros();
    pinMode(LED_BUILTIN,OUTPUT);pinMode(22,INPUT);
    attachInterrupt(digitalPinToInterrupt(22),edge,RISING);
    digitalWrite(LED_BUILTIN,HIGH);sam_arduino_state[4]=digitalRead(22);sam_arduino_state[5]=1;
}
void loop(){
    if(sam_arduino_state[5]==1 && sam_arduino_state[6]){
        detachInterrupt(digitalPinToInterrupt(22));sam_arduino_state[8]=digitalRead(22);
        for(unsigned resolution=10;resolution<=12;resolution+=2){
            analogReadResolution(resolution);
            for(unsigned pin=0;pin<12;++pin){
                const unsigned channel=g_APinDescription[A0+pin].ulADCChannelNumber;
                const uint32_t value=analogRead(A0+pin),want=expected(channel)>>(12-resolution);
                sam_arduino_state[(resolution==10?32:44)+pin]=value;
                if(value!=want)fail(20+pin+(resolution==12?12:0));
            }
        }
        sam_arduino_state[9]=sam_arduino_state[32];
        // A real ADC IRQ must wake the native CPU from WFI and enter vector 53.
        adcProfile();adc_enable_channel(ADC,ADC_CHANNEL_7);
        NVIC_DisableIRQ(ADC_IRQn);NVIC_ClearPendingIRQ(ADC_IRQn);NVIC_SetPriority(ADC_IRQn,1);NVIC_EnableIRQ(ADC_IRQn);
        adc_enable_interrupt(ADC,ADC_IER_DRDY);adc_start(ADC);
        const auto irqBegin=millis();
        while(!sam_arduino_state[12]){if(millis()-irqBegin>=5)fail(80);__WFI();}
        NVIC_DisableIRQ(ADC_IRQn);NVIC_ClearPendingIRQ(ADC_IRQn);
        if(sam_arduino_state[12]!=1 || sam_arduino_state[13]!=53 || sam_arduino_state[14]!=expected(7))fail(50);
        sam_arduino_state[26]=NVIC_GetPendingIRQ(ADC_IRQn);
        if(sam_arduino_state[26])fail(51);
        // Numeric order, all 15 external channels, no reads until final EOC.
        adc_disable_all_channel(ADC);ADC->ADC_EMR=ADC_EMR_TAG;ADC->ADC_CHER=0x7fff;adc_start(ADC);
        uint32_t status;do{status=ADC->ADC_ISR;}while(!(status&ADC_ISR_EOC14));
        sam_arduino_state[16]=status;sam_arduino_state[17]=ADC->ADC_OVER;sam_arduino_state[18]=ADC->ADC_LCDR;
        if((status&0x03007fff)!=0x03007fff || sam_arduino_state[17] || sam_arduino_state[18]!=(0xe000|expected(14)))fail(52);
        for(unsigned ch=0;ch<15;++ch){const auto value=ADC->ADC_CDR[ch];sam_arduino_state[64+ch]=value;if(value!=expected(ch))fail(60+ch);}
        sam_arduino_state[19]=ADC->ADC_ISR;if(sam_arduino_state[19]&0x03007fff)fail(75);
        // Position mask and electrical channel set coincide, but order changes:
        // enabled slots 0,7,14 -> inputs 7,14,0, with all three pads assigned.
        adc_disable_all_channel(ADC);ADC->ADC_MR|=ADC_MR_USEQ;
        ADC->ADC_SEQR1=0xe0000007;ADC->ADC_SEQR2=0;ADC->ADC_CHER=0x4081;adc_start(ADC);
        do{status=ADC->ADC_ISR;}while(!(status&ADC_ISR_EOC0));
        sam_arduino_state[20]=status;sam_arduino_state[21]=ADC->ADC_LCDR;
        sam_arduino_state[22]=ADC->ADC_CDR[7];sam_arduino_state[23]=ADC->ADC_CDR[14];
        sam_arduino_state[24]=ADC->ADC_ISR;sam_arduino_state[25]=ADC->ADC_MR;
        if((status&0x03007fff)!=0x03004081 || sam_arduino_state[21]!=expected(0) ||
            sam_arduino_state[22]!=expected(7) || sam_arduino_state[23]!=expected(14) || (sam_arduino_state[24]&0x03007fff))fail(76);
        const auto begin=millis();delay(3);sam_arduino_state[10]=millis()-begin;sam_arduino_state[11]=micros();
        if(sam_arduino_state[8]!=HIGH || sam_arduino_state[6]!=1 || sam_arduino_state[10]<3 || sam_arduino_state[11]<sam_arduino_state[3])fail(3);
        digitalWrite(LED_BUILTIN,LOW);sam_arduino_state[5]=2;
    }
    if(sam_arduino_state[5]==2)__WFI();
}
