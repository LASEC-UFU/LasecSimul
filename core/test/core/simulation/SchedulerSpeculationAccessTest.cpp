// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <string>
#include <thread>
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"access line %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
template<class F>static void refused(F fn){bool caught=false;try{fn();}catch(const std::logic_error&){caught=true;}CHECK(caught);}
template<class F>static void until(F fn){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    while(!fn()){CHECK(std::chrono::steady_clock::now()<end);std::this_thread::yield();}}
static void scenario(const std::string& name){
    Scheduler scheduler(1,[]{return false;});std::atomic<int> memory=7;unsigned restores=0,renewals=0;std::atomic<unsigned> callbacks=0;bool failOnce=name=="failure";
    std::atomic<bool> entered=false,finished=false;bool rejected=false;int observed=0;std::thread foreign;
    auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([&]{
            ++restores;if(failOnce){failOnce=false;throw std::runtime_error("restore failed");}
            memory=7;CHECK(scheduler.synchronized([&]{return memory.load();})==7);
            CHECK(scheduler.trySynchronized([&]{return memory.load();}).value()==7);
        });
        if(name=="preconditions"){
            refused([&]{scheduler.reserveSpeculationAccess(token);});
            auto ticket=scheduler.speculationPoll(token);CHECK(!ticket.cancelled());
            refused([&]{scheduler.reserveSpeculationAccess(token+1);});
            std::thread wrong([&]{refused([&]{scheduler.reserveSpeculationAccess(token);});});wrong.join();
            scheduler.reserveSpeculationAccess(token);refused([&]{scheduler.reserveSpeculationAccess(token);});return;
        }
        auto ticket=scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);memory=99;
        if(name=="owner"){
            refused([&]{scheduler.synchronized([&]{++callbacks;});});
            CHECK(!scheduler.trySynchronized([&]{++callbacks;return 1;}));CHECK(ticket.cancelled());return;
        }
        foreign=std::thread([&]{entered.store(true,std::memory_order_release);
            if(name=="try")CHECK(!scheduler.trySynchronized([&]{++callbacks;observed=memory;return memory.load();}));
            else try{scheduler.synchronized([&]{++callbacks;observed=memory;if(name=="writer")memory=11;
                if(name=="throws")throw std::runtime_error("reader failed");});}catch(const std::runtime_error&){rejected=true;}
            finished.store(true,std::memory_order_release);
        });
        until([&]{return entered.load(std::memory_order_acquire)&&ticket.cancelled();});
        CHECK(scheduler.speculationFrontier(token,100).changes&Scheduler::SpeculationAccessRequested);
        CHECK(!callbacks && memory==99);
        if(name=="try"){until([&]{return finished.load(std::memory_order_acquire);});CHECK(!observed);}
        else CHECK(!finished.load(std::memory_order_acquire));
        if(name=="queue"){
            std::thread producer([&]{scheduler.scheduleAt(0,[&]{CHECK(memory==7);++callbacks;});});producer.join();
        }
        if(name=="automatic")return;
        if(name=="failure"){
            bool failed=false;try{scheduler.rollbackSpeculation(token);}catch(const std::runtime_error&){failed=true;}
            CHECK(failed && memory==99);until([&]{return finished.load(std::memory_order_acquire);});
            CHECK(rejected && !callbacks);CHECK(!scheduler.trySynchronized([&]{++callbacks;return memory.load();}));
        }
        scheduler.rollbackSpeculation(token);
        if(name=="renewal"){
            const auto next=scheduler.guardSpeculation([&]{++renewals;});auto nextPoll=scheduler.speculationPoll(next);
            CHECK(!nextPoll.cancelled());bool reserved=true;
            try{scheduler.reserveSpeculationAccess(next);}catch(const std::logic_error&){reserved=false;}
            if(reserved)CHECK(callbacks==1); // It cannot pass an older pending access.
            scheduler.rollbackSpeculation(next);
        }
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);
    if(foreign.joinable())foreign.join();
    CHECK(restores==(name=="failure"?2u:1u));
    CHECK(renewals==(name=="renewal"?1u:0u));
    CHECK(memory==(name=="writer"?11:7));
    if(name=="try" || name=="preconditions" || name=="owner" || name=="failure")CHECK(!callbacks);
    else CHECK(callbacks==(name=="queue"?2u:1u) && observed==7);
    CHECK(rejected==(name=="failure"||name=="throws"));
    CHECK(scheduler.synchronized([&]{return memory.load();})==memory);
    CHECK(scheduler.trySynchronized([&]{return memory.load();}).value()==memory);
    scheduler.reset();std::printf("access scenario passed: %s\n",name.c_str());
}
int main(){
    for(const auto* name:{"reader","writer","try","owner","failure","queue","automatic","preconditions","throws","renewal"})scenario(name);
    std::puts("Scheduler speculation access passed: scenarios=10 speculativeReads=0 nativeProducerCalls=0");return 0;
}
