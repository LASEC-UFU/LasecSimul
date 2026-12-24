/* Original simple GPIO/IO_MUX model, based on Espressif register facts.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/esp_gpio.h"
#include <string.h>
bool lq_esp_gpio_layout(unsigned model,LqEspGpioLayout *out)
{
    if(!out)return false;
    LqEspGpioLayout layout;
    if(model==LQ_ESP_IRQ_LX6){
        const uint64_t present=UINT64_C(0xffffffffff)&~((UINT64_C(1)<<20)|(UINT64_C(1)<<24)|(UINT64_C(15)<<28));
        layout=(LqEspGpioLayout){0x3ff44000,0x3ff49000,0x88,0x530,40,2,UINT64_C(0xffffffffff),present,present&UINT64_C(0x3ffffffff)};
    }else if(model==LQ_ESP_IRQ_LX7){
        const uint64_t present=UINT64_C(0x1ffffffffffff)&~(UINT64_C(15)<<22);
        layout=(LqEspGpioLayout){0x60004000,0x60009000,0x74,0x554,49,1,UINT64_C(0x3fffffffffffff),present,present};
    }else return false;
    *out=layout;return true;
}
bool lq_esp_gpio_init(LqEspGpio *state,unsigned model)
{
    LqEspGpioLayout layout;if(!state || !lq_esp_gpio_layout(model,&layout))return false;
    LqEspGpio initial={0};initial.model=model;
    for(unsigned pin=0;pin<layout.pins;++pin)initial.out_matrix[pin]=256;
    *state=initial;return true;
}
uint32_t lq_esp_gpio_mux_address(unsigned model,unsigned pin)
{
    LqEspGpioLayout layout;if(!lq_esp_gpio_layout(model,&layout) || pin>=layout.pins || !(layout.present&(UINT64_C(1)<<pin)))return 0;
    static const uint8_t lx6[40]={0x44,0x88,0x40,0x84,0x48,0x6c,0x60,0x64,0x68,0x54,0x58,0x5c,0x34,0x38,0x30,0x3c,0x4c,0x50,0x70,0x74,0,0x7c,0x80,0x8c,0,0x24,0x28,0x2c,0,0,0,0,0x1c,0x20,0x14,0x18,4,8,12,16};
    return layout.mux_base+(model==LQ_ESP_IRQ_LX6?lx6[pin]:4*(pin+1));
}
LqEspGpioPad lq_esp_gpio_pad(const LqEspGpio *state,unsigned pin)
{
    LqEspGpioPad result={false,false,0};LqEspGpioLayout layout;
    if(!state || !lq_esp_gpio_layout(state->model,&layout) || pin>=layout.pins || !(layout.present&(UINT64_C(1)<<pin)))return result;
    const uint64_t bit=UINT64_C(1)<<pin;const uint32_t route=state->out_matrix[pin];
    result.pull=(state->mux[pin]>>8&1u)|((state->mux[pin]>>7&1u)<<1);
    if(state->model==LQ_ESP_IRQ_LX6 && pin>=34)result.pull=0;
    if(!(layout.output_capable&bit) || ((state->mux[pin]>>12)&7)!=layout.gpio_function || (route&511)!=256)return result;
    result.high=((state->output&bit)!=0)^((route&(1u<<9))!=0);
    // For the simple GPIO signal, output enable is the GPIO_ENABLE bit.
    // OEN inversion is after the software/peripheral enable selector.
    result.enabled=((state->enable&bit)!=0)^((route&(1u<<11))!=0);
    if((state->pin[pin]&4) && result.high)result.enabled=false;
    return result;
}
static uint64_t filtered(const LqEspGpio *state)
{
    LqEspGpioLayout layout;(void)lq_esp_gpio_layout(state->model,&layout);uint64_t enabled=0;
    for(unsigned pin=0;pin<layout.pins;++pin)if(state->mux[pin]&(1u<<9))enabled|=UINT64_C(1)<<pin;
    return state->raw&enabled&layout.present;
}
static void update(LqEspGpio *state)
{
    LqEspGpioLayout layout;(void)lq_esp_gpio_layout(state->model,&layout);const uint64_t next=filtered(state);
    for(unsigned pin=0;pin<layout.pins;++pin){
        const uint64_t bit=UINT64_C(1)<<pin;if(!(layout.present&bit))continue;
        const unsigned type=(state->pin[pin]>>7)&7;
        const bool old=(state->input&bit)!=0,high=(next&bit)!=0;
        if((type==1 && !old && high) || (type==2 && old && !high) || (type==3 && old!=high) ||
           (type==4 && !high) || (type==5 && high))state->status|=bit;
    }
    state->input=next;
}
bool lq_esp_gpio_sample(LqEspGpio *state,uint64_t pads)
{
    LqEspGpioLayout layout;if(!state || !lq_esp_gpio_layout(state->model,&layout))return false;
    state->raw=pads&layout.present;update(state);return true;
}
static uint64_t masked_status(const LqEspGpio *state,unsigned enable)
{
    LqEspGpioLayout layout;(void)lq_esp_gpio_layout(state->model,&layout);uint64_t mask=0;
    for(unsigned pin=0;pin<layout.pins;++pin)if((state->pin[pin]>>13)&enable)mask|=UINT64_C(1)<<pin;
    return state->status&mask&layout.present;
}
unsigned lq_esp_gpio_irqs(const LqEspGpio *state,unsigned cpu)
{
    LqEspGpioLayout layout;if(!state || cpu>1 || !lq_esp_gpio_layout(state->model,&layout))return 0;
    const unsigned shift=state->model==LQ_ESP_IRQ_LX6?(cpu?0:2):0;
    return (masked_status(state,1u<<shift)?1u:0u)|(masked_status(state,2u<<shift)?2u:0u);
}
typedef struct Register {unsigned kind,index,operation;} Register;
static bool decode(const LqEspGpio *state,uint32_t address,Register *reg)
{
    LqEspGpioLayout layout;if(!state || (address&3) || !lq_esp_gpio_layout(state->model,&layout))return false;
    for(unsigned pin=0;pin<layout.pins;++pin){const uint32_t mux=lq_esp_gpio_mux_address(state->model,pin);
        if(mux && mux==address){*reg=(Register){5,pin,0};return true;}}
    if(address<layout.base)return false;
    const uint32_t offset=address-layout.base;
    const unsigned starts[]={4,0x20,0x44};
    for(unsigned kind=0;kind<3;++kind)if(offset>=starts[kind] && offset<starts[kind]+24){
        const unsigned word=(offset-starts[kind])/4;*reg=(Register){kind+1,word/3,word%3};return true;
    }
    if(offset==0x3c || offset==0x40){*reg=(Register){4,(offset-0x3c)/4,0};return true;}
    if(offset>=layout.pin_offset && offset<layout.pin_offset+4*layout.pins){
        const unsigned pin=(offset-layout.pin_offset)/4;if(!(layout.present&(UINT64_C(1)<<pin)))return false;
        *reg=(Register){6,pin,0};return true;
    }
    if(offset>=layout.out_matrix_offset && offset<layout.out_matrix_offset+4*layout.pins){
        const unsigned pin=(offset-layout.out_matrix_offset)/4;if(!(layout.present&(UINT64_C(1)<<pin)))return false;
        *reg=(Register){7,pin,0};return true;
    }
    const unsigned start=state->model==LQ_ESP_IRQ_LX6?0x60:0x5c;
    const unsigned count=state->model==LQ_ESP_IRQ_LX6?5:3;
    if(offset>=start && offset<start+8*count){const unsigned word=(offset-start)/4;*reg=(Register){8,word/count,word%count};return true;}
    return false;
}
bool lq_esp_gpio_read(const LqEspGpio *state,uint32_t address,uint32_t *value)
{
    Register reg;if(!value || !decode(state,address,&reg))return false;
    if(reg.kind<=4){
        const uint64_t data=reg.kind==1?state->output:reg.kind==2?state->enable:reg.kind==3?state->status:state->input;
        *value=reg.operation?0:(uint32_t)(data>>(32*reg.index));
    }else if(reg.kind==5)*value=state->mux[reg.index];
    else if(reg.kind==6)*value=state->pin[reg.index];
    else if(reg.kind==7)*value=state->out_matrix[reg.index];
    else *value=(uint32_t)(masked_status(state,1u<<reg.operation)>>(32*reg.index));
    return true;
}
bool lq_esp_gpio_write(LqEspGpio *state,uint32_t address,uint32_t value)
{
    Register reg;if(!decode(state,address,&reg))return false;
    LqEspGpioLayout layout;(void)lq_esp_gpio_layout(state->model,&layout);
    if(reg.kind<=3){
        uint64_t *target=reg.kind==1?&state->output:reg.kind==2?&state->enable:&state->status;
        const unsigned shift=32*reg.index;const uint64_t mask=UINT64_C(0xffffffff)<<shift,bits=((uint64_t)value<<shift)&layout.latch_mask;
        if(!reg.operation)*target=(*target&~mask)|bits;else if(reg.operation==1)*target|=bits;else *target&=~bits;
    }else if(reg.kind==5){
        // Normal-run digital fields only. Sleep/hold/RTC configuration has
        // a separate contract and cannot silently succeed through this IP.
        if(value&(state->model==LQ_ESP_IRQ_LX7?0x807fu:0x7fu))return false;
        state->mux[reg.index]=value&0x7f80;
    }else if(reg.kind==6){
        const uint32_t mask=(state->model==LQ_ESP_IRQ_LX6?0xfu:3u)<<13;
        if((value&((0x1fu<<13)|0x1c7fu))&~(mask|4u))return false;
        if(((value>>7)&7)>5)return false;
        state->pin[reg.index]=value&(mask|0x380u|4u);
    }else if(reg.kind==7){
        if((value&511)!=256)return false;
        state->out_matrix[reg.index]=value&0xfff;
    }
    // Writes to input/CPU filtered status are ignored, as read-only registers.
    update(state);return true;
}
