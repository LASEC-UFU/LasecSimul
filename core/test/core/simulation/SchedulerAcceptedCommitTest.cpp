// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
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

int main() {
    for(const auto* name:{"success","late-notification","false","throws","future","past","unreserved",
        "queue","quiet","dirty","command","limit","pause","reader"})scenario(name);
    ingressRace();
    std::puts("Scheduler accepted commit passed: scenarios=14 ingressRaces=200 futureTimeAccepted=0");
}
