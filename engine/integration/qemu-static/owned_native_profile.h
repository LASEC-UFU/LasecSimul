/* Private inclusive native samples; no production/throughput use.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_OWNED_NATIVE_PROFILE_H
#define LQ_OWNED_NATIVE_PROFILE_H
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
enum {LQ_OWNED_NATIVE_PHASES=29};
typedef struct {uint64_t calls,samples,ticks;} OwnedNativeSlot;
typedef struct {OwnedNativeSlot *slot;int64_t start;bool sampled;} OwnedNativeScope;
extern __thread OwnedNativeSlot lq_owned_native_slots[LQ_OWNED_NATIVE_PHASES];
extern __thread int64_t lq_owned_native_frequency;
static __attribute__((noinline)) OwnedNativeSlot *owned_native_slot(unsigned index)
{g_assert(index<LQ_OWNED_NATIVE_PHASES);return &lq_owned_native_slots[index];}
static inline OwnedNativeScope owned_native_begin(unsigned index)
{
    OwnedNativeSlot *slot=owned_native_slot(index);OwnedNativeScope out={.slot=slot,.sampled=(++slot->calls%LQ_OWNED_NATIVE_STRIDE)==1};
    if(out.sampled){LARGE_INTEGER value;if(!lq_owned_native_frequency){g_assert(QueryPerformanceFrequency(&value));lq_owned_native_frequency=value.QuadPart;}
        g_assert(QueryPerformanceCounter(&value));out.start=value.QuadPart;}return out;
}
static inline void owned_native_end(OwnedNativeScope *scope)
{if(scope->sampled){LARGE_INTEGER value;g_assert(QueryPerformanceCounter(&value));scope->slot->ticks+=value.QuadPart-scope->start;++scope->slot->samples;}}
#define OWNED_NATIVE_PROFILE(i) OwnedNativeScope timing __attribute__((cleanup(owned_native_end)))=owned_native_begin(i)
static inline void owned_native_dump(void)
{
    const char* names[]={"runRoundtrip","dispatch","nativeSync","instanceRun","slice","icountPrepare","icountProcess","tcgExecute","operationBegin",
        "nvicRecompute","nvicIrqUpdate","nvicAcknowledge","nvicComplete","nvicSetPending","nvicSetLevel","pushStack","stackWrite","stackRead","loadVector",
        "exceptionTaken","doInterrupt","ownedIrq","ownedLimit","syndromeCapture","idleRoundtrip","idleLocked","hostWrite","hostCallback","emptyPair"};
    _Static_assert(sizeof(names)/sizeof(names[0])==LQ_OWNED_NATIVE_PHASES,"phase names");
    fprintf(stderr,"ownedNativeProfile={\"stride\":%u,\"frequency\":%lld,\"phases\":{",LQ_OWNED_NATIVE_STRIDE,(long long)lq_owned_native_frequency);
    for(unsigned i=0;i<LQ_OWNED_NATIVE_PHASES;++i){const OwnedNativeSlot *s=owned_native_slot(i);
        fprintf(stderr,"%s\"%s\":{\"calls\":%llu,\"samples\":%llu,\"ticks\":%llu}",i?",":"",names[i],
            (unsigned long long)s->calls,(unsigned long long)s->samples,(unsigned long long)s->ticks);}
    fprintf(stderr,"}}\n");
}
#endif
