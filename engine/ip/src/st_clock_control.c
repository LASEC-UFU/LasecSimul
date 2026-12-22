/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_clock_control.h"
static bool valid(const LqStClockControl *s){
    const uint32_t scale=(s->pwr_cr>>14)&3;
    const uint64_t limit=(scale==1 || scale==2 || (scale==3 && s->config.scale1_hz))?
        (!s->pll_on || scale==1?s->config.scale3_hz:scale==2?s->config.scale2_hz:s->config.scale1_hz):0;
    const uint64_t flash=(uint64_t)s->config.flash_step_hz*((s->flash_acr&7)+1);
    return s->hclk_num && s->hclk_den && s->hclk_den<=UINT32_MAX &&
        s->hclk_num<=limit*s->hclk_den && s->hclk_num<=flash*s->hclk_den;
}
bool lq_st_clock_control_init(LqStClockControl *s,LqStClockControlConfig c){
    if(!s || c.flash_step_hz<16000000 || c.flash_step_hz>30000000 || c.scale3_hz<16000000 || c.scale3_hz>c.scale2_hz || c.scale2_hz>84000000 ||
       (c.scale1_hz && (c.scale1_hz<c.scale2_hz || c.scale1_hz>100000000)))return false;
    const LqStClockControl value={c,0,0x8000,16000000,1,false,false,false};*s=value;return true;
}
bool lq_st_clock_control_clock(LqStClockControl *s,uint64_t n,uint64_t d,bool gate,bool reset,bool pll_on){
    if(!s)return false;
    LqStClockControl next=*s;next.hclk_num=n;next.hclk_den=d;next.pwr_gate=gate;next.pwr_reset=reset;next.pll_on=pll_on;
    if(reset)next.pwr_cr=0x8000;
    if(!valid(&next))return false;
    *s=next;return true;
}
bool lq_st_clock_control_read(const LqStClockControl *s,bool power,uint32_t offset,uint32_t *value){
    if(!s || !value || offset)return false;
    *value=power?(s->pwr_gate && !s->pwr_reset?s->pwr_cr:0):s->flash_acr;return true;
}
bool lq_st_clock_control_write(LqStClockControl *s,bool power,uint32_t offset,uint32_t value){
    if(!s || offset)return false;
    LqStClockControl next=*s;
    if(power){
        if(!s->pwr_gate || s->pwr_reset)return true;
        if((value&~0xc000u) || ((value>>14)!=1 && (value>>14)!=2 && !((value>>14)==3 && s->config.scale1_hz)) || (s->pll_on && value!=s->pwr_cr))return false;
        next.pwr_cr=value;
    }else{
        if((value&~0x1f07u) || ((value&0xa00u)==0xa00u) || ((value&0x1400u)==0x1400u))return false;
        next.flash_acr=value;
    }
    if(!valid(&next))return false;
    *s=next;return true;
}
