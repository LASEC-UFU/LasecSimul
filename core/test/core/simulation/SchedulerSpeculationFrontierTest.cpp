// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <cstdio>
#include <future>
#include <string>
#include <thread>
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do{if(!(c))throw std::runtime_error("frontier line "+std::to_string(__LINE__)+": " #c);}while(0)
template<class F>static void refused(F action){bool caught=false;try{action();}catch(const std::logic_error&){caught=true;}CHECK(caught);}
static void scenario(const std::string& name) {
    Scheduler* active=nullptr;Scheduler scheduler(1,[&]{active->dirtySet().clear();return false;});active=&scheduler;
    uint64_t token=0;unsigned rollbacks=0;
    const uint64_t origin=name=="origin"?25u:0u;
    auto pending=Scheduler::makeTimer([]{});
    if(name=="timer-off" || name=="timer-stale")scheduler.setTimer(pending,10,LockstepSync::Quiet,2);
    if(name=="same-time")scheduler.scheduleAt(0,[]{} ,LockstepSync::Quiet);
    auto probe=Scheduler::makeSettledTimer([&]{
        token=scheduler.guardSpeculation([&]{++rollbacks;});
        auto first=scheduler.speculationFrontier(token,100);CHECK(!first.invalidated() && first.token==token && first.openedNs==origin);
        if(origin)refused([&]{scheduler.speculationFrontier(token,origin-1);});
        // Ordinary same-time events drain before settled timers, so a settled
        // observer is needed to test a zero-width boundary still in the queue.
        if(name=="same-time")CHECK(first.deadlineNs==0);
        else CHECK(first.deadlineNs==((name=="timer-off" || name=="timer-stale")?10u:100u));
        refused([&]{scheduler.speculationFrontier(token+1,100);});
        bool rejected=false;std::thread foreign([&]{try{scheduler.speculationFrontier(token,100);}catch(const std::logic_error&){rejected=true;}});foreign.join();CHECK(rejected);
        uint32_t expected=0;
        if(name=="quiet" || name=="future"){
            std::thread producer([&]{scheduler.scheduleAt(name=="quiet"?30:1000,[]{},LockstepSync::Quiet);});producer.join();
            expected=Scheduler::SpeculationQueueChanged|Scheduler::SpeculationWorkArrived;
        } else if(name=="unlocked") {
            scheduler.synchronized([&]{scheduler.scheduleEventUnlocked(5,[]{});});expected=Scheduler::SpeculationQueueChanged;
        } else if(name=="timer-off") {
            scheduler.setTimer(pending,Scheduler::kTimerOff,LockstepSync::Quiet,3);expected=Scheduler::SpeculationQueueChanged;
        } else if(name=="timer-stale") {
            scheduler.setTimer(pending,20,LockstepSync::Quiet,1);
        } else if(name=="transient-queue") {
            scheduler.setTimer(pending,5,LockstepSync::Quiet,1);scheduler.setTimer(pending,Scheduler::kTimerOff,LockstepSync::Quiet,2);
            expected=Scheduler::SpeculationQueueChanged|Scheduler::SpeculationWorkArrived;
        } else if(name=="dirty") {
            std::thread producer([&]{scheduler.markDirty(0);});producer.join();expected=Scheduler::SpeculationDirty|Scheduler::SpeculationWorkArrived;
        } else if(name=="pause-resume") {
            std::thread producer([&]{scheduler.pause();scheduler.resume();});producer.join();expected=Scheduler::SpeculationWorkArrived;
        } else if(name=="pause") {
            scheduler.pause();expected=Scheduler::SpeculationInterrupted|Scheduler::SpeculationWorkArrived;
        } else if(name=="command") {
            scheduler.notifyCommandPending();expected=Scheduler::SpeculationWorkArrived;
        } else if(name=="artifact") {
            scheduler.notifyArtifactNews();expected=Scheduler::SpeculationWorkArrived;
        } else if(name=="advance") {
            scheduler.notifyAdvanceLimitChanged();expected=Scheduler::SpeculationAdvanceLimitChanged;
        }
        const auto result=scheduler.speculationFrontier(token,200);CHECK(result.changes==expected);
        CHECK(result.deadlineNs<=first.deadlineNs);
        if(name=="quiet")CHECK(result.deadlineNs==30);
        if(name=="unlocked")CHECK(result.deadlineNs==5);
        if(name=="pause")scheduler.resume();
        CHECK(scheduler.speculationFrontier(token,300).changes==expected);
    });
    scheduler.setTimer(probe,origin,LockstepSync::Soft,1);
    if(name=="same-time")scheduler.setTimer(Scheduler::makeSettledTimer([]{}),0,LockstepSync::Quiet,1);
    scheduler.runUntil(origin);CHECK(rollbacks==1);refused([&]{scheduler.speculationFrontier(token,100);});
    scheduler.reset();
    auto fresh=Scheduler::makeSettledTimer([&]{const auto newer=scheduler.guardSpeculation([&]{++rollbacks;});
        CHECK(newer>token && !scheduler.speculationFrontier(newer,100).invalidated());});
    scheduler.setTimer(fresh,0,LockstepSync::Soft,1);scheduler.runUntil(0);CHECK(rollbacks==2);
    std::printf("frontier scenario passed: %s\n",name.c_str());
}
static void ownerTask() {
    Scheduler scheduler(1,[]{return false;});std::promise<void> done;auto ready=done.get_future();
    unsigned rollbacks=0;
    auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([&]{++rollbacks;});
        CHECK(!scheduler.speculationFrontier(token,100).invalidated());
        (void)scheduler.submitOwnerTask([&]{CHECK(rollbacks==1);scheduler.pause();done.set_value();});
        const auto changed=scheduler.speculationFrontier(token,100);
        CHECK(changed.changes==(Scheduler::SpeculationOwnerTaskPending|Scheduler::SpeculationWorkArrived));
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.start();
    CHECK(ready.wait_for(std::chrono::seconds(3))==std::future_status::ready);ready.get();scheduler.stop();
    std::puts("frontier scenario passed: owner-task");
}
int main(int argc,char** argv) {try{
    if(argc==2){scenario(argv[1]);return 0;}
    for(const auto* name:{"fresh","origin","quiet","future","unlocked","timer-off","timer-stale","transient-queue","dirty","pause","pause-resume","command","artifact","advance","same-time"})scenario(name);
    ownerTask();std::puts("Scheduler speculation frontier passed: scenarios=16");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
