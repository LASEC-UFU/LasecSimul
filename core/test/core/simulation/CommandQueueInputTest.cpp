// SPDX-License-Identifier: GPL-3.0-or-later
#include "session/CommandQueue.hpp"
#include "simulation/Scheduler.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>
// This standalone metadata test links no real SimulationSession objects.
namespace lasecsimul::session {class SimulationSession {};}
using namespace lasecsimul::simulation;
using namespace lasecsimul::session;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"command input line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
template<class F> static void refused(F call){bool failed=false;try{call();}catch(const std::logic_error&){failed=true;}CHECK(failed);}
int main(){try{
    using K=InputDomain::Kind;const auto mask=InputDomain::bit(K::Commands);unsigned scenarios=0;
    SimulationSession model;
    {
        InputDomain inputs;auto source=inputs.registerProducer(K::Commands);
        CHECK(source.publish(10,100));CHECK(!inputs.sample(11,50,mask).closed);
        CHECK(source.publishUnchangedSince(10,100));CHECK(inputs.sample(11,50,mask).closed);
        CHECK(!inputs.sample(9,50,mask).closed && !inputs.sample(100,110,mask).closed);
        CHECK(source.publishUnchangedSince(20,100));CHECK(!inputs.sample(10,50,mask).closed);
        bool invalid=false;try{(void)source.publishUnchangedSince(20,19);}catch(const std::invalid_argument&){invalid=true;}
        CHECK(invalid && !inputs.sample(20,50,mask).closed);
        CHECK(source.publishUnchangedSince(0,UINT64_MAX));CHECK(inputs.sample(UINT64_MAX-1,UINT64_MAX,mask).closed);
        CHECK(source.publish(0,100));CHECK(!inputs.sample(1,50,mask).closed);++scenarios;
    }
    {
        CommandQueue queue(2);unsigned total=0;const auto command=[&](SimulationSession&){++total;};
        CHECK(queue.push(command)==CommandQueue::PushResult::First);
        CHECK(queue.push(command)==CommandQueue::PushResult::Queued);
        CHECK(queue.push(command)==CommandQueue::PushResult::Full && queue.size()==2);
        auto commands=queue.takeAll();for(auto& call:commands)call(model);
        CHECK(total==2 && !queue.hasPending() && queue.takeAll().empty());++scenarios;
    }
    {
        InputDomain inputs;Scheduler scheduler(1,[]{return false;});
        CommandQueue queue(2,inputs.registerProducer(K::Commands),scheduler.acceptedAccessView());
        auto closed=[&](uint64_t now=10){return inputs.sample(now,now+100,mask).closed;};
        unsigned count=0;const auto command=[&](SimulationSession&){++count;};
        CHECK(closed() && closed(1000000));refused([&]{(void)queue.takeAll();});++scenarios;
        CHECK(queue.push(command)==CommandQueue::PushResult::First && !closed());
        {
            auto application=queue.takeForApplication();CHECK(application && !queue.hasPending() && !closed());
            CHECK(!queue.acceptEmpty(10));
            auto nested=queue.beginDirect();CHECK(!nested.acceptedAt(10));
            for(auto& call:application.commands()){application.checkAccepted();call(model);}
            CHECK(count==1 && application.acceptedAt(10));
        }CHECK(closed(500));++scenarios;
        {auto application=queue.beginDirect();CHECK(!closed());}
        CHECK(!closed() && queue.acceptEmpty(12) && closed(500));++scenarios;
        {
            auto application=queue.beginDirect();
            std::thread sender([&]{CHECK(queue.push(command)==CommandQueue::PushResult::First);});sender.join();
            CHECK(!application.acceptedAt(13) && !closed() && queue.hasPending());
        }
        {auto application=queue.takeForApplication();for(auto& call:application.commands())call(model);CHECK(application.acceptedAt(14));}
        CHECK(count==2 && closed(500));++scenarios;
        inputs.reset();CHECK(!closed());CHECK(queue.acceptEmpty(20) && closed(500));++scenarios;
        // Publication and ingress share the same source lock. A completed push
        // cannot leave a valid empty promise, regardless of their ordering.
        for(unsigned repeat=0;repeat<100;++repeat){
            std::thread sender([&]{CHECK(queue.push(command)==CommandQueue::PushResult::First);});
            (void)queue.acceptEmpty(20);sender.join();CHECK(!closed());
            auto application=queue.takeForApplication();for(auto& call:application.commands())call(model);CHECK(application.acceptedAt(20));
        }CHECK(count==102);++scenarios;
    }
    for(unsigned mode=0;mode<3;++mode){
        Scheduler scheduler(1,[]{return false;});unsigned applied=0,restores=0;uint64_t active=0;
        CommandQueue queue(2,scheduler.registerInputProducer(K::Commands),scheduler.acceptedAccessView());
        auto event=Scheduler::makeSettledTimer([&]{
            active=scheduler.guardSpeculation([&]{CHECK(!scheduler.acceptedAccessView().available());++restores;
                if(mode==2 && restores==1)throw std::runtime_error("injected command restore failure");});
            auto poll=scheduler.speculationPoll(active);scheduler.reserveSpeculationAccess(active);
            refused([&]{auto application=queue.beginDirect();++applied;});
            CHECK(queue.push([&](SimulationSession&){++applied;})==CommandQueue::PushResult::First);
            refused([&]{(void)queue.takeForApplication();});
            CHECK(poll.cancelled() && !applied && queue.hasPending());
        });scheduler.setTimer(event,0,LockstepSync::Soft,1);
        bool failed=false;try{scheduler.runUntil(0);}catch(const std::runtime_error&){failed=true;}
        CHECK(failed==(mode==2));if(failed){refused([&]{(void)queue.beginDirect();});scheduler.rollbackSpeculation(active);}
        auto application=queue.takeForApplication();for(auto& command:application.commands()){application.checkAccepted();command(model);}
        CHECK(application.acceptedAt(0) && applied==1 && restores==(failed?2u:1u));++scenarios;
    }
    unsigned accepted=0,rejected=0;
    for(unsigned repeat=0;repeat<200;++repeat){
        Scheduler scheduler(1,[]{return false;});
        CommandQueue queue(2,scheduler.registerInputProducer(K::Commands),scheduler.acceptedAccessView());
        unsigned applied=0;bool committed=false;
        auto event=Scheduler::makeSettledTimer([&]{
            const auto active=scheduler.guardSpeculation([]{});(void)scheduler.speculationPoll(active);scheduler.reserveSpeculationAccess(active);
            std::atomic<bool> go{repeat%3==0};
            std::thread sender([&]{while(!go.load(std::memory_order_acquire))std::this_thread::yield();CHECK(queue.push([&](SimulationSession&){++applied;})==CommandQueue::PushResult::First);});
            if(repeat%3==0)sender.join();
            if(repeat%3==1)go.store(true,std::memory_order_release);
            committed=scheduler.commitSpeculationAt(active,0,[]{return true;});
            if(repeat%3==2)go.store(true,std::memory_order_release);
            if(sender.joinable())sender.join();
            if(repeat%3==0)CHECK(!committed);if(repeat%3==2)CHECK(committed);
        });scheduler.setTimer(event,0,LockstepSync::Soft,1);scheduler.runUntil(0);
        CHECK(queue.hasPending() && !applied);
        auto application=queue.takeForApplication();for(auto& command:application.commands())command(model);
        CHECK(application.acceptedAt(0) && applied==1);if(committed)++accepted;else ++rejected;
    }CHECK(accepted && rejected);
    {
        auto scheduler=std::make_unique<Scheduler>(1,[]{return false;});
        CommandQueue queue(1,scheduler->registerInputProducer(K::Commands),scheduler->acceptedAccessView());scheduler.reset();
        CHECK(queue.push([](SimulationSession&){})==CommandQueue::PushResult::Retired && !queue.hasPending());
        refused([&]{(void)queue.beginDirect();});CHECK(!queue.acceptEmpty(0));++scenarios;
    }
    std::printf("Command input passed: scenarios=%u ingressRaces=200 publicationRaces=100 accepted=%u rejected=%u futureTimeAccepted=0\n",scenarios,accepted,rejected);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
