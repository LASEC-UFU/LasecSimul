/* Disconnected USB startup, nominal PLL edge and transactional refusals.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "usb.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do{if(!(c)){fprintf(stderr,"USB test %d: %s\n",__LINE__,#c);exit(1);}}while(0)
static unsigned checks=0;
static void refuse(LqAvrUsb* s,uint16_t a,uint8_t v,uint64_t cycle,int expected){LqAvrUsb saved=*s;CHECK(lq_avr_usb_write(s,a,v,cycle)==expected && !memcmp(s,&saved,sizeof(saved)));++checks;}
static uint8_t read(LqAvrUsb* s,uint16_t a,uint64_t cycle){uint8_t value=0xff;CHECK(!lq_avr_usb_read(s,a,cycle,&value));return value;}
int main(void){
    LqAvrUsb s,saved;memset(&s,0xa5,sizeof(s));saved=s;
    CHECK(lq_avr_usb_init(&s,"atmega328p")==-ENOTSUP && !memcmp(&s,&saved,sizeof(s)));
    CHECK(lq_avr_usb_init(NULL,"atmega32u4")==-EINVAL && lq_avr_usb_init(&s,NULL)==-EINVAL);
    CHECK(!lq_avr_usb_init(&s,"atmega32u4"));
    CHECK(read(&s,0x49,0)==0 && read(&s,0x52,0)==4 && read(&s,0xd8,0)==32 && read(&s,0xd9,0)==2 && read(&s,0xe0,0)==1);
    refuse(&s,0x49,2,1,-ENOTSUP);refuse(&s,0x52,0x34,1,-ENOTSUP);refuse(&s,0xd9,0,1,-ENOTSUP);
    refuse(&s,0xe0,0,1,-ENOTSUP);refuse(&s,0xd7,2,1,-ENOTSUP);refuse(&s,0xe9,0,1,-ENOTSUP);
    CHECK(!lq_avr_usb_write(&s,0xd7,1,10) && !lq_avr_usb_write(&s,0xd8,0xa0,10));
    CHECK(!lq_avr_usb_write(&s,0x49,0x10,11) && !lq_avr_usb_write(&s,0x49,0x12,12));
    uint64_t due=0;CHECK(!lq_avr_usb_deadline(&s,&due) && due==80012);
    CHECK(read(&s,0x49,80011)==0x12);refuse(&s,0xd8,0x90,80011,-ENOTSUP);
    CHECK(read(&s,0x49,80012)==0x13 && !lq_avr_usb_deadline(&s,&due) && due==UINT64_MAX);
    CHECK(!lq_avr_usb_write(&s,0x49,0x12,80013) && read(&s,0x49,80013)==0x13); /* RO PLOCK */
    refuse(&s,0x52,0x4a,80013,-ENOTSUP);
    CHECK(!lq_avr_usb_write(&s,0xd8,0x90,80014) && !lq_avr_usb_write(&s,0xe0,0,80014));
    CHECK(!lq_avr_usb_write(&s,0xe2,13,80014) && read(&s,0xe2,80014)==13);
    CHECK(read(&s,0xe1,80014)==0 && read(&s,0xda,80014)==0 && read(&s,0xe3,80014)==0 && read(&s,0xd9,80014)==2);
    for(unsigned bit=1;bit<8;++bit)refuse(&s,0xe0,(uint8_t)(1u<<bit),80014,-ENOTSUP);
    refuse(&s,0xe3,0x81,80014,-ENOTSUP);refuse(&s,0x49,0x10,80014,-ENOTSUP);
    saved=s;uint8_t out=0xa5;CHECK(lq_avr_usb_read(&s,0xf1,80015,&out)==-ENOTSUP && out==0xa5 && !memcmp(&s,&saved,sizeof(s)));
    CHECK(lq_avr_usb_read(&s,0x49,80013,&out)==-EINVAL && out==0xa5 && !memcmp(&s,&saved,sizeof(s)));
    CHECK(lq_avr_usb_advance(&s,UINT64_MAX)==-EINVAL && !memcmp(&s,&saved,sizeof(s)));
    CHECK(!lq_avr_usb_write(&s,0xd8,32,80015));
    CHECK(read(&s,0xe0,80015)==1 && read(&s,0xe2,80015)==0 && read(&s,0xe3,80015)==0);
    CHECK(!lq_avr_usb_write(&s,0x49,0x11,80016) && read(&s,0x49,80016)==0x10);
    CHECK(!lq_avr_usb_write(&s,0x52,0x4a,80017) && !lq_avr_usb_write(&s,0x49,0x12,80018));
    CHECK(!lq_avr_usb_deadline(&s,&due) && due==160018);
    CHECK(!lq_avr_usb_write(&s,0x49,0x12,80019) && !lq_avr_usb_deadline(&s,&due) && due==160018);
    CHECK(!lq_avr_usb_write(&s,0x49,0x10,80020) && !lq_avr_usb_deadline(&s,&due) && due==UINT64_MAX);
    CHECK(!lq_avr_usb_advance(&s,UINT64_MAX-80000));refuse(&s,0x49,0x12,UINT64_MAX-80000,-ERANGE);
    saved=s;due=0xa5;CHECK(lq_avr_usb_deadline(NULL,&due)==-EINVAL && due==0xa5);
    s.profile=0;out=0xa5;CHECK(lq_avr_usb_read(&s,0x49,0,&out)==-EINVAL && out==0xa5);s=saved;
    printf("AVR USB startup model passed: refusals=%u nominalLockCycles=80000 VBUS=0 endpoints=unsupported\n",checks);return 0;
}
