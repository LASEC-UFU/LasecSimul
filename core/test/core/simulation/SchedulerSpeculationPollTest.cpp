// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <atomic>
#include <cstdio>
#include <future>
#include <string>
#include <thread>
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::LockstepSync;
#define CHECK(c) do{if(!(c))throw std::runtime_error("poll line "+std::to_string(__LINE__)+": " #c);}while(0)
template<class F>static void refused(F action){bool caught=false;try{action();}catch(const std::logic_error&){caught=true;}CHECK(caught);}
static void scenario(const std::string& name) {
    Scheduler* active=nullptr;Scheduler scheduler(1,[&]{active->dirtySet().clear();return false;});active=&scheduler;
    std::atomic<unsigned> nativeCalls{0};unsigned rollbacks=0;Scheduler::SpeculationPoll ticket;
    auto timer=Scheduler::makeTimer([]{});scheduler.setTimer(timer,50,LockstepSync::Quiet,1);
    auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([&]{++rollbacks;},[&]{++nativeCalls;});
        if(name=="lazy")scheduler.notifyCommandPending();
        ticket=scheduler.speculationPoll(token);CHECK(ticket.cancelled()==(name=="lazy"));
        refused([&]{scheduler.speculationPoll(token+1);});
        bool wrong=false;std::thread bad([&]{try{scheduler.speculationPoll(token);}catch(const std::logic_error&){wrong=true;}});bad.join();CHECK(wrong);
        std::exception_ptr producerFailure;
        std::thread producer([&]{try{scheduler.synchronized([&]{
            if(name=="command")scheduler.notifyCommandPending();
            else if(name=="dirty")scheduler.markDirty(0); // pending path: m_mutex is held
            else if(name=="pause"){scheduler.pause();scheduler.resume();}
            else if(name=="artifact")scheduler.notifyArtifactNews();
            else if(name=="limit")scheduler.notifyAdvanceLimitChanged();
            else if(name=="unlocked")scheduler.scheduleEventUnlocked(20,[]{});
            else if(name=="timer-off")scheduler.setTimerUnlocked(timer,Scheduler::kTimerOff,LockstepSync::Quiet,2);
            CHECK(ticket.cancelled()); // no native call or Core lock needed
        });}catch(...){producerFailure=std::current_exception();}});producer.join();
        if(producerFailure)std::rethrow_exception(producerFailure);
        CHECK(!nativeCalls.load() && scheduler.speculationPoll(token).cancelled());
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);CHECK(rollbacks==1 && ticket.cancelled());
    scheduler.reset();
    auto fresh=Scheduler::makeSettledTimer([&]{const auto token=scheduler.guardSpeculation([]{});
        CHECK(!scheduler.speculationPoll(token).cancelled() && ticket.cancelled());});
    scheduler.setTimer(fresh,0,LockstepSync::Soft,1);scheduler.runUntil(0);
    std::printf("poll scenario passed: %s\n",name.c_str());
}
static void lifetime() {
    Scheduler::SpeculationPoll ticket;CHECK(ticket.cancelled());
    {Scheduler scheduler(1,[]{return false;});auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([]{});ticket=scheduler.speculationPoll(token);CHECK(!ticket.cancelled());});
        scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);CHECK(ticket.cancelled());}
    std::thread after([ticket]{CHECK(ticket.cancelled());});after.join();
}
static void retry() {
    Scheduler scheduler(1,[]{return false;});unsigned attempts=0;
    auto probe=Scheduler::makeSettledTimer([&]{const auto token=scheduler.guardSpeculation([&]{if(++attempts==1)throw std::runtime_error("retry");});
        auto ticket=scheduler.speculationPoll(token);bool failed=false;try{scheduler.rollbackSpeculation(token);}catch(const std::runtime_error&){failed=true;}
        CHECK(failed && ticket.cancelled());refused([&]{scheduler.speculationPoll(token);});scheduler.rollbackSpeculation(token);});
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(0);CHECK(attempts==2);
}
static void owner() {
    Scheduler scheduler(1,[]{return false;});std::promise<void> done;auto ready=done.get_future();
    auto probe=Scheduler::makeSettledTimer([&]{const auto token=scheduler.guardSpeculation([]{});auto ticket=scheduler.speculationPoll(token);
        CHECK(!ticket.cancelled());(void)scheduler.submitOwnerTask([&,ticket]{CHECK(ticket.cancelled());scheduler.pause();done.set_value();});
        CHECK(ticket.cancelled());});
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.start();
    CHECK(ready.wait_for(std::chrono::seconds(3))==std::future_status::ready);ready.get();scheduler.stop();
}
int main(){try{
    for(const auto* name:{"command","dirty","pause","artifact","limit","unlocked","timer-off","lazy"})scenario(name);
    lifetime();retry();owner();std::puts("Scheduler speculation poll passed: scenarios=11 nativeCalls=0");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
