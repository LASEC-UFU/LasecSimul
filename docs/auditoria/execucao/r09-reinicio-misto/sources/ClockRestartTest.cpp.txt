// SPDX-License-Identifier: GPL-3.0-or-later
#include "components/sources/Clock.hpp"
#include <iostream>
#include <stdexcept>
using namespace lasecsimul;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while (0)
struct Matrix final : MnaMatrixView {
    void addConductance(const Pin&,const Pin&,double) override {}
    void addCurrent(const Pin&,const Pin&,double) override {}
    void addVoltageSource(const Pin&,const Pin&,double) override {}
    void addConductanceToGround(const Pin&,double) override {}
    void addCurrentToGround(const Pin&,double) override {}
    double getNodeVoltage(const Pin&) const override {return 0;}
    double getBranchCurrent() const override {return 0;}
};
static bool level(const components::Clock& clock) {
    uint8_t state=99;CHECK(clock.getState(&state,1)==1);return state!=0;
}
template<class Clock> static void executionHook(Clock& clock) {
    if constexpr(requires(Clock& c){c.onExecutionStart();})clock.onExecutionStart();
}
int main(){try{
    simulation::Scheduler* active=nullptr;
    simulation::Scheduler scheduler(4,[&]{active->dirtySet().clear();return false;});active=&scheduler;Matrix matrix;
    components::Clock clock(scheduler,Pin{"out"},5,1000,true);clock.onAssignedIndex(0);
    auto stamp=[&]{scheduler.synchronized([&]{clock.stamp(matrix);});};
    CHECK(scheduler.pendingEventCount()==1);stamp();stamp();CHECK(scheduler.pendingEventCount()==1);
    scheduler.runUntil(600000);CHECK(level(clock));
    for(unsigned epoch=0;epoch<20;++epoch){
        const bool old=level(clock);scheduler.reset();CHECK(scheduler.pendingEventCount()==0);
        stamp();stamp();CHECK(scheduler.pendingEventCount()==1);
        scheduler.runUntil(499999);CHECK(level(clock)==old);
        scheduler.runUntil(500000);CHECK(level(clock)!=old);
        CHECK(scheduler.pendingEventCount()==1);
    }
    scheduler.reset();const bool old=level(clock);executionHook(clock);
    CHECK(level(clock)==old);stamp();CHECK(scheduler.pendingEventCount()==1);
    // A pause or repeated Start must not duplicate a queued edge.
    executionHook(clock);stamp();CHECK(scheduler.pendingEventCount()==1);
    scheduler.runUntil(250000);executionHook(clock);stamp();
    scheduler.runUntil(499999);CHECK(level(clock)==old);
    scheduler.runUntil(500000);CHECK(level(clock)!=old);
    clock.setRunning(false);scheduler.runUntil(1000000);
    const bool stopped=level(clock);scheduler.reset();executionHook(clock);stamp();
    CHECK(scheduler.pendingEventCount()==0);scheduler.runUntil(1000000);CHECK(level(clock)==stopped);
    clock.setRunning(true);executionHook(clock);stamp();CHECK(scheduler.pendingEventCount()==1);
    scheduler.runUntil(1500000);CHECK(level(clock)!=stopped);
    scheduler.reset();
    std::cout<<"ClockRestart epochs=20 exactEdge=500000 retainedState=1 stopped=1 noDuplicates=1\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
