// Private diagnostic counters. Never use this build for throughput claims.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <cstdio>
#include <map>
#include <tuple>
namespace managed_hot_profile {
struct Slot {unsigned long long calls=0,samples=0,ns=0;};
struct Pc {unsigned long long plans=0,blocks=0,units=0,normal=0;};
struct Data {
    Slot slots[9];std::map<unsigned,Pc> pcs;unsigned currentPc=0;
    std::map<std::tuple<unsigned,int,int,unsigned,unsigned,unsigned long long>,unsigned long long> futures;
    ~Data(){
        const char* names[]={"pump","execute","resolve","irq","getReg","queryIdle","account","beforeRun","afterIo"};
        std::fprintf(stderr,"managedHotProfile={\"stride\":67,\"phases\":{");
        for(unsigned i=0;i<9;++i){const auto& s=slots[i];std::fprintf(stderr,"%s\"%s\":{\"calls\":%llu,\"samples\":%llu,\"sampleNs\":%llu}",i?",":"",names[i],s.calls,s.samples,s.ns);}
        std::fprintf(stderr,"},\"pcs\":[");bool first=true;
        for(const auto& [pc,s]:pcs){std::fprintf(stderr,"%s{\"pc\":%u,\"plans\":%llu,\"blocks\":%llu,\"units\":%llu,\"normal\":%llu}",first?"":",",pc,s.plans,s.blocks,s.units,s.normal);first=false;}
        std::fprintf(stderr,"],\"futures\":[");first=true;
        for(const auto& [key,count]:futures){const auto& [pc,status,prepare,stop,blocked,units]=key;
            std::fprintf(stderr,"%s{\"pc\":%u,\"status\":%d,\"prepare\":%d,\"stop\":%u,\"blocked\":%u,\"units\":%llu,\"count\":%llu}",first?"":",",pc,status,prepare,stop,blocked,units,count);first=false;}
        std::fprintf(stderr,"]}\n");
    }
};
inline thread_local Data data;
struct Scope {
    Slot& slot;bool sampled;std::chrono::steady_clock::time_point start;
    explicit Scope(unsigned index):slot(data.slots[index]),sampled((++slot.calls%67)==1){if(sampled)start=std::chrono::steady_clock::now();}
    ~Scope(){if(sampled){++slot.samples;slot.ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();}}
};
inline void plan(unsigned pc,unsigned long long units){auto& s=data.pcs[pc];++s.plans;if(units>1){++s.blocks;s.units+=units;}}
inline void normal(unsigned pc){++data.pcs[pc].normal;}
inline void future(int status,int prepare,unsigned stop,unsigned blocked,unsigned long long units){++data.futures[{data.currentPc,status,prepare,stop,blocked,units}];}
}
