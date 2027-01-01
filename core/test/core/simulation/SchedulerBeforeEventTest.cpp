// Recovery handoff happens outside Core lock, before inputs and quiet readers.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <cstdio>
#include <stdexcept>
#include <vector>
#include <chrono>
#include <thread>
using namespace lasecsimul::simulation;
#define CHECK(c) do{if(!(c))throw std::runtime_error("before-event " #c);}while(0)
int main(){try{
    unsigned scenarios=0;
    {
        Scheduler s(1,[]{return false;});std::vector<unsigned> order;unsigned prepared=0;
        auto timer=Scheduler::makeSettledTimer([&]{order.push_back(4);});
        s.setBeforeEventCallback([&](uint64_t at,const Scheduler::Timer *which){
            CHECK(at==s.nowNs());s.synchronized([&]{++prepared;}); // would deadlock under Core lock
            if(which==timer.get())order.push_back(3);else order.push_back(1);
        });
        s.setTimer(timer,10,LockstepSync::Quiet,1);
        s.scheduleAt(10,[&]{order.push_back(2);},LockstepSync::Hard);
        s.scheduleAt(10,[&]{order.push_back(2);},LockstepSync::Quiet);
        s.runUntil(10);CHECK((order==std::vector<unsigned>{1,2,1,2,3,4}) && prepared==3);++scenarios;
    }
    {
        Scheduler *active=nullptr;Scheduler s(1,[&]{active->dirtySet().clear();return false;});active=&s;unsigned prepared=0;
        s.setBeforeEventCallback([&](uint64_t at,const Scheduler::Timer *timer){CHECK(at==7 && !timer);++prepared;});
        s.scheduleAt(7,0,LockstepSync::Hard);s.runUntil(7);CHECK(prepared==1);++scenarios;
    }
    {
        Scheduler s(1,[]{return false;});unsigned actions=0,prepares=0;
        s.setBeforeEventCallback([&](uint64_t,const Scheduler::Timer*){++prepares;throw std::runtime_error("injected recovery failure");});
        s.scheduleAt(9,[&]{++actions;});bool failed=false;
        try{s.runUntil(9);}catch(const std::runtime_error&){failed=true;}
        CHECK(failed && prepares==1 && !actions && s.nowNs()==9 && !s.pendingEventCount());++scenarios;
    }
    {
        Scheduler s(1,[]{return false;});using K=InputDomain::Kind;
        auto cpu=s.registerInputProducer(K::NativeCpu),ram=s.registerInputProducer(K::BorrowedMemory),settle=s.registerInputProducer(K::Settle),event=s.registerInputProducer(K::OtherInput);
        CHECK(cpu.publish(0,200) && ram.publish(0,200) && settle.publish(0,200) && event.publish(0,200));
        s.setBeforeEventCallback([](uint64_t,const Scheduler::Timer*){}); // revokes old declaration
        unsigned tested=0;auto timer=Scheduler::makeSettledTimer([&]{
            const auto token=s.guardSpeculation([]{});(void)s.speculationPoll(token);s.reserveSpeculationAccess(token);
            const auto window=s.speculationInputWindow(token,100);CHECK(!window.inputs.closed && window.inputs.unknown==1);
            CHECK(window.inputs.requiredKinds&InputDomain::bit(K::OtherInput));++tested;s.rollbackSpeculation(token);
        });s.setTimer(timer,0,LockstepSync::Quiet,1);s.runUntil(0);CHECK(tested==1);++scenarios;
    }
    {
        Scheduler s(1,[]{return false;});using K=InputDomain::Kind;
        auto cpu=s.registerInputProducer(K::NativeCpu),ram=s.registerInputProducer(K::BorrowedMemory),settle=s.registerInputProducer(K::Settle);
        CHECK(cpu.publish(0,200) && ram.publish(0,200) && settle.publish(0,200));
        s.setStableStepCallback([](uint64_t){}); // solver is active, but no producer has accepted its future step yet
        unsigned tested=0;
        auto timer=Scheduler::makeSettledTimer([&]{
            const auto token=s.guardSpeculation([]{});(void)s.speculationPoll(token);s.reserveSpeculationAccess(token);
            const auto window=s.speculationInputWindow(token,100);
            CHECK(!window.inputs.closed && window.inputs.unknown==0);
            CHECK(window.inputs.missingKinds&InputDomain::bit(K::StableStep));
            CHECK(window.inputs.requiredKinds&InputDomain::bit(K::StableStep));
            s.rollbackSpeculation(token);++tested;
        });
        s.setTimer(timer,0,LockstepSync::Quiet,1);s.runUntil(0);CHECK(tested==1);++scenarios;
    }
    {
        Scheduler s(1,[]{return false;});unsigned actions=0,failures=0;
        auto original=std::make_exception_ptr(std::runtime_error("owned recovery failure"));
        s.setBeforeEventCallback([&](uint64_t,const Scheduler::Timer*){std::rethrow_exception(original);},
            [&](std::exception_ptr error){
                CHECK(s.isPaused());bool exact=false;
                try{std::rethrow_exception(error);}catch(const std::runtime_error& e){exact=std::string(e.what())=="owned recovery failure";}
                CHECK(exact);s.synchronized([&]{++failures;});
            });
        s.scheduleAt(9,[&]{++actions;});s.scheduleAt(10,[&]{++actions;});
        s.runUntil(20);CHECK(failures==1 && !actions && s.nowNs()==9 && s.pendingEventCount()==1);++scenarios;
    }
    {
        Scheduler s(1,[]{return false;});unsigned actions=0,failures=0;
        std::exception_ptr delivered;
        s.setRealTimeRate(0);s.pause();
        s.setBeforeEventCallback([](uint64_t,const Scheduler::Timer*){throw std::runtime_error("worker recovery failure");},
            [&](std::exception_ptr error){CHECK(s.isCurrentThreadWorker() && s.isPaused());delivered=error;++failures;});
        s.scheduleAt(9,[&]{++actions;});s.scheduleAt(10,[&]{++actions;});s.start();s.resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!s.isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}
        s.submitOwnerTask([&]{
            CHECK(failures==1 && !actions && s.nowNs()==9 && s.pendingEventCount()==1);
            bool exact=false;try{std::rethrow_exception(delivered);}catch(const std::runtime_error& e){exact=std::string(e.what())=="worker recovery failure";}CHECK(exact);
            s.setBeforeEventCallback({});s.parkOwnerAndReset();
        }).get();
        s.stop();CHECK(!s.hasOwnerWorker());++scenarios;
    }
    std::printf("Before-event passed: scenarios=%u unlocked=1 fifo=1 componentOnly=1 failedRecoveryBlocksAction=1 hookDomainUnknown=1 handledPause=1 workerCleanup=1\n",scenarios);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
