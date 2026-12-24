/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/esp_irq.h"
#include <string.h>
bool lq_esp_irq_layout(unsigned model,LqEspIrqLayout *out)
{
    if(!out)return false;
    LqEspIrqLayout layout;
    if(model==LQ_ESP_IRQ_LX6)layout=(LqEspIrqLayout){0x3ff000dc,{0x3ff00104,0x3ff00218},{0x3ff000ec,0x3ff000f8},69,3,24};
    else if(model==LQ_ESP_IRQ_LX7)layout=(LqEspIrqLayout){0x600c0030,{0x600c2000,0x600c2800},{0x600c218c,0x600c298c},99,4,79};
    else return false;
    *out=layout;return true;
}
bool lq_esp_irq_init(LqEspIrq *state,unsigned model)
{
    LqEspIrqLayout layout;if(!state || !lq_esp_irq_layout(model,&layout))return false;
    LqEspIrq initial={0};initial.model=(uint8_t)model;
    memset(initial.route,16,sizeof(initial.route));*state=initial;return true;
}
void lq_esp_irq_reset(LqEspIrq *state)
{if(state)(void)lq_esp_irq_init(state,state->model);}
bool lq_esp_irq_reset_routes(LqEspIrq *state,unsigned cpu)
{
    LqEspIrqLayout layout;if(!state || cpu>1 || !lq_esp_irq_layout(state->model,&layout))return false;
    memset(state->route[cpu],16,sizeof(state->route[cpu]));return true;
}
int lq_esp_irq_external_index(unsigned line)
{
    static const uint8_t lines[]={0,1,2,3,4,5,8,9,10,12,13,14,17,18,19,20,21,22,23,24,25,26,27,28,30,31};
    for(unsigned i=0;i<sizeof(lines);++i)if(lines[i]==line)return (int)i;
    return -1;
}
static void input(LqEspIrq *state,unsigned cpu,unsigned source,bool level)
{
    const uint32_t bit=UINT32_C(1)<<(source%32);
    if(level)state->inputs[cpu][source/32]|=bit;else state->inputs[cpu][source/32]&=~bit;
}
bool lq_esp_irq_source(LqEspIrq *state,unsigned cores,unsigned source,bool level)
{
    LqEspIrqLayout layout;if(!state || !cores || (cores&~3u) || !lq_esp_irq_layout(state->model,&layout) || source>=layout.sources ||
        (source>=layout.software_source && source<layout.software_source+4))return false;
    for(unsigned cpu=0;cpu<2;++cpu)if(cores&(1u<<cpu))input(state,cpu,source,level);
    return true;
}
uint32_t lq_esp_irq_outputs(const LqEspIrq *state,unsigned cpu)
{
    LqEspIrqLayout layout;if(!state || cpu>1 || !lq_esp_irq_layout(state->model,&layout))return 0;
    uint32_t output=0;
    for(unsigned source=0;source<layout.sources;++source){
        unsigned line=state->route[cpu][source];
        if((state->inputs[cpu][source/32]&(UINT32_C(1)<<(source%32))) && lq_esp_irq_external_index(line)>=0)output|=UINT32_C(1)<<line;
    }
    return output;
}
typedef struct Register {unsigned kind,cpu,index;} Register;
static bool decode(const LqEspIrq *state,uint32_t address,Register *reg)
{
    LqEspIrqLayout layout;if(!state || (address&3) || !lq_esp_irq_layout(state->model,&layout))return false;
    if(address>=layout.software && address-layout.software<16){*reg=(Register){1,0,(address-layout.software)/4};return true;}
    for(unsigned cpu=0;cpu<2;++cpu){
        if(address>=layout.map[cpu] && address-layout.map[cpu]<4*layout.sources){*reg=(Register){2,cpu,(address-layout.map[cpu])/4};return true;}
        if(address>=layout.status[cpu] && address-layout.status[cpu]<4*layout.status_words){*reg=(Register){3,cpu,(address-layout.status[cpu])/4};return true;}
    }
    return false;
}
bool lq_esp_irq_read(const LqEspIrq *state,uint32_t address,uint32_t *value)
{
    Register reg;if(!value || !decode(state,address,&reg))return false;
    if(reg.kind==1)*value=(state->software>>reg.index)&1u;
    else if(reg.kind==2)*value=state->route[reg.cpu][reg.index];
    else *value=state->inputs[reg.cpu][reg.index];
    return true;
}
bool lq_esp_irq_write(LqEspIrq *state,uint32_t address,uint32_t value)
{
    Register reg;if(!decode(state,address,&reg))return false;
    if(reg.kind==1){
        LqEspIrqLayout layout;(void)lq_esp_irq_layout(state->model,&layout);
        const uint8_t bit=(uint8_t)(1u<<reg.index);
        if(value&1)state->software|=bit;else state->software&=(uint8_t)~bit;
        for(unsigned cpu=0;cpu<2;++cpu)input(state,cpu,layout.software_source+reg.index,(value&1)!=0);
    }else if(reg.kind==2)state->route[reg.cpu][reg.index]=(uint8_t)(value&31);
    return true;
}
