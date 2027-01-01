// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr,"accepted commit line %d: %s\n",__LINE__,#c);std::exit(1); } } while (0)
template<class F> static void refused(F fn) { bool caught=false;try{fn();}catch(const std::logic_error&){caught=true;}CHECK(caught); }

static void scenario(const std::string& name) {
    Scheduler scheduler(1,[&]{scheduler.dirtySet().clear();return false;});
    int memory=7;unsigned restores=0,commits=0;bool published=false;
    auto probe=Scheduler::makeSettledTimer([&] {
        const auto token=scheduler.guardSpeculation([&]{memory=7;++restores;});
        auto poll=scheduler.speculationPoll(token);
        if(name=="unreserved") {
            refused([&]{scheduler.commitSpeculationAt(token,30,[]{return true;});});return;
        }
        scheduler.reserveSpeculationAccess(token);memory=99;
        refused([&]{scheduler.commitSpeculationAt(token+1,30,[]{return true;});});
        std::thread wrong([&]{refused([&]{scheduler.commitSpeculationAt(token,30,[]{return true;});});});wrong.join();
        if(name=="future" || name=="past") {
            refused([&]{scheduler.commitSpeculationAt(token,name=="future"?31:29,[]{return true;});});return;
        }
        if(name=="queue")scheduler.scheduleAt(30,[&]{CHECK(memory==7);});
        if(name=="quiet")scheduler.scheduleAt(30,[&]{CHECK(memory==7);},LockstepSync::Quiet);
        if(name=="dirty")scheduler.markDirty(0);
        if(name=="command")scheduler.notifyCommandPending();
        if(name=="limit")scheduler.notifyAdvanceLimitChanged();
        if(name=="pause"){scheduler.pause();scheduler.resume();}
        if(name=="reader") {
            std::thread reader([&]{CHECK(!scheduler.trySynchronized([&]{CHECK(false);return 0;}));});reader.join();
        }
        bool threw=false;bool accepted=false;
        try {
            accepted=scheduler.commitSpeculationAt(token,30,[&] {
                ++commits;
                if(name=="throws")throw std::runtime_error("commit refused");
                if(name=="false")return false;
                if(name=="late-notification") {
                    // This notification queues future work; validation has
                    // already linearized, no accepted callback can run here.
                    std::thread producer([&]{scheduler.notifyCommandPending();});producer.join();
                }
                published=true;return true;
            });
        } catch(const std::runtime_error&) {threw=true;}
        const bool success=name=="success" || name=="late-notification";
        CHECK(accepted==success && published==success && threw==(name=="throws"));
        CHECK(poll.cancelled() && scheduler.nowNs()==30);
        if(success) {
            CHECK(memory==99 && scheduler.synchronized([&]{return memory;})==99);
            refused([&]{scheduler.rollbackSpeculation(token);});
            refused([&]{scheduler.commitSpeculationAt(token,30,[]{return true;});});
        } else {
            CHECK(memory==99);
            refused([&]{scheduler.synchronized([&]{CHECK(false);});});
            CHECK(!scheduler.commitSpeculationAt(token,30,[&]{CHECK(false);return true;}));
            scheduler.rollbackSpeculation(token);
        }
    });
    scheduler.setTimer(probe,30,LockstepSync::Soft,1);scheduler.runUntil(30);
    const bool success=name=="success" || name=="late-notification";
    CHECK(memory==(success?99:7) && restores==(success?0u:1u));
    CHECK(commits==((success || name=="false" || name=="throws")?1u:0u));
    CHECK(scheduler.synchronized([&]{return memory;})==memory);
    std::printf("accepted commit scenario passed: %s\n",name.c_str());
}

static void ingressRace() {
    for(unsigned attempt=0;attempt<200;++attempt) {
        Scheduler scheduler(1,[]{return false;});
        std::atomic<bool> go=false,committed=false,inInterrupt=false;
        bool accepted=false;int memory=7;unsigned restores=0,observations=0;
        std::thread producer;
        auto probe=Scheduler::makeSettledTimer([&] {
            auto token=scheduler.guardSpeculation([&]{CHECK(!inInterrupt);memory=7;++restores;},[&] {
                inInterrupt=true;CHECK(!committed);(void)scheduler.pendingEventCount();inInterrupt=false;
            });
            auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);memory=99;
            producer=std::thread([&] {
                while(!go.load())std::this_thread::yield();
                scheduler.scheduleAt(0,[&]{CHECK(memory==(accepted?99:7));++observations;},LockstepSync::Quiet);
            });
            go=true;
            accepted=scheduler.commitSpeculationAt(token,0,[&]{CHECK(!inInterrupt);committed=true;return true;});
            if(!accepted)scheduler.rollbackSpeculation(token);
            CHECK(poll.cancelled());
            producer.join();
        });
        scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);
        CHECK(observations==1 && restores==(accepted?0u:1u) && memory==(accepted?99:7));
    }
}

