/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_exti.h"
#include <string.h>
static uint16_t mux(const LqStExti *e) {
    uint16_t next=0;for(unsigned i=0;i<16;++i)next|=e->ports[e->route[i]]&(1u<<i);return next;
}
static void edges(LqStExti *e) {
    const uint16_t next=mux(e);
    e->pending|=(uint16_t)((next & ~e->levels & e->rtsr) | (~next & e->levels & e->ftsr));e->levels=next;
}
void lq_st_exti_init(LqStExti *e) {if(e)memset(e,0,sizeof(*e));}
void lq_st_exti_route_reset(LqStExti *e) {if(e){memset(e->route,0,sizeof(e->route));edges(e);}}
void lq_st_exti_reset(LqStExti *e) {
    if(!e)return;uint16_t ports[9];memcpy(ports,e->ports,sizeof(ports));
    memset(e,0,sizeof(*e));memcpy(e->ports,ports,sizeof(ports));e->levels=mux(e);
}
void lq_st_exti_sample(LqStExti *e,unsigned port,uint16_t levels) {if(e && port<9){e->ports[port]=levels;edges(e);}}
uint16_t lq_st_exti_irq(const LqStExti *e) {return e?(uint16_t)(e->pending & e->imr):0;}
bool lq_st_exti_read(const LqStExti *e,uint32_t at,uint32_t *v) {
    if(!e || !v)return false;
    switch(at){case 0:*v=e->imr;break;case 4:*v=0;break;case 8:*v=e->rtsr;break;
    case 12:*v=e->ftsr;break;case 16:*v=e->swier;break;case 20:*v=e->pending;break;default:return false;}return true;
}
bool lq_st_exti_write(LqStExti *e,uint32_t at,uint32_t v) {
    if(!e || (v&0xffff0000u))return false;
    switch(at){case 0:e->imr=(uint16_t)v;break;case 4:if(v)return false;break;
    case 8:e->rtsr=(uint16_t)v;break;case 12:e->ftsr=(uint16_t)v;break;
    case 16:e->pending|=(uint16_t)(v & ~e->swier & e->imr);e->swier|=(uint16_t)v;break;
    case 20:e->pending&=(uint16_t)~v;e->swier&=(uint16_t)~v;break;default:return false;}return true;
}
bool lq_st_exti_route_read(const LqStExti *e,uint32_t at,uint32_t *v) {
    if(!e || !v || at<8 || at>20 || at%4)return false;
    *v=0;for(unsigned i=0;i<4;++i)*v|=(uint32_t)e->route[at-8+i]<<(i*4);return true;
}
bool lq_st_exti_route_write(LqStExti *e,uint32_t at,uint32_t v) {
    if(!e || at<8 || at>20 || at%4 || v>0xffff)return false;
    for(unsigned i=0;i<4;++i)if(((v>>(i*4))&15)>8)return false;
    for(unsigned i=0;i<4;++i)e->route[at-8+i]=(uint8_t)((v>>(i*4))&15);
    edges(e);return true;
}
