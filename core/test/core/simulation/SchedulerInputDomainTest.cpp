// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
using lasecsimul::simulation::Scheduler;
using lasecsimul::simulation::InputDomain;
using lasecsimul::simulation::LockstepSync;
using K=InputDomain::Kind;
#define CHECK(c) do {if(!(c)){std::fprintf(stderr,"input domain line %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
namespace lasecsimul::simulation {
struct InputDomainTestAccess {
    static void exhaustRevision(InputDomain& domain) {std::lock_guard lock(domain.m_state->mutex);domain.m_state->revision.store(UINT64_MAX);}
    static void exhaustIdentity(InputDomain& domain) {std::lock_guard lock(domain.m_state->mutex);domain.m_state->serial=UINT64_MAX;}
};
}
template<class F> static void refused(F fn) {bool caught=false;try{fn();}catch(const std::logic_error&){caught=true;}CHECK(caught);}
static unsigned scenarios=0;
static void ledger() {
    InputDomain domain;auto a=domain.registerProducer(K::NativeCpu),b=domain.registerProducer(K::BorrowedMemory);
    const auto required=InputDomain::bit(K::NativeCpu)|InputDomain::bit(K::BorrowedMemory);
    CHECK(!domain.sample(10,100,required).closed);
    CHECK(a.publish(10,90) && b.publish(10,70));auto state=domain.sample(10,100,required);
    CHECK(state.closed && state.deadlineNs==70 && state.producers==2 && !state.missingKinds);
    auto flag=std::make_shared<std::atomic<bool>>(false);domain.attachTicket(flag);
    CHECK(a.invalidate() && flag->load() && !domain.sample(10,100,required).closed);
    CHECK(a.publish(10,90));flag->store(false);CHECK(a.publish(10,90) && flag->load());
    CHECK(b.publish(9,100));CHECK(domain.sample(10,100,required).stale==1);
    CHECK(b.publish(11,100));CHECK(domain.sample(10,100,required).stale==1);
    CHECK(b.publish(10,10));CHECK(!domain.sample(10,100,required).closed);
    CHECK(b.publish(10,70));refused([&]{(void)b.publish(10,9);});CHECK(!domain.sample(10,100,required).closed);
    CHECK(b.publish(10,70));domain.reset();CHECK(domain.sample(0,100,required).unknown==2);
    CHECK(a.publish(0,100) && b.publish(0,100) && domain.sample(0,100,required).closed);
    const auto previous=a.id();auto moved=std::move(a);CHECK(!a.invalidate() && !a.publish(0,100));
    CHECK(moved.id()==previous);moved.close();auto next=domain.registerProducer(K::NativeCpu);CHECK(next.id()>previous);
    CHECK(next.publish(0,100));auto duplicate=domain.registerProducer(K::NativeCpu);
    CHECK(!domain.sample(0,100,required).closed);duplicate.close();CHECK(domain.sample(0,100,required).closed);
    domain.invalidateKind(K::BorrowedMemory);CHECK(!domain.sample(0,100,required).closed);
    domain.close();CHECK(!next.publish(0,100));refused([&]{(void)domain.registerProducer(K::NativeCpu);});
    InputDomain::Producer retired;auto ticket=std::make_shared<std::atomic<bool>>(false);
    {InputDomain scoped;retired=scoped.registerProducer(K::OtherInput);scoped.attachTicket(ticket);}
    CHECK(ticket->load() && !retired.invalidate() && !retired.publish(0,100));
    InputDomain revision;auto source=revision.registerProducer(K::NativeCpu);CHECK(source.publish(0,100));
    lasecsimul::simulation::InputDomainTestAccess::exhaustRevision(revision);
    CHECK(revision.sample(0,100,InputDomain::bit(K::NativeCpu)).exhausted);CHECK(!revision.sample(0,100,0).closed);
    InputDomain identity;lasecsimul::simulation::InputDomainTestAccess::exhaustIdentity(identity);
    bool exhausted=false;try{(void)identity.registerProducer(K::NativeCpu);}catch(const std::overflow_error&){exhausted=true;}
    CHECK(exhausted && identity.sample(0,100,0).exhausted);
    refused([&]{(void)revision.registerProducer(static_cast<K>(3));});
    ++scenarios;
}
static void executionLease() {
    InputDomain domain;auto source=domain.registerProducer(K::NativeCpu),other=domain.registerProducer(K::BorrowedMemory);
    CHECK(source.publish(5,100) && other.publish(5,100));
    std::atomic<unsigned> interruptions=0;
    auto window=domain.reserve(5,90,InputDomain::bit(K::NativeCpu),[&]{interruptions.fetch_add(1,std::memory_order_release);});
    CHECK(window.inputs.closed && window.lease && !window.lease.cancelled());
    refused([&]{(void)source.invalidate();});
    CHECK(window.lease.cancelled());
    auto blocked=domain.reserve(5,90,InputDomain::bit(K::BorrowedMemory));
    CHECK(!blocked.inputs.closed && !blocked.lease);
    std::atomic<bool> entered=false,finished=false;
    std::thread writer([&]{entered.store(true,std::memory_order_release);CHECK(source.invalidate());finished.store(true,std::memory_order_release);});
    while(!entered.load(std::memory_order_acquire))std::this_thread::yield();
    while(!window.lease.cancelled())std::this_thread::yield();
    while(!interruptions.load(std::memory_order_acquire))std::this_thread::yield();
    CHECK(!finished.load(std::memory_order_acquire));
    window.lease.close();writer.join();
    CHECK(interruptions.load(std::memory_order_acquire)==2 && finished.load(std::memory_order_acquire) &&
          !domain.sample(5,90,InputDomain::bit(K::NativeCpu)).closed);
    CHECK(source.publish(5,100));
    auto next=domain.reserve(5,90,InputDomain::bit(K::NativeCpu));
    std::thread publisher([&]{CHECK(source.publish(5,80));});
    while(!next.lease.cancelled())std::this_thread::yield();
    CHECK(!domain.sample(5,90,InputDomain::bit(K::NativeCpu)).closed);
    next.lease.close();publisher.join();
    const auto current=domain.sample(5,90,InputDomain::bit(K::NativeCpu));
    CHECK(current.closed && current.deadlineNs==80);
    CHECK(source.publish(5,100));std::atomic<unsigned> asyncInterrupts=0;
    auto asynchronous=domain.reserve(5,90,InputDomain::bit(K::NativeCpu),[&]{asyncInterrupts.fetch_add(1,std::memory_order_release);});
    domain.interruptLeases();
    CHECK(asynchronous.lease.cancelled() && asyncInterrupts.load(std::memory_order_acquire)==1);
    CHECK(!domain.reserve(5,90,InputDomain::bit(K::NativeCpu)).lease);
    asynchronous.lease.close();
    ++scenarios;
}
static void schedulerExecutionWindow() {
    Scheduler scheduler(1,[]{return false;});
    auto cpu=scheduler.registerInputProducer(K::NativeCpu),memory=scheduler.registerInputProducer(K::BorrowedMemory),
        accepted=scheduler.registerInputProducer(K::AcceptedInputs),commands=scheduler.registerInputProducer(K::Commands),
        flow=scheduler.registerInputProducer(K::FlowControl);
    unsigned preparations=0;
    scheduler.setAcceptedInputsCallback([](uint64_t){});
    scheduler.setCommandDrainCallback([]{});scheduler.setCommandPendingCallback([]{return false;});
    scheduler.setFlowControlCallback([]{return true;});
    scheduler.setTimeStepCallbacks([](uint64_t,uint64_t){},[](uint64_t,uint64_t,bool){return Scheduler::TimeStepDecision{};});
    scheduler.setStableStepCallback([](uint64_t){});
    scheduler.setSpeculationInputsCallback([&](uint64_t at){
        ++preparations;CHECK(cpu.publish(at,UINT64_MAX) && memory.publish(at,UINT64_MAX) &&
            accepted.publish(at,UINT64_MAX) && commands.publish(at,UINT64_MAX) && flow.publish(at,UINT64_MAX));
    });
    auto quiet=Scheduler::makeTimer([]{}),probe=Scheduler::makeSettledTimer([&]{
        std::atomic<unsigned> interrupts=0;
        auto window=scheduler.reserveExecutionWindow(100,[&]{interrupts.fetch_add(1,std::memory_order_release);});
        CHECK(window && window.openedNs==0 && window.deadlineNs==50 && window.inputs.closed && preparations==1 &&
              scheduler.nextEventSnapshotNs()==50 && scheduler.nextEventIsTimerSnapshot() &&
              window.loudEventComponent==42 &&
              window.loudEventOrigin==lasecsimul::simulation::EventQueue::Origin::ComponentCallback &&
              !window.loudEventIsTimer);
        auto ingress=Scheduler::makeTimer([]{});std::atomic<bool> finished=false;
        std::thread writer([&]{scheduler.setTimer(ingress,25,LockstepSync::Quiet,1);finished.store(true,std::memory_order_release);});
        while(!window.lease.cancelled())std::this_thread::yield();
        while(!interrupts.load(std::memory_order_acquire))std::this_thread::yield();
        CHECK(interrupts.load(std::memory_order_acquire)==1 && !finished.load(std::memory_order_acquire));
        window.lease.close();writer.join();CHECK(finished.load(std::memory_order_acquire));
        auto next=scheduler.reserveExecutionWindow(100);CHECK(next && next.deadlineNs==25);
        std::atomic<bool> limitFinished=false;
        std::thread limitWriter([&]{scheduler.setMaximumTimeStepNs(20);limitFinished.store(true,std::memory_order_release);});
        while(!next.lease.cancelled())std::this_thread::yield();
        limitWriter.join();CHECK(limitFinished.load(std::memory_order_acquire));next.lease.close();
        auto limited=scheduler.reserveExecutionWindow(100);
        CHECK(limited && limited.deadlineNs==20 && preparations==3);limited.lease.close();
    });
    scheduler.scheduleAtFromComponent(75,42,[]{});
    scheduler.setTimer(quiet,50,LockstepSync::Quiet,1);scheduler.setTimer(probe,0,LockstepSync::Soft,1);
    scheduler.runUntil(100);++scenarios;
}
static void scheduleAtLeaseIngress() {
    Scheduler external(1,[]{return false;});
    auto cpu=external.registerInputProducer(K::NativeCpu),memory=external.registerInputProducer(K::BorrowedMemory);
    auto accepted=external.registerInputProducer(K::AcceptedInputs),commands=external.registerInputProducer(K::Commands),
         flow=external.registerInputProducer(K::FlowControl);
    external.setAcceptedInputsCallback([](uint64_t){});external.setCommandDrainCallback([]{});
    external.setCommandPendingCallback([]{return false;});external.setFlowControlCallback([]{return true;});
    external.setTimeStepCallbacks([](uint64_t,uint64_t){},[](uint64_t,uint64_t,bool){return Scheduler::TimeStepDecision{};});
    external.setStableStepCallback([](uint64_t){});
    external.setSpeculationInputsCallback([&](uint64_t at){
        CHECK(cpu.publish(at,UINT64_MAX) && memory.publish(at,UINT64_MAX) && accepted.publish(at,UINT64_MAX) &&
              commands.publish(at,UINT64_MAX) && flow.publish(at,UINT64_MAX));
    });
    std::atomic<unsigned> interrupts=0;std::atomic<bool> finished=false,ran=false;
    auto probe=Scheduler::makeSettledTimer([&]{
        auto window=external.reserveExecutionWindow(100,[&]{interrupts.fetch_add(1,std::memory_order_release);});
        CHECK(window);
        std::thread writer([&]{external.scheduleAt(25,[&]{ran.store(true,std::memory_order_release);});finished.store(true,std::memory_order_release);});
        while(!window.lease.cancelled())std::this_thread::yield();
        while(!interrupts.load(std::memory_order_acquire))std::this_thread::yield();
        CHECK(interrupts.load(std::memory_order_acquire)==1 && !finished.load(std::memory_order_acquire));
        window.lease.close();writer.join();CHECK(finished.load(std::memory_order_acquire));
    });
    external.setTimer(probe,0,LockstepSync::Soft,1);external.runUntil(100);
    CHECK(ran.load(std::memory_order_acquire));

    Scheduler owner(1,[]{return false;});
    auto ownerCpu=owner.registerInputProducer(K::NativeCpu),ownerMemory=owner.registerInputProducer(K::BorrowedMemory);
    auto ownerAccepted=owner.registerInputProducer(K::AcceptedInputs),ownerCommands=owner.registerInputProducer(K::Commands),
         ownerFlow=owner.registerInputProducer(K::FlowControl);
    owner.setAcceptedInputsCallback([](uint64_t){});owner.setCommandDrainCallback([]{});
    owner.setCommandPendingCallback([]{return false;});owner.setFlowControlCallback([]{return true;});
    owner.setTimeStepCallbacks([](uint64_t,uint64_t){},[](uint64_t,uint64_t,bool){return Scheduler::TimeStepDecision{};});
    owner.setStableStepCallback([](uint64_t){});
    owner.setSpeculationInputsCallback([&](uint64_t at){
        CHECK(ownerCpu.publish(at,UINT64_MAX) && ownerMemory.publish(at,UINT64_MAX) && ownerAccepted.publish(at,UINT64_MAX) &&
              ownerCommands.publish(at,UINT64_MAX) && ownerFlow.publish(at,UINT64_MAX));
    });
    std::atomic<bool> ownerEventRan=false,relativeEventRan=false,windowEventRan=false;
    auto ownerProbe=Scheduler::makeSettledTimer([&]{
        auto window=owner.reserveExecutionWindow(100);CHECK(window);
        owner.scheduleAt(25,[&]{ownerEventRan.store(true,std::memory_order_release);});
        owner.scheduleEvent(30,[&]{relativeEventRan.store(true,std::memory_order_release);});
        owner.scheduleAtInWindow(window.lease,35,[&]{windowEventRan.store(true,std::memory_order_release);});
        CHECK(!window.lease.cancelled());
        bool refusedBeyondLease=false;
        try{owner.scheduleAt(101,[]{});}catch(const std::logic_error&){refusedBeyondLease=true;}
        CHECK(refusedBeyondLease);
        window.lease.close();
    });
    owner.setTimer(ownerProbe,0,LockstepSync::Soft,1);owner.runUntil(100);
    CHECK(ownerEventRan.load(std::memory_order_acquire) && relativeEventRan.load(std::memory_order_acquire) &&
          windowEventRan.load(std::memory_order_acquire));

    Scheduler dirtyScheduler(1,[]{return false;});
    auto dirtyCpu=dirtyScheduler.registerInputProducer(K::NativeCpu),dirtyMemory=dirtyScheduler.registerInputProducer(K::BorrowedMemory);
    auto dirtyAccepted=dirtyScheduler.registerInputProducer(K::AcceptedInputs),dirtyCommands=dirtyScheduler.registerInputProducer(K::Commands),
         dirtyFlow=dirtyScheduler.registerInputProducer(K::FlowControl);
    dirtyScheduler.setAcceptedInputsCallback([](uint64_t){});dirtyScheduler.setCommandDrainCallback([]{});
    dirtyScheduler.setCommandPendingCallback([]{return false;});dirtyScheduler.setFlowControlCallback([]{return true;});
    dirtyScheduler.setTimeStepCallbacks([](uint64_t,uint64_t){},[](uint64_t,uint64_t,bool){return Scheduler::TimeStepDecision{};});
    dirtyScheduler.setStableStepCallback([](uint64_t){});
    dirtyScheduler.setSpeculationInputsCallback([&](uint64_t at){
        CHECK(dirtyCpu.publish(at,UINT64_MAX) && dirtyMemory.publish(at,UINT64_MAX) && dirtyAccepted.publish(at,UINT64_MAX) &&
              dirtyCommands.publish(at,UINT64_MAX) && dirtyFlow.publish(at,UINT64_MAX));
    });
    std::atomic<unsigned> dirtyInterrupts=0;std::atomic<bool> dirtyFinished=false;
    auto dirtyProbe=Scheduler::makeSettledTimer([&]{
        auto window=dirtyScheduler.reserveExecutionWindow(100,[&]{dirtyInterrupts.fetch_add(1,std::memory_order_release);});
        CHECK(window);
        std::thread writer([&]{dirtyScheduler.markDirty(0);dirtyFinished.store(true,std::memory_order_release);});
        while(!window.lease.cancelled())std::this_thread::yield();
        while(!dirtyInterrupts.load(std::memory_order_acquire))std::this_thread::yield();
        CHECK(!dirtyFinished.load(std::memory_order_acquire));
        window.lease.close();writer.join();CHECK(dirtyFinished.load(std::memory_order_acquire) && dirtyScheduler.dirty(0));
        dirtyScheduler.pause();
    });
    dirtyScheduler.setTimer(dirtyProbe,0,LockstepSync::Soft,1);dirtyScheduler.runUntil(100);
    ++scenarios;
}
static void schedulerLimitWindow() {
    Scheduler scheduler(1,[]{return false;});
    auto cpu=scheduler.registerInputProducer(K::NativeCpu),memory=scheduler.registerInputProducer(K::BorrowedMemory),
        settle=scheduler.registerInputProducer(K::Settle),limits=scheduler.registerInputProducer(K::AdvanceLimits),
        flow=scheduler.registerInputProducer(K::FlowControl);
    scheduler.setMaximumTimeStepNs(9'000'000);
    scheduler.setAdvanceLimitCallback([]{return std::optional<uint64_t>{1'000'000};});
    scheduler.setExactAdvanceLimitCallback([]{return std::optional<uint64_t>{5'000'000};});
    scheduler.setConsumerAdvanceLimitCallback([]{return std::optional<uint64_t>{4'000'000};});
    scheduler.setFlowControlCallback([]{return true;});
    auto probe=Scheduler::makeSettledTimer([&]{
        CHECK(cpu.publish(0,10'000'000) && memory.publish(0,10'000'000) && settle.publish(0,10'000'000) &&
              limits.publish(0,10'000'000) && flow.publish(0,10'000'000));
        auto window=scheduler.reserveExecutionWindow(10'000'000);
        CHECK(window && window.deadlineNs==4'000'000);window.lease.close();
    });
    scheduler.setTimer(probe,0,LockstepSync::Soft,1);scheduler.runUntil(10'000'000);

    Scheduler blocked(1,[]{return false;});blocked.setFlowControlCallback([]{return false;});
    auto refusedWindow=Scheduler::makeSettledTimer([&]{CHECK(!blocked.reserveExecutionWindow(100));});
    blocked.setTimer(refusedWindow,0,LockstepSync::Soft,1);blocked.runUntil(0);

    Scheduler ingressRace(1,[]{return false;});
    auto raceCpu=ingressRace.registerInputProducer(K::NativeCpu),raceMemory=ingressRace.registerInputProducer(K::BorrowedMemory);
    ingressRace.setExactAdvanceLimitCallback([&]{ingressRace.notifyAdvanceLimitChanged();ingressRace.notifyArtifactNews();return std::optional<uint64_t>{};});
    auto raceProbe=Scheduler::makeSettledTimer([&]{
        CHECK(raceCpu.publish(0,100) && raceMemory.publish(0,100));
        const auto raced=ingressRace.reserveExecutionWindow(100);
        CHECK(!raced && !raced.inputs.closed && raced.deadlineNs==0);
    });
    ingressRace.setTimer(raceProbe,0,LockstepSync::Soft,1);ingressRace.runUntil(0);

    Scheduler mutation(1,[]{return false;});
    auto mutationCpu=mutation.registerInputProducer(K::NativeCpu),mutationMemory=mutation.registerInputProducer(K::BorrowedMemory);
    std::atomic<bool> changed=false,entered=false;
    auto mutationProbe=Scheduler::makeSettledTimer([&]{
        CHECK(mutationCpu.publish(mutation.nowNs(),100) && mutationMemory.publish(mutation.nowNs(),100));
        auto mutationWindow=mutation.reserveExecutionWindow(90);CHECK(mutationWindow);
        std::thread writer([&]{entered.store(true,std::memory_order_release);mutation.mutateAdvanceLimit([&]{changed.store(true,std::memory_order_release);});});
        while(!entered.load(std::memory_order_acquire))std::this_thread::yield();
        while(!mutationWindow.lease.cancelled())std::this_thread::yield();
        CHECK(!changed.load(std::memory_order_acquire));
        mutationWindow.lease.close();writer.join();
    });
    mutation.setTimer(mutationProbe,0,LockstepSync::Soft,1);mutation.runUntil(100);
    CHECK(changed.load(std::memory_order_acquire));
    ++scenarios;
}
static void scenario(const std::string& mode) {
    Scheduler scheduler(1,[]{return false;});
    auto native=scheduler.registerInputProducer(K::NativeCpu),memory=scheduler.registerInputProducer(K::BorrowedMemory),
         settle=scheduler.registerInputProducer(K::Settle);
    InputDomain::Producer extra;
    unsigned beforeExecution=0;
    if(mode=="before-consumed")scheduler.setBeforeExecutionCallback([&]{++beforeExecution;});
    if(mode=="hook-missing")scheduler.setStableStepCallback([](uint64_t){});
    auto quiet=Scheduler::makeTimer([]{});scheduler.setTimer(quiet,70,LockstepSync::Quiet,1);
    unsigned rollbacks=0,commits=0;int value=7;uint64_t tokenValue=0;
    auto probe=Scheduler::makeSettledTimer([&] {
        CHECK(native.publish(10,100) && memory.publish(10,80) && settle.publish(10,90));
        if(mode=="unknown")extra=scheduler.registerInputProducer(K::OtherInput);
        if(mode=="missing")memory.close();
        if(mode=="stale")CHECK(memory.publish(9,80));
        if(mode=="future-stamp")CHECK(memory.publish(11,80));
        if(mode=="expired")CHECK(memory.publish(10,10));
        const auto token=scheduler.guardSpeculation([&]{value=7;++rollbacks;});tokenValue=token;
        if(mode=="no-ticket"){refused([&]{scheduler.speculationInputWindow(token,100);});return;}
        if(mode=="pre-ticket")CHECK(memory.invalidate());
        auto poll=scheduler.speculationPoll(token);
        if(mode=="pre-ticket"){
            CHECK(poll.cancelled());refused([&]{scheduler.reserveSpeculationAccess(token);});
            CHECK(scheduler.speculationFrontier(token,100).changes&Scheduler::SpeculationInputsChanged);return;
        }
        if(mode=="no-access"){refused([&]{scheduler.speculationInputWindow(token,100);});return;}
        scheduler.reserveSpeculationAccess(token);
        refused([&]{scheduler.speculationInputWindow(token+1,100);});
        refused([&]{scheduler.speculationInputWindow(token,9);});
        std::thread foreign([&]{refused([&]{scheduler.speculationInputWindow(token,100);});});foreign.join();
        const auto window=scheduler.speculationInputWindow(token,100);
        if(mode=="before-consumed")CHECK(beforeExecution==1 &&
            !(window.inputs.requiredKinds&InputDomain::bit(K::BeforeExecution)));
        const bool unavailable=mode=="unknown" || mode=="missing" || mode=="stale" || mode=="future-stamp" || mode=="expired" || mode=="hook-missing";
        CHECK(window.inputs.closed==!unavailable);
        if(unavailable){CHECK(window.inputs.deadlineNs==10);CHECK(!scheduler.commitSpeculationAt(token,10,[&]{++commits;return true;}));return;}
        CHECK(window.inputs.deadlineNs==70 && window.frontier.deadlineNs==70);
        CHECK(scheduler.speculationInputWindow(token,10000).frontier.deadlineNs==70);
        value=99;
        if(mode=="invalidate")CHECK(memory.invalidate());
        if(mode=="republish")CHECK(memory.publish(10,80));
        if(mode=="remove")memory.close();
        if(mode=="register")extra=scheduler.registerInputProducer(K::OtherInput);
        if(mode=="change") {std::thread writer([&]{CHECK(memory.invalidate());});writer.join();}
        const bool changed=mode!="commit" && mode!="abort" && mode!="before-consumed";
        CHECK(poll.cancelled()==changed);
        if(changed){const auto next=scheduler.speculationInputWindow(token,100);CHECK(!next.inputs.closed);
            CHECK(next.frontier.changes&Scheduler::SpeculationInputsChanged);}
        if(mode=="commit")CHECK(scheduler.commitSpeculationAt(token,10,[&]{++commits;return true;}));
        else if(changed)CHECK(!scheduler.commitSpeculationAt(token,10,[&]{++commits;return true;}));
        CHECK(scheduler.nowNs()==10);
    });
    scheduler.setTimer(probe,10,LockstepSync::Soft,1);scheduler.runUntil(10);
    if(mode=="before-consumed")CHECK(beforeExecution==1);
    CHECK(value==(mode=="commit"?99:7));CHECK(rollbacks==(mode=="commit"?0u:1u));CHECK(commits==(mode=="commit"?1u:0u));
    refused([&]{scheduler.speculationInputWindow(tokenValue,100);});++scenarios;
}
static void hooks() {
    for(unsigned replace=0;replace<15;++replace){
        Scheduler s(1,[]{return false;});
        s.setTimeStepCallbacks([](uint64_t,uint64_t){},[](uint64_t,uint64_t,bool){return Scheduler::TimeStepDecision{};});
        s.setStableStepCallback([](uint64_t){});s.setAcceptedInputsCallback([](uint64_t){});
        s.setRestCallback([]{});s.setCommandDrainCallback([]{});s.setCommandPendingCallback([]{return false;});
        s.setAdvanceLimitCallback([]{return std::optional<uint64_t>{};});s.setExactAdvanceLimitCallback([]{return std::optional<uint64_t>{};});
        s.setConsumerAdvanceLimitCallback([]{return std::optional<uint64_t>{};});s.setBeforeExecutionCallback([]{});
        s.setTimeSettledCallback([](uint64_t,uint64_t,uint64_t){});s.setFlowControlCallback([]{return true;});
        Scheduler::ArtifactPort artifact;artifact.news=[]{return false;};s.setArtifactPort(std::move(artifact));
        std::vector<InputDomain::Producer> sources;
        for(unsigned bit=0;bit<14;++bit){sources.push_back(s.registerInputProducer(static_cast<K>(1u<<bit)));CHECK(sources.back().publish(0,100));}
        auto probe=Scheduler::makeSettledTimer([&]{
            const auto token=s.guardSpeculation([]{});auto poll=s.speculationPoll(token);s.reserveSpeculationAccess(token);
            const auto window=s.speculationInputWindow(token,100);
            const uint32_t lifecycle=InputDomain::bit(InputDomain::Kind::BeforeExecution)|
                InputDomain::bit(InputDomain::Kind::Rest);
            CHECK(window.inputs.closed && window.inputs.requiredKinds==(((1u<<14)-1)&~lifecycle));
            switch(replace){
            case 0:s.setTimeStepCallbacks({},{});break;
            case 1:s.setStableStepCallback([](uint64_t){});break;
            case 2:s.setAcceptedInputsCallback([](uint64_t){});break;
            case 3:s.setRestCallback([]{});break;
            case 4:s.setCommandDrainCallback([]{});break;
            case 5:s.setCommandPendingCallback([]{return false;});break;
            case 6:s.setAdvanceLimitCallback([]{return std::optional<uint64_t>{};});break;
            case 7:s.setExactAdvanceLimitCallback([]{return std::optional<uint64_t>{};});break;
            case 8:s.setConsumerAdvanceLimitCallback([]{return std::optional<uint64_t>{};});break;
            case 9:s.setBeforeExecutionCallback([]{});break;
            case 10:s.setTimeSettledCallback([](uint64_t,uint64_t,uint64_t){});break;
            case 11:s.setArtifactPort({});break;
            case 12:s.setFlowControlCallback([]{return true;});break;
            case 13:CHECK(sources[0].publish(0,100));break;
            case 14:CHECK(sources[1].invalidate());break;
            }
            CHECK(poll.cancelled());CHECK(!s.speculationInputWindow(token,100).inputs.closed);
        });s.setTimer(probe,0,LockstepSync::Soft,1);s.runUntil(0);++scenarios;
    }
}
static void sourceRaces() {
    for(unsigned iteration=0;iteration<200;++iteration){
        Scheduler s(1,[]{return false;});auto n=s.registerInputProducer(K::NativeCpu),m=s.registerInputProducer(K::BorrowedMemory),v=s.registerInputProducer(K::Settle);
        CHECK(n.publish(0,100) && m.publish(0,100) && v.publish(0,100));unsigned restored=0,committed=0;
        auto probe=Scheduler::makeSettledTimer([&]{
            const auto token=s.guardSpeculation([&]{++restored;});auto poll=s.speculationPoll(token);s.reserveSpeculationAccess(token);
            CHECK(s.speculationInputWindow(token,100).inputs.closed);
            std::atomic<bool> go=false;
            std::thread writer([&]{while(!go.load(std::memory_order_acquire))std::this_thread::yield();CHECK(m.invalidate());});
            go.store(true,std::memory_order_release);
            const bool accepted=s.commitSpeculationAt(token,0,[&]{++committed;return true;});writer.join();
            CHECK(poll.cancelled());if(!accepted)s.rollbackSpeculation(token);
            CHECK(committed==(accepted?1u:0u));
        });s.setTimer(probe,0,LockstepSync::Soft,1);s.runUntil(0);CHECK(restored+committed==1);
    }
}
static void acceptedPublication() {
    Scheduler s(1,[]{return false;});auto n=s.registerInputProducer(K::NativeCpu),m=s.registerInputProducer(K::BorrowedMemory),
        settle=s.registerInputProducer(K::Settle),accepted=s.registerInputProducer(K::AcceptedInputs);
    unsigned publications=0;
    s.setAcceptedInputsCallback([&](uint64_t at){
        CHECK(n.publish(at,100) && m.publish(at,100) && settle.publish(at,100) && accepted.publish(at,100));++publications;
    });
    auto probe=Scheduler::makeSettledTimer([&]{
        const auto token=s.guardSpeculation([]{});(void)s.speculationPoll(token);s.reserveSpeculationAccess(token);
        CHECK(s.speculationInputWindow(token,100).inputs.closed);
    });s.setTimer(probe,0,LockstepSync::Soft,1);s.runUntil(0);CHECK(publications>0);++scenarios;
}
int main(){
    ledger();
    executionLease();
    schedulerExecutionWindow();
    scheduleAtLeaseIngress();
    schedulerLimitWindow();
    for(const auto* mode:{"commit","abort","unknown","missing","stale","future-stamp","expired","invalidate","republish","remove","register","change","no-ticket","no-access","pre-ticket","hook-missing","before-consumed"})scenario(mode);
    hooks();sourceRaces();acceptedPublication();
    std::printf("Scheduler input domain passed: scenarios=%u sourceRaces=200 futureTimeAccepted=0\n",scenarios);
}
