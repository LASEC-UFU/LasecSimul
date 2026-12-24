/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/sam_uotghs.h"
#include <string.h>
#define DETACH UINT32_C(0x100)
#define PAD UINT32_C(0x1000)
#define FREEZE UINT32_C(0x4000)
#define ENABLE UINT32_C(0x8000)
#define ID_ENABLE UINT32_C(0x1000000)
#define DEVICE UINT32_C(0x2000000)
#define CONTROL_MASK (ID_ENABLE|DEVICE|PAD|FREEZE|ENABLE|UINT32_C(0x2000)|3)
#define MODE_MASK UINT32_C(0xc00)
#define DEV_MASK UINT32_C(0xdff)
#define DEVICE_INTERRUPTS UINT32_C(0x7f)
static bool usable(const LqSamUotghs *s){
    return s->peripheral_clock && s->utmi_ready && (s->ctrl&ENABLE) && !(s->ctrl&FREEZE) &&
        ((s->devctrl&MODE_MASK)!=0x400 || s->usb48_ready);
}
void lq_sam_uotghs_init(LqSamUotghs *s){
    memset(s,0,sizeof(*s));s->ctrl=0x03004000;s->devctrl=DETACH;
}
void lq_sam_uotghs_clock(LqSamUotghs *s,bool peripheral,bool utmi,bool usb48){
    s->peripheral_clock=peripheral;s->utmi_ready=utmi;s->usb48_ready=usb48;
}
void lq_sam_uotghs_vbus(LqSamUotghs *s,bool high){
    if(s->vbus!=high)s->status|=2;s->vbus=high;
}
bool lq_sam_uotghs_attached(const LqSamUotghs *s){return s && s->vbus && (s->ctrl&ENABLE) && (s->ctrl&PAD) && !(s->devctrl&DETACH);}
bool lq_sam_uotghs_irq(const LqSamUotghs *s){
    return s && (s->ctrl&ENABLE) && (((s->status&s->ctrl)&3) || (s->devisr&s->devimr&DEVICE_INTERRUPTS));
}
bool lq_sam_uotghs_event(LqSamUotghs *s,LqSamUsbEvent event){
    if(!s || !lq_sam_uotghs_attached(s))return false;
    if(event==LQ_SAM_USB_WAKEUP){s->devisr=(s->devisr&~1u)|16;return true;}
    if(!usable(s))return false;
    switch(event){
    case LQ_SAM_USB_RESET:s->devctrl&=~UINT32_C(0xff);s->frame=0;s->devisr|=8;return true;
    case LQ_SAM_USB_SOF:s->frame=(s->frame+1)&2047;s->devisr|=4;return true;
    case LQ_SAM_USB_SUSPEND:s->devisr=(s->devisr&~16u)|1;return true;
    case LQ_SAM_USB_RESUME:s->devisr=(s->devisr&~1u)|32;return true;
    default:return false;
    }
}
bool lq_sam_uotghs_read(const LqSamUotghs *s,uint32_t o,unsigned size,uint32_t *v){
    if(!s || !v || size!=4 || (o&3))return false;
    uint32_t value;
    switch(o){
    case 0:value=s->devctrl;break;
    case 4:value=s->devisr;break;
    case 0x10:value=s->devimr;break;
    case 0x20:value=s->frame<<3;break;
    case 0x800:value=s->ctrl;break;
    case 0x804:value=s->status|0x400|(s->vbus?0x800:0)|(usable(s)?0x4000:0);break;
    case 0x82c:value=lq_sam_uotghs_attached(s)?10:9;break;
    case 8:case 0xc:case 0x14:case 0x18:case 0x808:case 0x80c:value=0;break;
    default:return false;
    }
    *v=value;return true;
}
bool lq_sam_uotghs_write(LqSamUotghs *s,uint32_t o,unsigned size,uint32_t v){
    if(!s || size!=4 || (o&3))return false;
    LqSamUotghs n=*s;
    switch(o){
    case 0x800:
        if(v&~CONTROL_MASK || (!(v&ID_ENABLE) && !(v&DEVICE)))return false;
        if(!(v&ENABLE)){n.devctrl=DETACH;n.devisr=n.devimr=n.status=n.frame=0;v&=~3u;}
        n.ctrl=v;break;
    case 0:
        if(v&~DEV_MASK || (v&MODE_MASK)==0x800)return false; /* forced HS needs negotiation support */
        if(usable(&n))n.devctrl=(v&~UINT32_C(0x80))|((n.devctrl|v)&0x80);
        break;
    case 8:case 0xc:case 0x14:case 0x18:
        if(v&~DEVICE_INTERRUPTS)return false;
        if(!usable(&n))break;
        if(o==8)n.devisr&=~v;
        if(o==0xc)n.devisr|=v;
        if(o==0x14)n.devimr&=~v;
        if(o==0x18)n.devimr|=v;
        break;
    case 0x808:case 0x80c:
        if(v&~3u)return false;
        if(!(n.ctrl&ENABLE))break;
        if(o==0x808)n.status&=~v;else n.status|=v;
        break;
    default:return false;
    }
    *s=n;return true;
}
