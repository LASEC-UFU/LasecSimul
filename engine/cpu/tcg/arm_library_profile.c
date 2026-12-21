/* Fixed lifecycle policy of the isolated checked-provider DLL. The retained
 * producer's opt-in gates are library configuration, not caller environment.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/atomic.h"

static char enabled[]="1",disabled[]="0";
typedef char *(__cdecl *GetEnvironment)(const char *);
static GetEnvironment crt_environment;
char *__wrap_getenv(const char *name);
char *(*__wrap___imp_getenv)(const char *)=__wrap_getenv;

char *__wrap_getenv(const char *name)
{
    static const char *const on[]={
        "LASECSIMUL_LQEMU_DRAIN_THROUGH_IO","LASECSIMUL_LQEMU_IO_CLEANUP",
        "LASECSIMUL_LQEMU_RCU_STOP","LASECSIMUL_LQEMU_TCG_RELEASE",
        "LASECSIMUL_LQEMU_CPU_TCG_RELEASE","LASECSIMUL_LQEMU_TCG_CONTEXT_RELEASE"
    };
    static const char *const off[]={
        "LASECSIMUL_LQEMU_CPU_AS_RELEASE","LASECSIMUL_LQEMU_CPU_UNREALIZE",
        "LASECSIMUL_LQEMU_ARM_MPU_RELEASE","LASECSIMUL_LQEMU_RCU_SELFTEST",
        "LASECSIMUL_LQEMU_TCG_CONTEXT_SELFTEST"
    };
    if(name) {
        for(unsigned i=0;i<G_N_ELEMENTS(on);++i)if(!strcmp(name,on[i]))return enabled;
        for(unsigned i=0;i<G_N_ELEMENTS(off);++i)if(!strcmp(name,off[i]))return disabled;
    }
    /* Resolve the CRT entry directly: calling its import thunk would pass
     * through the wrapped __imp_getenv pointer again. Returned storage and
     * ordinary getenv semantics remain the CRT's, including clock selection. */
    GetEnvironment getter=qatomic_load_acquire(&crt_environment);
    if(!getter) {
        HMODULE crt=GetModuleHandleW(L"ucrtbase.dll");
        getter=crt?(GetEnvironment)GetProcAddress(crt,"getenv"):NULL;
        if(!getter)g_error("checked ARM library requires the UCRT environment entry");
        GetEnvironment prior=qatomic_cmpxchg(&crt_environment,NULL,getter);
        if(prior)getter=prior;
    }
    return getter(name);
}
