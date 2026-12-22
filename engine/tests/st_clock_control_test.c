/* FLASH/VOS guards at exact rational frequency boundaries.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/st_clock_control.h"
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){++failures;if(failures<8)fprintf(stderr,"line %d: %s\n",__LINE__,#x);}}while(0)
int main(void){
    const LqStClockControlConfig c={30000000,84000000,60000000};
    LqStClockControl s,saved;uint32_t value=123;
    for(unsigned scale=1;scale<=2;++scale)for(unsigned latency=0;latency<8;++latency)for(unsigned hz=1;hz<=100;++hz){
        CHECK(lq_st_clock_control_init(&s,c));
        CHECK(lq_st_clock_control_clock(&s,16000000,1,true,false,false));
        CHECK(lq_st_clock_control_write(&s,true,0,scale<<14));
        CHECK(lq_st_clock_control_write(&s,false,0,0x700|latency));saved=s;
        const bool valid=hz<=(scale==2?84u:60u) && hz<=30*(latency+1);
        CHECK(lq_st_clock_control_clock(&s,1000000ULL*hz,1,true,false,true)==valid);
        if(!valid)CHECK(!memcmp(&s,&saved,sizeof(s)));
    }
    CHECK(lq_st_clock_control_init(&s,c));CHECK(lq_st_clock_control_read(&s,true,0,&value) && !value);
    CHECK(lq_st_clock_control_write(&s,true,0,0) && s.pwr_cr==0x8000);
    CHECK(!lq_st_clock_control_read(&s,true,4,&value) && !lq_st_clock_control_write(&s,false,4,0));
    CHECK(lq_st_clock_control_write(&s,false,0,0x702));saved=s;
    CHECK(!lq_st_clock_control_clock(&s,84000000,1,true,false,false) && !memcmp(&s,&saved,sizeof(s)));
    CHECK(lq_st_clock_control_clock(&s,168000000,2,true,false,true));saved=s;
    CHECK(!lq_st_clock_control_clock(&s,168000001,2,true,false,true) && !memcmp(&s,&saved,sizeof(s)));
    CHECK(!lq_st_clock_control_write(&s,false,0,0x701) && !memcmp(&s,&saved,sizeof(s)));
    CHECK(!lq_st_clock_control_write(&s,true,0,0x4000) && !memcmp(&s,&saved,sizeof(s)));
    CHECK(lq_st_clock_control_write(&s,true,0,0x8000));
    CHECK(lq_st_clock_control_clock(&s,16000000,1,true,false,false));
    CHECK(lq_st_clock_control_write(&s,true,0,0x4000));
    CHECK(lq_st_clock_control_clock(&s,60000000,1,true,false,true));saved=s;
    CHECK(!lq_st_clock_control_clock(&s,60000001,1,true,false,true) && !memcmp(&s,&saved,sizeof(s)));
    CHECK(lq_st_clock_control_clock(&s,16000000,1,true,true,false) && s.pwr_cr==0x8000);
    CHECK(lq_st_clock_control_read(&s,true,0,&value) && !value);
    CHECK(lq_st_clock_control_clock(&s,16000000,1,true,false,false));
    CHECK(lq_st_clock_control_read(&s,true,0,&value) && value==0x8000);
    for(unsigned bits=0;bits<32;++bits){CHECK(lq_st_clock_control_init(&s,c));saved=s;
        const unsigned v=1u<<bits;const bool valid=(v&~0x1f07u)==0;
        CHECK(lq_st_clock_control_write(&s,false,0,v)==valid);
        if(!valid)CHECK(!memcmp(&s,&saved,sizeof(s)));
    }
    CHECK(lq_st_clock_control_init(&s,c));saved=s;
    CHECK(!lq_st_clock_control_write(&s,false,0,0xa00) && !memcmp(&s,&saved,sizeof(s)));
    CHECK(!lq_st_clock_control_write(&s,false,0,0x1400) && !memcmp(&s,&saved,sizeof(s)));
    const LqStClockControlConfig f411={30000000,84000000,64000000,100000000};
    for(unsigned scale=1;scale<=3;++scale)for(unsigned latency=0;latency<8;++latency)for(unsigned hz=1;hz<=101;++hz){
        CHECK(lq_st_clock_control_init(&s,f411));CHECK(lq_st_clock_control_clock(&s,16000000,1,true,false,false));
        CHECK(lq_st_clock_control_write(&s,true,0,scale<<14));CHECK(lq_st_clock_control_write(&s,false,0,0x700|latency));saved=s;
        const bool valid=hz<=(scale==1?64u:scale==2?84u:100u) && hz<=30*(latency+1);
        CHECK(lq_st_clock_control_clock(&s,1000000ULL*hz,1,true,false,true)==valid);
        if(!valid)CHECK(!memcmp(&s,&saved,sizeof(s)));
    }
    CHECK(lq_st_clock_control_init(&s,c));saved=s;
    CHECK(!lq_st_clock_control_write(&s,true,0,0xc000) || s.pwr_cr==saved.pwr_cr);
    CHECK(lq_st_clock_control_clock(&s,16000000,1,true,false,false));saved=s;
    CHECK(!lq_st_clock_control_write(&s,true,0,0xc000) && !memcmp(&s,&saved,sizeof(s)));
    printf("FLASH/PWR clock controls: checks=%u failures=%u rational=exact gates=selected guard=atomic F411scale1=100MHz\n",checks,failures);
    return failures?1:0;
}
