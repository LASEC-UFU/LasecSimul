/* Nominal conversion, sample/completion deadlines, data lock and IRQ oracles.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "adc.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
#define W(a,v,c) CHECK(!lq_avr_adc_write(&s,a,(uint8_t)(v),c))
#define R(a,c,w) CHECK(!lq_avr_adc_read(&s,a,c,&value) && value==(w))
static uint64_t edge(uint64_t enable,uint64_t request,unsigned div){
    const uint64_t first=enable+div/2;return request<first?first:first+((request-first)/div+1)*div;
}
int main(void){
    const unsigned divs[]={2,2,4,8,16,32,64,128},refs[]={5000000,1100000};unsigned codes=0,normal=0,partitions=0;
    for(unsigned p=0;p<8;++p)for(unsigned ref=0;ref<2;++ref)for(unsigned ch=0;ch<6;++ch)for(unsigned code=0;code<1024;++code){
        LqAvrAdc s;CHECK(!lq_avr_adc_init(&s,"atmega328p"));uint32_t uv[6]={0};
        const uint64_t sample=7+14*divs[p],finish=7+51*(divs[p]/2);
        W(0x7c,(ref?0xc0:0x40)|ch,0);W(0x7a,0xc8|p,7);uint64_t due=0;
        CHECK(!lq_avr_adc_deadline(&s,&due) && due==7+divs[p]/2);
        CHECK(!lq_avr_adc_advance(&s,sample-1) && !s.result && !(s.control&16));
        uv[ch]=(uint32_t)(((uint64_t)code*refs[ref]+refs[ref]/2)/1024);
        CHECK(!lq_avr_adc_inputs_at(&s,uv,sample) && s.held==code && !s.result);
        uv[ch]=0;CHECK(!lq_avr_adc_inputs_at(&s,uv,sample+1));
        CHECK(!lq_avr_adc_advance(&s,finish-1) && !(s.control&16));CHECK(!lq_avr_adc_advance(&s,finish) && s.result==code && (s.control&0x58)==0x18);
        uint64_t levels=0;CHECK(!lq_avr_adc_irqs(&s,&levels) && levels==(UINT64_C(1)<<20));
        uint8_t value=99;R(0x78,finish,code&255);R(0x79,finish,code>>8);CHECK(!s.locked);++codes;
        if(code%127==0){
            uint64_t request=finish+3,start=edge(7,request,divs[p]);W(0x7a,0xd8|p,request);
            CHECK(!lq_avr_adc_deadline(&s,&due) && due==start);
            CHECK(!lq_avr_adc_advance(&s,start+3*(divs[p]/2)) && !s.held);
            CHECK(!lq_avr_adc_advance(&s,start+13*divs[p]-1) && !(s.control&16));
            CHECK(!lq_avr_adc_advance(&s,start+13*divs[p]) && (s.control&16));++normal;
        }
    }
    /* Exact integer-uV thresholds on either side, not just bin midpoints. */
    for(unsigned ref=0;ref<2;++ref)for(unsigned code=1;code<=1024;++code)for(unsigned side=0;side<2;++side){
        LqAvrAdc s;CHECK(!lq_avr_adc_init(&s,"atmega328p"));uint32_t uv[6]={0};
        uv[0]=(uint32_t)(((uint64_t)code*refs[ref]+1023)/1024)-(side?0:1);CHECK(!lq_avr_adc_inputs_at(&s,uv,0));
        W(0x7c,ref?0xc0:0x40,0);W(0x7a,0xc0,0);CHECK(!lq_avr_adc_advance(&s,52));
        unsigned expected=code-(side?0:1);if(expected>1023)expected=1023;CHECK(s.result==expected);
    }
    LqAvrAdc s;uint32_t uv[6]={1665039,3330078,5000000,0,0,0};uint8_t value=99;
    CHECK(!lq_avr_adc_init(&s,"atmega328p"));CHECK(!lq_avr_adc_inputs_at(&s,uv,0));W(0x7c,0x40,0);W(0x7a,0xc8,0);
    CHECK(!lq_avr_adc_advance(&s,52) && s.result==340);R(0x78,52,84);CHECK(s.locked);W(0x7c,0x41,52);W(0x7a,0xd8,52);
    CHECK(!lq_avr_adc_advance(&s,80) && s.result==340 && (s.control&16));R(0x79,80,1);CHECK(!s.locked && s.result==340);
    W(0x7a,0xd8,80);CHECK(!lq_avr_adc_advance(&s,108) && s.result==681);W(0x7c,0x61,108);R(0x79,108,170);R(0x78,108,64);R(0x79,108,170);
    W(0x7e,255,108);R(0x7e,108,63);W(0x78,0,108);CHECK(s.result==681);
    /* Selection is latched on the start edge, not on ADSC or completion. */
    CHECK(!lq_avr_adc_init(&s,"atmega328p"));CHECK(!lq_avr_adc_inputs_at(&s,uv,0));W(0x7c,0x40,0);W(0x7a,0xc3,7);
    W(0x7c,0x41,10);CHECK(!lq_avr_adc_advance(&s,12) && s.selected==0x41);W(0x7c,0x42,12);
    CHECK(!lq_avr_adc_advance(&s,211) && s.result==681);W(0x7a,0xd3,216);CHECK(!lq_avr_adc_advance(&s,323) && s.result==1023);
    /* W1C and enable are independent of a sticky conversion flag. */
    for(unsigned flag=0;flag<2;++flag)for(unsigned mask=0;mask<2;++mask)for(unsigned clear=0;clear<2;++clear){
        CHECK(!lq_avr_adc_init(&s,"atmega328p"));s.control=(uint8_t)(128|(flag?16:0)|(mask?8:0));
        W(0x7a,128|(mask?8:0)|(clear?16:0),0);CHECK(!!(s.control&16)==(flag && !clear));
        uint64_t levels=0;CHECK(!lq_avr_adc_irqs(&s,&levels) && levels==((flag && mask && !clear)?UINT64_C(1)<<20:0));
        CHECK(!lq_avr_adc_accept_irq(&s,20,0) && !(s.control&16));
    }
    for(unsigned ref=0;ref<2;++ref)for(unsigned ground=0;ground<2;++ground){
        CHECK(!lq_avr_adc_init(&s,"atmega328p"));W(0x7c,(ref?0xc0:0x40)|(ground?15:14),0);W(0x7a,0xc0,0);
        CHECK(!lq_avr_adc_advance(&s,51) && s.result==(ground?0:ref?1023:225));
    }
    CHECK(!lq_avr_adc_init(&s,"atmega328p"));CHECK(!lq_avr_adc_inputs_at(&s,uv,0));W(0x7c,0x40,0);W(0x7a,0xc8,0);
    W(0x7a,0xc9,0);CHECK(!lq_avr_adc_advance(&s,51) && s.result==340 && (s.control&7)==1);
    /* Free-running ignores sticky ADIF, preserves locked data and skips
     * arbitrarily many constant-input periods without iterating over them. */
    for(unsigned p=0;p<8;++p)for(unsigned locked=0;locked<2;++locked){
        CHECK(!lq_avr_adc_init(&s,"atmega328p"));CHECK(!lq_avr_adc_inputs_at(&s,uv,0));W(0x7c,0x40,0);W(0x7a,0xe8|p,7);
        uint64_t finish=7+51*(divs[p]/2);CHECK(!lq_avr_adc_advance(&s,finish));if(locked){R(0x78,finish,84);}
        uv[0]=5000000;CHECK(!lq_avr_adc_inputs_at(&s,uv,finish+1));LqAvrAdc split=s;
        CHECK(!lq_avr_adc_advance(&s,UINT64_MAX-1));
        for(uint64_t n=finish+2;n<finish+2000;++n)CHECK(!lq_avr_adc_advance(&split,n));
        CHECK(!lq_avr_adc_advance(&split,UINT64_MAX-1) && !memcmp(&s,&split,sizeof(s)));
        CHECK(s.result==(locked?340:1023) && (s.control&0x58)==0x58);++partitions;uv[0]=1665039;
    }
    CHECK(!lq_avr_adc_init(&s,"atmega328p"));W(0x7c,0x40,0);W(0x7a,0xc7,7);const LqAvrAdc before=s;value=99;
    CHECK(lq_avr_adc_write(&s,0x7a,0xc6,9)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_adc_write(&s,0x7b,1,9)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_adc_write(&s,0x7b,64,9)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_adc_write(&s,0x7c,0x46,9)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_adc_read(&s,0x7d,9,&value)==-ENOTSUP && value==99 && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_adc_read(&s,0x7a,6,&value)==-ERANGE && value==99 && !memcmp(&s,&before,sizeof(s)));
    CHECK(lq_avr_adc_accept_irq(&s,1,9999)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));
    W(0x7a,0,9);CHECK(!s.stage && s.cold && !s.phase && !(s.control&64));
    CHECK(lq_avr_adc_init(&s,"atmega2560")==-ENOTSUP);W(0x7c,0x40,9);
    const LqAvrAdc last=s;CHECK(lq_avr_adc_write(&s,0x7a,0xc7,UINT64_MAX-2)==-ERANGE && !memcmp(&s,&last,sizeof(s)));
    printf("AVR ADC: codeCases=%u normalTimingCases=%u thresholds=4096 domainPartitions=%u internalCases=4 equivalentDivisorCases=1 sample=separate ADCL=locks ADCH=unlocks mux=startEdge IRQ=20 freeRun=bounded failures=atomic\n",codes,normal,partitions);
    return 0;
}
