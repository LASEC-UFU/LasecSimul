// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <atomic>
#include <cstdio>
#include <future>
#include <string>
#include <thread>
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do{if(!(c))throw std::runtime_error("interrupt line "+std::to_string(__LINE__)+": " #c);}while(0)
static void once(bool fail) {
    Scheduler scheduler(1,[]{return false;});unsigned calls=0,rollbacks=0;bool unlocked=false;
    auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([&]{++rollbacks;},[&]{
            unlocked=scheduler.pendingEventCount()>0;++calls;
            // Reentrant scheduling must not call the interrupt again.
            scheduler.scheduleAt(7,[]{},LockstepSync::Quiet);
            if(fail)throw std::runtime_error("injected interrupt failure");
        });
        std::thread producer([&]{scheduler.scheduleAt(5,[]{});scheduler.scheduleEvent(6,[]{});
            scheduler.setTimer(Scheduler::makeTimer([]{}),9,LockstepSync::Quiet,1);});producer.join();
        CHECK(scheduler.pendingEventCount()==4);
        const auto frontier=scheduler.speculationFrontier(token,100);
        CHECK(calls==1 && unlocked && (frontier.changes&Scheduler::SpeculationInterruptRequested));
        CHECK(bool(frontier.changes&Scheduler::SpeculationInterruptFailed)==fail);
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);CHECK(rollbacks==1);
    scheduler.scheduleAt(1,[]{});CHECK(calls==1);
}
static void borrowed() {
    Scheduler scheduler(1,[]{return false;});std::promise<void> entered,release,closing;
    auto enteredFuture=entered.get_future();auto released=release.get_future().share();auto closingFuture=closing.get_future();
    std::atomic<bool> returned{false};unsigned rollbacks=0;
    auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([&]{CHECK(returned.load());++rollbacks;},[&]{
            CHECK(scheduler.pendingEventCount()>0);entered.set_value();released.wait();returned=true;
        });
        std::thread producer([&]{scheduler.scheduleAt(5,[]{});});
        CHECK(enteredFuture.wait_for(std::chrono::seconds(3))==std::future_status::ready);
        std::thread releaser([&]{closingFuture.wait();CHECK(!returned.load());release.set_value();});
        closing.set_value();scheduler.rollbackSpeculation(token);producer.join();releaser.join();CHECK(returned.load());
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);CHECK(rollbacks==1);
}
static void ownerAndStaleTimer() {
    Scheduler scheduler(1,[]{return false;});unsigned calls=0;
    auto timer=Scheduler::makeTimer([]{});scheduler.setTimer(timer,50,LockstepSync::Quiet,2);
    auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([]{},[&]{++calls;});
        scheduler.scheduleAt(40,[]{});CHECK(calls==0); // owner does not interrupt itself
        std::thread stale([&]{scheduler.setTimer(timer,30,LockstepSync::Quiet,1);});stale.join();CHECK(calls==0);
        std::thread cancel([&]{scheduler.setTimer(timer,Scheduler::kTimerOff,LockstepSync::Quiet,3);});cancel.join();CHECK(calls==1);
        CHECK(scheduler.speculationFrontier(token,100).changes&Scheduler::SpeculationInterruptRequested);
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);
}
int main(){try{once(false);once(true);borrowed();ownerAndStaleTimer();
    std::puts("Scheduler speculation interrupt passed: once unlocked reentrant failure borrowed owner staleTimer cancellation retired");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
