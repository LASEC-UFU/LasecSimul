/* Own finite GPIO register model. SPDX-License-Identifier: GPL-3.0-or-later */
#include "gpio.h"
#include <errno.h>
#include <string.h>
int lq_avr_gpio_init(LqAvrGpio *g,const char *model)
{
    if(!g || !model)return -EINVAL;
    LqAvrGpio next={0};
    if(!strcmp(model,"atmega328p")){next.ports=3;next.mask[0]=0xff;next.mask[1]=0x7f;next.mask[2]=0xff;}
    else if(!strcmp(model,"atmega32u4")){const uint8_t masks[]={0xff,0xc0,0xff,0x44,0xf3};next.ports=5;memcpy(next.mask,masks,sizeof(masks));}
    else return -EINVAL;
    *g=next;return 0;
}
int lq_avr_gpio_inputs(LqAvrGpio *g,unsigned port,uint8_t mask,uint8_t level)
{
    if(!g || !g->ports || g->ports>5 || port>=g->ports || (mask&~g->mask[port]))return -EINVAL;
    if(mask&g->ddr[port])return -EBUSY;
    g->external_mask[port]=mask;g->external_level[port]=level&mask;return 0;
}
static int decode(LqAvrGpio *g,uint16_t address,uint64_t cycle,unsigned *port,unsigned *reg)
{
    if(!g || !g->ports || g->ports>5)return -EINVAL;
    if(address<0x23 || address>=0x23+3*g->ports)return -ENOTSUP;
    if(g->observed && cycle<g->last_cycle)return -ERANGE;
    *port=(address-0x23)/3;*reg=(address-0x23)%3;return 0;
}
int lq_avr_gpio_read(void *opaque,uint16_t address,uint64_t cycle,uint8_t *value)
{
    if(!value)return -EINVAL;
    LqAvrGpio *g=opaque;unsigned p,r;int status=decode(g,address,cycle,&p,&r);if(status)return status;
    uint8_t data=r==1?g->ddr[p]:g->port[p];
    if(!r)data=(uint8_t)((g->ddr[p]&g->port[p])|(~g->ddr[p]&((g->external_level[p]&g->external_mask[p])|(g->port[p]&~g->external_mask[p]))));
    g->last_cycle=cycle;g->observed=true;*value=data&g->mask[p];return 0;
}
int lq_avr_gpio_write(void *opaque,uint16_t address,uint8_t value,uint64_t cycle)
{
    LqAvrGpio *g=opaque;unsigned p,r;int status=decode(g,address,cycle,&p,&r);if(status)return status;
    value&=g->mask[p];
    if(r==1 && (value&g->external_mask[p]))return -EBUSY;
    if(r==0)g->port[p]^=value;else if(r==1)g->ddr[p]=value;else g->port[p]=value;
    g->last_cycle=cycle;g->observed=true;return 0;
}