static void deferredAcceptedCommit() {
    using K=lasecsimul::simulation::InputDomain::Kind;
    Scheduler scheduler(1,[]{return false;});
    auto cpu=scheduler.registerInputProducer(K::NativeCpu),memory=scheduler.registerInputProducer(K::BorrowedMemory),
         settle=scheduler.registerInputProducer(K::Settle),solver=scheduler.registerInputProducer(K::StableStep);
    std::vector<uint64_t> stable;unsigned commits=0,restores=0;int privateState=7;
    scheduler.setStableStepCallback([&](uint64_t at){stable.push_back(at);});
    CHECK(cpu.publish(0,20) && memory.publish(0,20) && settle.publish(0,20) && solver.publish(0,20));
    auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([&]{privateState=7;++restores;});
        const auto poll=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);
        const auto window=scheduler.speculationInputWindow(token,10);
        CHECK(window.inputs.closed && window.frontier.deadlineNs==10);
        privateState=99;
        CHECK(scheduler.deferSpeculationCommitAt(token,10,[&]{
            CHECK(scheduler.nowNsUnlocked()==10);++commits;return true;
        }));
        refused([&]{(void)scheduler.commitSpeculationAt(token,0,[]{return true;});});
        CHECK(!poll.cancelled());
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);
    scheduler.setMaximumTimeStepNs(3);
    scheduler.runUntil(20);
    CHECK(scheduler.nowNs()==20 && privateState==99 && commits==1 && restores==0);
    CHECK((stable==std::vector<uint64_t>{0,3,6,9,10,13,16,19,20}));

    Scheduler invalidated(1,[]{return false;});
    auto cpu2=invalidated.registerInputProducer(K::NativeCpu),memory2=invalidated.registerInputProducer(K::BorrowedMemory),
         settle2=invalidated.registerInputProducer(K::Settle),solver2=invalidated.registerInputProducer(K::StableStep);
    invalidated.setStableStepCallback([](uint64_t){});
    CHECK(cpu2.publish(0,20) && memory2.publish(0,20) && settle2.publish(0,20) && solver2.publish(0,20));
    int speculative=3;unsigned rolledBack=0,observed=0;
    auto second=Scheduler::makeSettledTimer([&]{
        const auto token=invalidated.guardSpeculation([&]{speculative=3;++rolledBack;});
        (void)invalidated.speculationPoll(token);invalidated.reserveSpeculationAccess(token);
        CHECK(invalidated.speculationInputWindow(token,10).inputs.closed);
        speculative=8;
        CHECK(invalidated.deferSpeculationCommitAt(token,10,[]{return true;}));
        invalidated.scheduleAt(5,[&]{CHECK(speculative==3);++observed;});
    });
    invalidated.setTimer(second,0,LockstepSync::Soft,1);invalidated.runUntil(20);
    CHECK(invalidated.nowNs()==20 && speculative==3 && rolledBack==1 && observed==1);

    Scheduler refusedCommit(1,[]{return false;});
    auto cpu3=refusedCommit.registerInputProducer(K::NativeCpu),memory3=refusedCommit.registerInputProducer(K::BorrowedMemory),
         settle3=refusedCommit.registerInputProducer(K::Settle),solver3=refusedCommit.registerInputProducer(K::StableStep);
    refusedCommit.setStableStepCallback([](uint64_t){});
    CHECK(cpu3.publish(0,20) && memory3.publish(0,20) && settle3.publish(0,20) && solver3.publish(0,20));
    int refusedState=4;unsigned refusedRestore=0,refusedAt=0;
    auto third=Scheduler::makeSettledTimer([&]{
        const auto token=refusedCommit.guardSpeculation([&]{refusedState=4;++refusedRestore;});
        (void)refusedCommit.speculationPoll(token);refusedCommit.reserveSpeculationAccess(token);
        CHECK(refusedCommit.speculationInputWindow(token,10).inputs.closed);
        refusedState=9;
        CHECK(refusedCommit.deferSpeculationCommitAt(token,10,[&]{++refusedAt;return false;}));
    });
    refusedCommit.setTimer(third,0,LockstepSync::Soft,1);refusedCommit.runUntil(20);
    CHECK(refusedCommit.nowNs()==20 && refusedState==4 && refusedRestore==1 && refusedAt==1);

    Scheduler worker(1,[]{return false;});
    auto cpu4=worker.registerInputProducer(K::NativeCpu),memory4=worker.registerInputProducer(K::BorrowedMemory),
         settle4=worker.registerInputProducer(K::Settle),solver4=worker.registerInputProducer(K::StableStep);
    worker.setStableStepCallback([](uint64_t){});
    CHECK(cpu4.publish(0,20) && memory4.publish(0,20) && settle4.publish(0,20) && solver4.publish(0,20));
    std::atomic<bool> workerCommitted=false;std::atomic<uint64_t> workerCommitNs=UINT64_MAX;
    std::atomic<int> workerState=5;std::atomic<unsigned> workerRestores=0;
    auto fourth=Scheduler::makeSettledTimer([&]{
        const auto token=worker.guardSpeculation([&]{workerState.store(5);workerRestores.fetch_add(1);});
        (void)worker.speculationPoll(token);worker.reserveSpeculationAccess(token);
        CHECK(worker.speculationInputWindow(token,10).inputs.closed);workerState.store(12);
        CHECK(worker.deferSpeculationCommitAt(token,10,[&]{
            workerCommitNs.store(worker.nowNsUnlocked());workerCommitted.store(true);return true;
        }));
    });
    worker.setTimer(fourth,0,LockstepSync::Soft,1);worker.setMaximumTimeStepNs(20);
    worker.configureAdaptiveTimeStep(3,1,true);
    worker.setRealTimeRate(0);worker.pause();worker.start();worker.resume();
    const auto workerDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(!workerCommitted.load()){
        CHECK(std::chrono::steady_clock::now()<workerDeadline);std::this_thread::yield();
    }
    worker.pause();worker.stop();
    CHECK(workerCommitNs.load()==10 && workerState.load()==12 && workerRestores.load()==0);

    Scheduler stoppedWorker(1,[]{return false;});
    auto cpu5=stoppedWorker.registerInputProducer(K::NativeCpu),memory5=stoppedWorker.registerInputProducer(K::BorrowedMemory),
         settle5=stoppedWorker.registerInputProducer(K::Settle),solver5=stoppedWorker.registerInputProducer(K::StableStep);
    stoppedWorker.setStableStepCallback([](uint64_t){});
    CHECK(cpu5.publish(0,30) && memory5.publish(0,30) && settle5.publish(0,30) && solver5.publish(0,30));
    std::atomic<bool> armed=false,stoppedInside=false;std::atomic<int> stoppedState=6;std::atomic<unsigned> stopRestores=0;
    auto fifth=Scheduler::makeSettledTimer([&]{
        const auto token=stoppedWorker.guardSpeculation([&]{stoppedState.store(6);stopRestores.fetch_add(1);});
        (void)stoppedWorker.speculationPoll(token);stoppedWorker.reserveSpeculationAccess(token);
        CHECK(stoppedWorker.speculationInputWindow(token,20).inputs.closed);stoppedState.store(13);
        CHECK(stoppedWorker.deferSpeculationCommitAt(token,20,[]{return true;}));armed.store(true);
        stoppedWorker.stop();stoppedInside.store(true);
    });
    stoppedWorker.setTimer(fifth,0,LockstepSync::Soft,1);stoppedWorker.setMaximumTimeStepNs(20);
    stoppedWorker.configureAdaptiveTimeStep(3,1,true);stoppedWorker.setRealTimeRate(0);
    stoppedWorker.pause();stoppedWorker.start();stoppedWorker.resume();
    const auto stopDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(!armed.load()){
        CHECK(std::chrono::steady_clock::now()<stopDeadline);std::this_thread::yield();
    }
    stoppedWorker.stop();
    CHECK(stoppedInside.load() && stoppedState.load()==6 && stopRestores.load()==1);
}

int main() {
    for(const auto* name:{"success","late-notification","false","throws","future","past","unreserved",
        "queue","quiet","dirty","command","limit","pause","reader"})scenario(name);
    ingressRace();
    deferredAcceptedCommit();
    std::puts("Scheduler accepted commit passed: scenarios=14 ingressRaces=200 deferredFutureAccepted=1 invalidationRollback=1 workerPath=1 workerStopRollback=1");
}
