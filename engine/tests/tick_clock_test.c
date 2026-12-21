/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/tick_clock.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
static unsigned checks,failures;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"%d: %s\n",__LINE__,#x);++failures;}}while(0)
int main(int argc,char **argv){
    LqTickClock c;uint64_t elapsed=99,at=99;
    CHECK(lq_tick_clock_init(&c,0,16000000,1));CHECK(lq_tick_clock_advance(&c,1,&elapsed) && elapsed==0 && c.phase_num==2 && c.phase_den==125);
    CHECK(lq_tick_clock_rate(&c,1,168000000,1,&elapsed) && !elapsed);
    CHECK(lq_tick_clock_deadline(&c,1,&at) && at==7);
    CHECK(lq_tick_clock_advance(&c,7,&elapsed) && elapsed==1 && c.phase_num==3 && c.phase_den==125);
    const LqTickClock before=c;elapsed=at=123;
    CHECK(!lq_tick_clock_rate(&c,8,0,1,&elapsed) && elapsed==123 && !memcmp(&c,&before,sizeof(c)));
    CHECK(!lq_tick_clock_advance(&c,6,&elapsed) && elapsed==123 && !memcmp(&c,&before,sizeof(c)));
    CHECK(!lq_tick_clock_deadline(&c,0,&at) && at==123);
    CHECK(!lq_tick_clock_deadline(&c,UINT64_MAX,&at) && at==123);
    CHECK(!lq_tick_clock_init(&c,0,1,1000001) && !memcmp(&c,&before,sizeof(c)));
    CHECK(lq_tick_clock_init(&c,UINT64_MAX-1,1,1));CHECK(!lq_tick_clock_deadline(&c,1,&at) && at==123);
    /* A long numerator product uses the portable division path. */
    CHECK(lq_tick_clock_init(&c,0,168000000,1));CHECK(lq_tick_clock_advance(&c,UINT64_C(9000000000000000),&elapsed) && elapsed==UINT64_C(1512000000000000) && !c.phase_num);
    if(argc==2 && !strcmp(argv[1],"oracle")){
        CHECK(lq_tick_clock_init(&c,1234,16000000,1));
        char op;uint64_t now,num,den,want,pn,pd,cycles,deadline;
        while(scanf(" %c %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64,
                    &op,&now,&num,&den,&want,&pn,&pd,&cycles,&deadline)==9){
            CHECK(op=='A' || op=='R');
            const bool ok=op=='R'?lq_tick_clock_rate(&c,now,num,den,&elapsed):lq_tick_clock_advance(&c,now,&elapsed);
            CHECK(ok);CHECK(elapsed==want && c.phase_num==pn && c.phase_den==pd);
            CHECK(lq_tick_clock_deadline(&c,cycles,&at) && at==deadline);
        }
        CHECK(feof(stdin));
    }
    printf("Peripheral tick clock: checks=%u failures=%u rational=exact phase=cycles wide=portable\n",checks,failures);
    return failures!=0;
}
