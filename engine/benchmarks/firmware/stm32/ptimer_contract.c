/* Observe actual SysTick IRQ periods through DWT, including clock selection.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "selftest.h"

int main(void)
{
    static const uint32_t periods[]={168000,21000,84000,16800};
    cycles_init();clock_168mhz();tick_init();console_init();
    SYST_CSR=0;blink=false;
    say("[BENCH] ptimer SysTick contract");
    for(unsigned round=0;round<2;++round) {
        for(unsigned id=0;id<4;++id) {
            SYST_CSR=0;SYST_RVR=periods[id]-1;SYST_CVR=0;
            uint32_t previous=ms;
            SYST_CSR=id==1 ? 3 : 7;
            while(ms==previous) __asm volatile("wfi");
            uint32_t from=ms,start=cycles_now();
            while(ms-from<32) __asm volatile("wfi");
            uint32_t elapsed=cycles_now()-start,ticks=ms-from;
            SYST_CSR=0;
            say("[V] round=%u id=%u period=%lu ticks=%lu cycles=%lu",
                round,id,periods[id],ticks,elapsed);
        }
    }
    for(;;) __asm volatile("wfi");
}
