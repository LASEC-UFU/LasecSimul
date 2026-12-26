/* Register facts: ATmega16U4/32U4 datasheet 7766J, sections 6.11,21.13,22.18.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "usb.h"
#include <errno.h>
#include <stdbool.h>
#include <string.h>
static bool running(const LqAvrUsb* s){return (s->usbcon&0xa0)==0x80;}
static bool frequency(uint8_t v){return v==4 || v==0x4a;}
static bool valid(const LqAvrUsb* s){
    if(!s || s->profile!=0x34 || s->cycle==UINT64_MAX || (s->pllcsr&0xec) || !frequency(s->pllfrq) ||
       (s->uhwcon&0xfe) || (s->usbcon&0x4e) || s->usbint || (s->udcon&0xfe) || s->udint || (s->udien&0x82) || s->udaddr)return false;
    if(s->pllcsr&2){if(!(s->pllcsr&16))return false;
        if(s->pllcsr&1){if(s->lock_due!=UINT64_MAX)return false;}
        else if(s->lock_due==UINT64_MAX || s->lock_due<=s->cycle)return false;
    }else if((s->pllcsr&1) || s->lock_due!=UINT64_MAX)return false;
    return !running(s) || (s->pllcsr&3)==3;
}
static int advance(LqAvrUsb* s,uint64_t cycle){
    if(cycle==UINT64_MAX || cycle<s->cycle)return -EINVAL;
    if(s->lock_due!=UINT64_MAX && cycle>=s->lock_due){s->pllcsr|=1;s->lock_due=UINT64_MAX;}
    s->cycle=cycle;return 0;
}
int lq_avr_usb_init(LqAvrUsb* s,const char* model){
    if(!s || !model)return -EINVAL;
    if(strcmp(model,"atmega32u4"))return -ENOTSUP;
    LqAvrUsb n;memset(&n,0,sizeof(n));n.profile=0x34;n.lock_due=UINT64_MAX;n.pllfrq=4;n.usbcon=32;n.udcon=1;*s=n;return 0;
}
int lq_avr_usb_advance(LqAvrUsb* s,uint64_t cycle){
    if(!valid(s))return -EINVAL;
    LqAvrUsb n=*s;int status=advance(&n,cycle);if(status)return status;*s=n;return 0;
}
static bool address(uint16_t a){return a==0x49 || a==0x52 || (a>=0xd7 && a<=0xda) || (a>=0xe0 && a<=0xe3);}
int lq_avr_usb_read(void* opaque,uint16_t a,uint64_t cycle,uint8_t* out){
    LqAvrUsb* s=opaque;if(!out || !valid(s))return -EINVAL;if(!address(a))return -ENOTSUP;
    LqAvrUsb n=*s;int status=advance(&n,cycle);if(status)return status;uint8_t v=0;
    switch(a){case 0x49:v=n.pllcsr;break;case 0x52:v=n.pllfrq;break;case 0xd7:v=n.uhwcon;break;
        case 0xd8:v=n.usbcon;break;case 0xd9:v=2;break;case 0xda:v=n.usbint;break;
        case 0xe0:v=n.udcon;break;case 0xe1:v=n.udint;break;case 0xe2:v=n.udien;break;case 0xe3:v=n.udaddr;break;}
    *s=n;*out=v;return 0;
}
int lq_avr_usb_write(void* opaque,uint16_t a,uint8_t value,uint64_t cycle){
    LqAvrUsb* s=opaque;if(!valid(s))return -EINVAL;if(!address(a))return -ENOTSUP;
    LqAvrUsb n=*s;int status=advance(&n,cycle);if(status)return status;
    switch(a){
    case 0x49:{
        if(value&0xec)return -ENOTSUP;const uint8_t next=value&0x12;
        if((next&2) && !(next&16))return -ENOTSUP;
        if((n.pllcsr&2) && (next&2) && ((n.pllcsr^next)&16))return -ENOTSUP;
        if(!(next&2)){
            if(running(&n))return -ENOTSUP;n.pllcsr=next;n.lock_due=UINT64_MAX;
        }else if(!(n.pllcsr&2)){
            if(LQ_AVR_USB_PLL_LOCK_CYCLES>=UINT64_MAX-cycle)return -ERANGE;
            n.pllcsr=next;n.lock_due=cycle+LQ_AVR_USB_PLL_LOCK_CYCLES;
        }break;
    }
    case 0x52:
        if(!frequency(value) || ((n.pllcsr&2) && value!=n.pllfrq))return -ENOTSUP;n.pllfrq=value;break;
    case 0xd7:if(value&0xfe)return -ENOTSUP;n.uhwcon=value;break;
    case 0xd8:
        if((value&0x4e) || ((value&0xa0)==0x80 && (n.pllcsr&3)!=3))return -ENOTSUP;
        n.usbcon=value;if(!(value&128)){n.udcon=1;n.udint=0;n.udien=0;n.udaddr=0;}break;
    case 0xd9:return -ENOTSUP; /* read-only status */
    case 0xda:if(value&0xfe)return -ENOTSUP;n.usbint&=value;break;
    case 0xe0:if(!(n.usbcon&128) || (value&0xfe))return -ENOTSUP;n.udcon=value;break;
    case 0xe1:if(!(n.usbcon&128) || (value&0x82))return -ENOTSUP;n.udint&=value;break;
    case 0xe2:if(!(n.usbcon&128) || (value&0x82))return -ENOTSUP;n.udien=value;break;
    case 0xe3:if(!(n.usbcon&128) || value)return -ENOTSUP;n.udaddr=0;break;
    }
    if(!valid(&n))return -EINVAL;*s=n;return 0;
}
int lq_avr_usb_deadline(const LqAvrUsb* s,uint64_t* out){if(!out || !valid(s))return -EINVAL;*out=s->lock_due;return 0;}
