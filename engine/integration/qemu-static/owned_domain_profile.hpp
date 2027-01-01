// Private inclusive sampled scopes. Never use this build as throughput evidence.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <cstdio>
#include <cstdint>
#ifndef LQ_OWNED_PROFILE_STRIDE
#define LQ_OWNED_PROFILE_STRIDE 67
#endif
namespace owned_domain_profile {
struct Slot {uint64_t calls=0,samples=0,ns=0;};
struct Data {
    Slot slots[19];
    ~Data(){
        const char* names[]={"advance","loop","deadlineQuery","deadlineScan","publish","events","read","write","finishOwned",
            "nativeRun","nativeIdle","nativeIrq","sampleIrqs","prepareClock","modelWrite","modelWakeup","ownedIrq","ownedLimit","emptyPair"};
        std::fprintf(stderr,"ownedDomainProfile={\"stride\":%u,\"phases\":{",unsigned(LQ_OWNED_PROFILE_STRIDE));
        for(unsigned i=0;i<19;++i){const auto& s=slots[i];std::fprintf(stderr,"%s\"%s\":{\"calls\":%llu,\"samples\":%llu,\"sampleNs\":%llu}",
            i?",":"",names[i],(unsigned long long)s.calls,(unsigned long long)s.samples,(unsigned long long)s.ns);}
        std::fprintf(stderr,"}}\n");
    }
};
inline thread_local Data data;
struct Scope {
    Slot& slot;bool sampled;std::chrono::steady_clock::time_point start;
    explicit Scope(unsigned index):slot(data.slots[index]),sampled((++slot.calls%LQ_OWNED_PROFILE_STRIDE)==1){if(sampled)start=std::chrono::steady_clock::now();}
    ~Scope(){if(sampled){++slot.samples;slot.ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();}}
};
}
