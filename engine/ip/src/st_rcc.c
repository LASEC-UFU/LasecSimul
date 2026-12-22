/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_rcc.h"
#define CCM (1u<<20)
#define SYSCFG (1u<<14)
bool lq_st_rcc_init(LqStRcc *r,uint32_t hz){
    return lq_st_rcc_init_devices(r,hz,0x1ff,CCM);
}
bool lq_st_rcc_init_devices(LqStRcc *r,uint32_t hz,uint32_t mask,uint32_t fixed){
    if(!r || hz!=16000000 || !mask || (mask&~0x1ffu) || (fixed&~CCM))return false;
    const LqStRcc value={0x83,fixed,0,0,0};*r=value;return true;
}
bool lq_st_rcc_gpio_access(const LqStRcc *r,unsigned port){return r && port<9 && (r->ahb1enr & (1u<<port)) && !(r->ahb1rstr & (1u<<port));}
bool lq_st_rcc_syscfg_access(const LqStRcc *r){return r && (r->apb2enr & SYSCFG) && !(r->apb2rstr & SYSCFG);}
bool lq_st_rcc_read(const LqStRcc *r,uint32_t at,uint32_t *v){
    if(!r || !v)return false;
    switch(at){case 0:*v=r->cr;break;case 4:*v=0x24003010;break;case 8:case 12:*v=0;break;
    case 0x10:*v=r->ahb1rstr;break;case 0x24:*v=r->apb2rstr;break;
    case 0x30:*v=r->ahb1enr;break;case 0x44:*v=r->apb2enr;break;default:return false;}return true;
}
bool lq_st_rcc_write(LqStRcc *r,uint32_t at,uint32_t v,LqStRccEffects *effects){
    return lq_st_rcc_write_devices(r,at,v,effects,0x1ff,CCM);
}
bool lq_st_rcc_write_devices(LqStRcc *r,uint32_t at,uint32_t v,LqStRccEffects *effects,uint32_t mask,uint32_t fixed){
    if(!r || !effects || !mask || (mask&~0x1ffu) || (fixed&~CCM))return false;
    LqStRcc next=*r;LqStRccEffects out={0};
    switch(at){
    case 0:if(!(v&1) || (v&~0xfffbu))return false;next.cr=(v&0xf8u)|3;break;
    case 4:if(v!=0x24003010)return false;break;
    case 8:case 12:if(v)return false;break;
    case 0x10:if(v&~mask)return false;out.gpio_reset=(uint16_t)(v&~r->ahb1rstr);next.ahb1rstr=v;break;
    case 0x24:if(v&~SYSCFG)return false;out.syscfg_reset=(v&~r->apb2rstr&SYSCFG)!=0;next.apb2rstr=v;break;
    case 0x30:if((v&fixed)!=fixed || (v&~(fixed|mask)))return false;next.ahb1enr=v;break;
    case 0x44:if(v&~SYSCFG)return false;next.apb2enr=v;break;
    default:return false;
    }
    *r=next;*effects=out;return true;
}
