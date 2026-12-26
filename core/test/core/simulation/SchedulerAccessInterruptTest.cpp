// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr,"access interrupt line %d: %s\n",__LINE__,#c); std::exit(1); } } while (0)
template<class F> static void until(F predicate) {
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    while (!predicate()) { CHECK(std::chrono::steady_clock::now()<end); std::this_thread::yield(); }
}

static void scenario(const std::string& name) {
    Scheduler scheduler(1,[]{return false;});
    std::atomic<int> memory=7;
    std::atomic<unsigned> interrupts=0,reads=0,finished=0;
    std::atomic<bool> interrupted=false,callbackEntered=false,releaseInterrupt=false,rollingBack=false;
    unsigned restores=0;
    std::vector<std::thread> readers;
    std::thread release;
    const auto owner=std::this_thread::get_id();
    auto probe=Scheduler::makeSettledTimer([&] {
        auto interrupt=[&] {
            CHECK(std::this_thread::get_id()!=owner);
            CHECK(++interrupts==1);
            // Both take m_mutex. Reentrant ingress must not recurse into us.
            CHECK(scheduler.pendingEventCount()==0);
            if (name=="reentrant") scheduler.scheduleAt(0,[]{},LockstepSync::Quiet);
            if (name=="borrowed") {
                callbackEntered=true;
                until([&]{return releaseInterrupt.load();});
            }
            interrupted=true;
            if (name=="failure") throw std::runtime_error("interrupt failed");
        };
        const auto token=scheduler.guardSpeculation([&] {
            if (name!="try" && name!="owner") CHECK(interrupted.load());
            CHECK(memory==99); memory=7; ++restores;
        },interrupt);
        auto poll=scheduler.speculationPoll(token);
        scheduler.reserveSpeculationAccess(token); memory=99;
        if (name=="owner") {
            bool rejected=false;
            try { scheduler.synchronized([&]{++reads;}); }
            catch (const std::logic_error&) { rejected=true; }
            CHECK(rejected && poll.cancelled() && !interrupts && !reads);
            return;
        }
        const unsigned count=name=="readers"?8u:1u;
        for (unsigned i=0;i<count;++i) readers.emplace_back([&] {
            if (name=="try") CHECK(!scheduler.trySynchronized([&]{++reads;return memory.load();}));
            else scheduler.synchronized([&]{CHECK(memory==7);++reads;});
            ++finished;
        });
        if (name=="try") {
            until([&]{return finished.load()==count;});
            CHECK(poll.cancelled() && !interrupts && !reads);
        } else if (name=="borrowed") {
            until([&]{return callbackEntered.load();});
            CHECK(poll.cancelled() && !reads && memory==99);
            // Rollback must join a borrowed interrupt before restoring state.
            release=std::thread([&] {
                until([&]{return rollingBack.load();});
                CHECK(memory==99 && !reads);
                releaseInterrupt=true;
            });
        } else {
            // Sole wake source: the accessor, not a timer/command or poll.
            until([&]{return interrupted.load();});
            CHECK(poll.cancelled() && !reads && memory==99);
            // The callback's failure flag is published after its body returns.
            if (name=="failure") until([&] {
                return (scheduler.speculationFrontier(token,100).changes&Scheduler::SpeculationInterruptFailed)!=0;
            });
        }
        CHECK(scheduler.speculationFrontier(token,100).changes&Scheduler::SpeculationAccessRequested);
        rollingBack=true;
        scheduler.rollbackSpeculation(token);
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);
    scheduler.runUntil(0);
    for (auto& reader:readers) reader.join();
    if (release.joinable()) release.join();
    CHECK(restores==1 && memory==7);
    CHECK(interrupts==((name=="try" || name=="owner")?0u:1u));
    CHECK(reads==((name=="try" || name=="owner")?0u:(name=="readers"?8u:1u)));
    CHECK(scheduler.synchronized([&]{return memory.load();})==7);
    std::printf("access interrupt scenario passed: %s\n",name.c_str());
}

int main() {
    for (const auto* name:{"blocking","reentrant","failure","readers","try","owner","borrowed"}) scenario(name);
    std::puts("Scheduler access interrupt passed: scenarios=7 speculativeReads=0");
}
