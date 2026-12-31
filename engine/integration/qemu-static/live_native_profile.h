/* Private sampled native phases; nested, not a throughput build.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_LIVE_NATIVE_PROFILE_H
#define LQ_LIVE_NATIVE_PROFILE_H
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
typedef struct {uint64_t calls,samples,ticks;} LqLiveProfileSlot;
typedef struct {LqLiveProfileSlot *slot;int64_t start;uint64_t elapsed;bool sample;} LqLiveProfileScope;
enum {LQ_LIVE_PROFILE_COUNT=54};
extern __thread LqLiveProfileSlot lq_live_profile_slots[LQ_LIVE_PROFILE_COUNT];
extern __thread int64_t lq_live_profile_frequency;
extern __thread bool lq_live_profile_future;
/* Keep the resolved TLS address across scalar/vector counter updates. The
 * MinGW build otherwise emitted a template-address store for attributed
 * samples. Reconciliation below must reject that diagnostic build. */
static __attribute__((noinline)) LqLiveProfileSlot *lq_live_profile_slot(unsigned index)
{
    g_assert(index<LQ_LIVE_PROFILE_COUNT);return &lq_live_profile_slots[index];
}
static inline LqLiveProfileScope lq_live_profile_begin(unsigned index)
{
    LqLiveProfileSlot *slot=lq_live_profile_slot(index);LqLiveProfileScope s={.slot=slot,.sample=(++slot->calls%LQ_LIVE_PROFILE_STRIDE)==1};
    if(s.sample){LARGE_INTEGER value;if(!lq_live_profile_frequency){g_assert(QueryPerformanceFrequency(&value));lq_live_profile_frequency=value.QuadPart;}
        g_assert(QueryPerformanceCounter(&value));s.start=value.QuadPart;}return s;
}
static inline void lq_live_profile_end(LqLiveProfileScope *s)
{
    if(s->sample){LARGE_INTEGER value;g_assert(QueryPerformanceCounter(&value));s->elapsed=value.QuadPart-s->start;s->slot->ticks+=s->elapsed;++s->slot->samples;}
}
/* Classification happens after execution, using the existing timestamp pair.
 * Samples inherit the total TCG stride; they are not independently sampled. */
static inline void lq_live_profile_attribute(const LqLiveProfileScope *s,unsigned index)
{
    LqLiveProfileSlot *slot=lq_live_profile_slot(index);++slot->calls;
    if(s->sample){slot->ticks+=s->elapsed;++slot->samples;}
}
#define LQ_LIVE_PROFILE(i) LqLiveProfileScope lq_live_scope __attribute__((cleanup(lq_live_profile_end)))=lq_live_profile_begin(i)
static inline void lq_live_profile_dump(void)
{
    const char *names[]={"futureRoundtrip","normalRoundtrip","resolveRoundtrip","liveBegin","checkpointBegin","capture","frameCheck","context",
        "memoryCapture","memoryCheck","receipt","sample","resolve","publish","dispatchAll","nativeSync","instanceRun","slice","tcgExecute","emptyPair",
        "checkpointState","operationBegin","memoryReady","prefixSafe",
        "futureMmioTcg","futureOtherTcg","normalMmioTcg","normalOtherTcg",
        "opHold","opRelease","opReset","opMap","opRun","opIrq","opCycles","opGet","opSet","opDebug","opBreak","opWatch",
        "opInvalidate","opSave","opLoad","opIdle","opClockGet","opClockSet","opIdleQuery","opAdmissionGet","opAdmissionConfig",
        "opCheckpointQuery","opCheckpointBegin","opCheckpointResolve","opCheckpointBeginPrefix","opCheckpointCommitPrefix"};
    _Static_assert(sizeof(names)/sizeof(names[0])==LQ_LIVE_PROFILE_COUNT,"profile names");
    fprintf(stderr,"liveNativeProfile={\"stride\":%u,\"frequency\":%lld,\"phases\":{",LQ_LIVE_PROFILE_STRIDE,(long long)lq_live_profile_frequency);
    for(unsigned i=0;i<LQ_LIVE_PROFILE_COUNT;++i){const LqLiveProfileSlot *s=&lq_live_profile_slots[i];
        fprintf(stderr,"%s\"%s\":{\"calls\":%llu,\"samples\":%llu,\"ticks\":%llu}",i?",":"",names[i],
            (unsigned long long)s->calls,(unsigned long long)s->samples,(unsigned long long)s->ticks);}
    fprintf(stderr,"}}\n");
}
#endif
