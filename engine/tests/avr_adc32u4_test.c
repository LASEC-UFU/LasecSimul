/* Independent ATmega32U4 channel, reference, latch and conversion oracles.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "adc.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
#define W(a,v,c) CHECK(!lq_avr_adc_write(&s,a,(uint8_t)(v),c))
#define R(a,c,w) CHECK(!lq_avr_adc_read(&s,a,c,&value) && value==(w))
static unsigned mux(unsigned ch){return ch<8?ch:ch+24;}
int main(void){
    const unsigned channels[]={0,1,4,5,6,7,8,9,10,11,12,13},refs[]={5000000,2560000};unsigned cases=0,thresholds=0;
    for(unsigned p=0;p<8;++p)for(unsigned ref=0;ref<2;++ref)for(unsigned k=0;k<12;++k)for(unsigned code=0;code<=1023;++code){
        LqAvrAdc s;uint32_t uv[14]={0};uint8_t value=99;const unsigned ch=channels[k],m=mux(ch),div=1u<<(p?p:1);
        CHECK(!lq_avr_adc_init(&s,"atmega32u4"));W(0x7b,m&32,0);W(0x7c,(ref?0xc0:0x40)|(m&31),0);
        W(0x7a,0xc8|p,7);uint64_t due=0;CHECK(!lq_avr_adc_deadline(&s,&due) && due==7+div/2);
        const uint64_t sample=7+14*div,finish=7+51*(div/2);
        uv[ch]=(uint32_t)(((uint64_t)code*refs[ref]+1022)/1023);
        CHECK(!lq_avr_adc_advance(&s,sample-1) && !s.result);
        CHECK(!lq_avr_adc_channels_at(&s,uv,14,sample) && s.held==code && !s.result);
        memset(uv,0,sizeof(uv));CHECK(!lq_avr_adc_channels_at(&s,uv,14,sample+1));
        CHECK(!lq_avr_adc_advance(&s,finish-1) && !(s.control&16));
        CHECK(!lq_avr_adc_advance(&s,finish) && s.result==code && (s.control&0x58)==0x18);
        uint64_t levels=0;CHECK(!lq_avr_adc_irqs(&s,&levels) && levels==(UINT64_C(1)<<28));
        R(0x78,finish,code&255);R(0x79,finish,code>>8);CHECK(!s.locked);
        CHECK(!lq_avr_adc_accept_irq(&s,28,finish));CHECK(!lq_avr_adc_irqs(&s,&levels) && !levels);++cases;
    }
    for(unsigned ref=0;ref<2;++ref)for(unsigned code=1;code<=1023;++code)for(unsigned side=0;side<2;++side){
        LqAvrAdc s;uint32_t uv[14]={0};CHECK(!lq_avr_adc_init(&s,"atmega32u4"));
        uv[13]=(uint32_t)(((uint64_t)code*refs[ref]+1022)/1023)-(side?0:1);
        CHECK(!lq_avr_adc_channels_at(&s,uv,14,0));W(0x7b,32,0);W(0x7c,(ref?0xc0:0x40)|5,0);W(0x7a,0xc0,0);
        CHECK(!lq_avr_adc_advance(&s,51) && s.result==code-(side?0:1));++thresholds;
    }
    LqAvrAdc s;uint32_t uv[14]={0};uint8_t value=99;CHECK(!lq_avr_adc_init(&s,"atmega32u4"));
    uv[0]=5000000;uv[13]=1280000;CHECK(!lq_avr_adc_channels_at(&s,uv,14,0));W(0x7c,0x40,0);W(0x7a,0xc3,7);
    W(0x7b,32,10);W(0x7c,0xc5,10);CHECK(!lq_avr_adc_advance(&s,12) && s.selected==0xc5 && s.selected_b==32);
    W(0x7b,0,12);W(0x7c,0x40,12);CHECK(!lq_avr_adc_advance(&s,212) && s.result==511);
    R(0x78,212,255);W(0x7c,0x41,212);W(0x7a,0xd3,212);CHECK(!lq_avr_adc_advance(&s,324) && s.result==511);
    R(0x79,324,1);CHECK(!s.locked);W(0x7a,0xd3,324);CHECK(!lq_avr_adc_advance(&s,436) && !s.result);
    W(0x7e,255,436);R(0x7e,436,0xf3);W(0x7d,255,436);R(0x7d,436,0x3f);
    /* Intermediate mux combinations may be configured while idle. They do
     * not acquire a fictitious conversion implementation. */
    W(0x7b,32,436);W(0x7c,0xc7,436);LqAvrAdc before=s;
    CHECK(lq_avr_adc_write(&s,0x7a,0xc3,436)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));
    for(unsigned v=1;v<256;v<<=1)if(v!=32){CHECK(lq_avr_adc_write(&s,0x7b,(uint8_t)v,999)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));}
    CHECK(lq_avr_adc_channels_at(&s,uv,6,999)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_adc_inputs_at(&s,uv,999)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_adc_accept_irq(&s,20,999)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));
    for(unsigned flag=0;flag<2;++flag)for(unsigned mask=0;mask<2;++mask)for(unsigned clear=0;clear<2;++clear){
        CHECK(!lq_avr_adc_init(&s,"atmega32u4"));s.control=(uint8_t)(128|(flag?16:0)|(mask?8:0));
        W(0x7a,128|(mask?8:0)|(clear?16:0),0);CHECK(!!(s.control&16)==(flag && !clear));
        uint64_t levels=0;CHECK(!lq_avr_adc_irqs(&s,&levels) && levels==((flag && mask && !clear)?UINT64_C(1)<<28:0));
    }
    for(unsigned ref=0;ref<2;++ref)for(unsigned ground=0;ground<2;++ground){
        CHECK(!lq_avr_adc_init(&s,"atmega32u4"));W(0x7c,(ref?0xc0:0x40)|(ground?31:30),0);W(0x7a,0xc0,0);
        CHECK(!lq_avr_adc_advance(&s,51) && s.result==(ground?0:ref?439:225));
    }
    unsigned partitions=0;uv[13]=2560000;
    for(unsigned p=0;p<8;++p)for(unsigned locked=0;locked<2;++locked){
        CHECK(!lq_avr_adc_init(&s,"atmega32u4"));CHECK(!lq_avr_adc_channels_at(&s,uv,14,0));W(0x7b,32,0);W(0x7c,0xc5,0);W(0x7a,0xe8|p,7);
        const unsigned div=1u<<(p?p:1);uint64_t finish=7+51*(div/2);CHECK(!lq_avr_adc_advance(&s,finish) && s.result==1023);
        if(locked){R(0x78,finish,255);}uv[13]=0;CHECK(!lq_avr_adc_channels_at(&s,uv,14,finish+1));LqAvrAdc split=s;
        CHECK(!lq_avr_adc_advance(&s,UINT64_MAX-1));for(uint64_t t=finish+2;t<finish+2000;++t)CHECK(!lq_avr_adc_advance(&split,t));
        CHECK(!lq_avr_adc_advance(&split,UINT64_MAX-1) && !memcmp(&s,&split,sizeof(s)) && s.result==(locked?1023:0));uv[13]=2560000;++partitions;
    }
    printf("AVR ADC32U4: codeCases=%u thresholds=%u channels=12 divisors=8 references=2 mux5=latched IRQ=28 DIDR=0+2 partitions=%u quantizer=1023 failures=atomic\n",cases,thresholds,partitions);return 0;
}
