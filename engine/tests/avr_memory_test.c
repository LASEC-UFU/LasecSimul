/* Harvard/data access experiment. SPDX-License-Identifier: GPL-3.0-or-later */
#include "prototype.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static uint8_t flash[32768],ram[2560],saved[2560];
static void put(unsigned pc,unsigned op){flash[pc*2]=(uint8_t)op;flash[pc*2+1]=(uint8_t)(op>>8);}
int main(void){
    unsigned accesses=0,loads=0;
    for(unsigned profile=0;profile<2;++profile)for(unsigned store=0;store<2;++store)for(unsigned address=0;address<65536;++address){
        const size_t length=profile?2560:2048;for(unsigned i=0;i<sizeof(ram);++i)ram[i]=(uint8_t)(i*13+7);
        memcpy(saved,ram,sizeof(ram));LqAvrPrototype s={0};s.sram=ram;s.sram_size=length;s.sreg=0xa5;
        for(unsigned i=0;i<32;++i)s.r[i]=(uint8_t)(i+1);
        put(0,(store?0x9200:0x9000)|(17<<4));put(1,address);
        const LqAvrPrototype before=s;unsigned used=99;
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),1,&used)==-EAGAIN && !memcmp(&s,&before,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)) && used==99);
        const int status=lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used);
        const int valid=address<32 || (address>=0x5d && address<=0x5f) || (address>=256 && address-256<length);
        if(!valid){CHECK(status==(address<256?-ENOTSUP:-ERANGE) && !memcmp(&s,&before,sizeof(s)) && !memcmp(ram,saved,sizeof(ram)) && used==99);}
        else {CHECK(!status && s.pc==2 && s.cycles==2 && used==2);
            if(store){if(address<32)CHECK(s.r[address]==18);else if(address==0x5f)CHECK(s.sreg==18);else if(address<256)CHECK(s.sp==(address==0x5d?18:4608));else CHECK(ram[address-256]==18);}
            else {const uint8_t value=address<32?before.r[address]:address==0x5f?before.sreg:address<256?0:saved[address-256];CHECK(s.r[17]==value && !memcmp(ram,saved,sizeof(ram)));}}
        ++accesses;
    }
    for(unsigned i=0;i<sizeof(flash);++i)flash[i]=(uint8_t)(i*17+3);
    for(unsigned mode=0;mode<3;++mode)for(unsigned z=0;z<32768;++z){
        LqAvrPrototype s={0};s.r[30]=(uint8_t)z;s.r[31]=(uint8_t)(z>>8);s.sreg=0xdb;
        put(0,mode==0?0x95c8:(mode==1?0x9004:0x9005)|(19<<4));
        const uint8_t expected=flash[z];unsigned used=77;const LqAvrPrototype before=s;
        CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used)==-EAGAIN && used==77 && !memcmp(&s,&before,sizeof(s)));
        CHECK(!lq_avr_prototype_step(&s,flash,sizeof(flash),3,&used) && s.r[mode?19:0]==expected && s.pc==1 && s.cycles==3 && used==3 && s.sreg==0xdb);
        CHECK((s.r[30]|((unsigned)s.r[31]<<8))==z+(mode==2?1u:0u));++loads;
    }
    LqAvrPrototype s={0};s.sram=ram;s.sram_size=sizeof(ram);s.r[30]=0;s.r[31]=128;
    put(0,0x9004);LqAvrPrototype before=s;unsigned used=77;
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),3,&used)==-ERANGE && !memcmp(&s,&before,sizeof(s)) && used==77);
    s.r[31]=0;put(0,0x91e5);before=s;CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),3,&used)==-ENOTSUP && !memcmp(&s,&before,sizeof(s)));
    s.sram=flash;s.sram_size=10;put(0,0x9200);put(1,256);before=s;
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used)==-EINVAL && !memcmp(&s,&before,sizeof(s)));
    s.sram=ram;s.sram_size=sizeof(ram);s.pc=16383;put(s.pc,0x9000);before=s;
    CHECK(lq_avr_prototype_step(&s,flash,sizeof(flash),2,&used)==-ERANGE && !memcmp(&s,&before,sizeof(s)));
    printf("AVR memory: dataAddresses=%u flashByteLoads=%u spaces=separate aliases=registerSreg shortBudget=atomic io=refused\n",accesses,loads);return 0;
}
