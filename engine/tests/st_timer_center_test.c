/* Independent single-kernel-tick reference for center-aligned TIM2..5.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_timer.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){if(failures<12)fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
static void wr(LqStTimer *t,unsigned reg,unsigned value,uint64_t at){CHECK(lq_st_timer_write(t,reg,value,at));}
static void begin(LqStTimer *t,unsigned cms,unsigned arr,unsigned psc,unsigned cc,unsigned ch,unsigned output,bool down){
    CHECK(lq_st_timer_init(t,ch&1?16:32,0,1000000,1));CHECK(lq_st_timer_clock(t,0,1000000,1,true,false));
    wr(t,40,psc,0);wr(t,44,arr,0);wr(t,52+4*ch,cc,0);wr(t,24+4*(ch/2),output<<(4+8*(ch%2)),0);
    wr(t,20,1,0);if(down)wr(t,0,16,0);wr(t,0,(cms<<5)|(down?16:0),0);
    if(down)wr(t,36,arr,0);
    wr(t,32,1u<<(4*ch),0);wr(t,12,1|(2u<<ch),0);wr(t,16,0,0);
    wr(t,0,(cms<<5)|(down?16:0)|1,0);
}
int main(void){
    LqStTimer t;
    /* Enumerate counter ticks rather than the implementation's turn/period
     * batching. All channels, CMS directions, PSC ratios and OC behaviors. */
    for(unsigned cms=1;cms<=3;++cms)for(unsigned arr=1;arr<=7;++arr)for(unsigned psc=0;psc<3;++psc)
    for(unsigned cc=0;cc<=arr+1;++cc)for(unsigned ch=0;ch<4;++ch)for(unsigned output=0;output<8;++output)for(unsigned initial=0;initial<2;++initial){
        begin(&t,cms,arr,psc,cc,ch,output,initial!=0);unsigned cnt=initial?arr:0,sub=0;bool down=initial!=0,ref=false;
        for(unsigned cycle=1;cycle<=arr*6*(psc+1)+2;++cycle){
            unsigned flags=0;
            if(++sub==psc+1){sub=0;
                if(down){--cnt;if(!cnt){down=false;flags|=1;}}
                else {++cnt;if(cnt==arr){down=true;flags|=1;}}
                if(cnt==cc){
                    if(cms==3 || (cms==1)==down)flags|=2u<<ch;
                    if(output==1)ref=true;else if(output==2)ref=false;else if(output==3)ref=!ref;
                }else if(cnt==arr && cc>arr)flags|=2u<<ch;
            }
            if(output==4 || output==5)ref=output==5;
            if(output>=6){ref=down?cnt<=cc:cnt<cc;if(output==7)ref=!ref;}
            CHECK(lq_st_timer_advance(&t,(uint64_t)cycle*1000));
            CHECK(t.cnt==cnt && ((t.cr1&16)!=0)==down && t.psc_count==sub);
            CHECK((t.sr&(1|(2u<<ch)))==flags);CHECK(lq_st_timer_output(&t,ch).high==ref);
            wr(&t,16,0,(uint64_t)cycle*1000);
        }
    }
    /* Lazy and finely observed execution must agree, including OC toggle
     * parity and flags. Large silent gaps must not loop over PWM periods. */
    for(unsigned cms=1;cms<=3;++cms)for(unsigned output=0;output<8;++output)for(unsigned cc=0;cc<=5;++cc){
        begin(&t,cms,4,2,cc,0,output,false);LqStTimer fine=t;
        for(unsigned cycle=1;cycle<=997;++cycle)CHECK(lq_st_timer_advance(&fine,(uint64_t)cycle*1000));
        CHECK(lq_st_timer_advance(&t,997000));CHECK(memcmp(&t,&fine,sizeof(t))==0);
        CHECK(lq_st_timer_advance(&t,UINT64_C(1000000000000000)));
        const uint64_t ticks=UINT64_C(1000000000000)/3,phase=ticks%8;
        CHECK(t.cnt==(phase<=4?phase:8-phase));CHECK(((t.cr1&16)!=0)==(phase>=4));
    }
    /* Both turn points load shadows. UDIS suppresses updates but not the
     * triangle; OPM stops on the first enabled update, retaining its endpoint. */
    begin(&t,3,4,1,2,0,6,false);wr(&t,0,0xeb,0);wr(&t,44,7,0);wr(&t,40,3,0);wr(&t,52,3,0);
    CHECK(lq_st_timer_advance(&t,8000));CHECK(t.cnt==4 && (t.cr1&16) && (t.cr1&1) && !(t.sr&1) && t.active_arr==4);
    wr(&t,0,0xe9,8000);CHECK(lq_st_timer_advance(&t,16000));CHECK(t.cnt==0 && !(t.cr1&17) && (t.sr&1));
    CHECK(t.active_arr==7 && t.active_psc==3 && t.active_ccr[0]==3);
    /* Loading a longer ARR at the upper turn must not teleport CNT to the
     * new ARR. The shortened first descent is followed by full new periods. */
    {const LqStTimer saved=t;
    begin(&t,3,4,1,2,0,6,false);wr(&t,0,0xe1,0);wr(&t,24,0x68,0);
    wr(&t,44,7,1000);wr(&t,40,3,1000);wr(&t,52,7,1000);LqStTimer shadowFine=t;
    CHECK(lq_st_timer_advance(&t,8000));CHECK(t.cnt==4 && (t.cr1&16) && t.active_arr==7 && t.active_psc==3 && t.active_ccr[0]==7);
    CHECK(lq_st_timer_advance(&t,24000));CHECK(t.cnt==0 && !(t.cr1&16));
    CHECK(lq_st_timer_advance(&t,80000));CHECK(t.cnt==0 && !(t.cr1&16));
    for(unsigned ns=2000;ns<=80000;ns+=1000)CHECK(lq_st_timer_advance(&shadowFine,ns));
    CHECK(memcmp(&t,&shadowFine,sizeof(t))==0);t=saved;}
    wr(&t,16,0,16000);wr(&t,0,0x64,16000);wr(&t,20,1,16000);CHECK(!t.cnt && !(t.cr1&16) && !(t.sr&1));
    /* DIR is hardware-owned in CMS; endpoint CNT writes select direction
     * without setting UIF. CCxG bypasses the CMS compare-IRQ direction gate. */
    wr(&t,36,7,16000);CHECK(t.cr1&16);wr(&t,0,0x60,16000);CHECK(t.cr1&16);
    wr(&t,36,0,16000);CHECK(!(t.cr1&16));wr(&t,0,0x20,16000);wr(&t,20,2,16000);CHECK(t.sr&2);
    begin(&t,1,4,0,3,0,0,false);CHECK(lq_st_timer_advance(&t,1500));
    CHECK(lq_st_timer_clock(&t,1500,2000000,1,true,false));uint64_t at=0;CHECK(lq_st_timer_deadline(&t,&at) && at==2250);
    CHECK(lq_st_timer_advance(&t,2250) && t.cnt==3 && !(t.sr&2));CHECK(lq_st_timer_advance(&t,2750) && t.cnt==4 && (t.cr1&16) && (t.sr&1));
    /* Input capture is independent of output CMS filtering. */
    for(unsigned cms=1;cms<=3;++cms){begin(&t,cms,4,0,0,0,0,false);wr(&t,32,0,0);wr(&t,24,1,0);wr(&t,32,1,0);
        CHECK(lq_st_timer_inputs(&t,1,0,0));CHECK(lq_st_timer_inputs(&t,1,1,1));CHECK(lq_st_timer_advance(&t,1000));CHECK(t.ccr[0]==1 && (t.sr&2));
        uint32_t captured=0;CHECK(lq_st_timer_read(&t,52,1000,&captured));CHECK(lq_st_timer_inputs(&t,1,0,1001));
        CHECK(lq_st_timer_advance(&t,4000));CHECK(lq_st_timer_inputs(&t,1,1,4001));CHECK(lq_st_timer_advance(&t,5000));CHECK(t.ccr[0]==3 && (t.sr&2));}
    CHECK(lq_st_timer_init(&t,32,0,1000000,1));CHECK(lq_st_timer_clock(&t,0,1000000,1,true,false));wr(&t,0,1,0);
    const LqStTimer before=t;CHECK(!lq_st_timer_write(&t,0,0x21,0));CHECK(memcmp(&t,&before,sizeof(t))==0);
    printf("STM32 center: checks=%u failures=%u cms=3 channels=4 oc=8 endpoints=1 lazy=batched retime=1 capture=independent\n",checks,failures);
    return failures?1:0;
}
