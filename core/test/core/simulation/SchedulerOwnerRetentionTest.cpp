// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <thread>
using lasecsimul::simulation::Scheduler;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void finish(std::future<void> future){CHECK(future.wait_for(std::chrono::seconds(2))==std::future_status::ready);future.get();}
int main(){try{
    std::atomic<bool> pending{false},commandOnOwner{false};std::promise<void> command;auto commandDone=command.get_future();
    Scheduler scheduler(1,[]{return false;});std::atomic<unsigned> starts{0},events{0};
    scheduler.setBeforeExecutionCallback([&]{if(scheduler.hasOwnerWorker())CHECK(scheduler.isCurrentThreadWorker());++starts;});
    scheduler.setCommandPendingCallback([&]{return pending.load();});
    scheduler.setCommandDrainCallback([&]{if(pending.exchange(false)){commandOnOwner=scheduler.isCurrentThreadWorker();command.set_value();}});
    scheduler.pause();scheduler.start();std::thread::id owner;
    finish(scheduler.submitOwnerTask([&]{owner=std::this_thread::get_id();CHECK(scheduler.isCurrentThreadWorker());}));
    std::promise<void> first;auto firstDone=first.get_future();
    scheduler.scheduleAt(10,[&]{++events;scheduler.pause();first.set_value();});scheduler.resume();finish(std::move(firstDone));
    scheduler.scheduleAt(1000,[&]{events+=100;});
    finish(scheduler.submitOwnerTask([&]{scheduler.parkOwnerAndReset();}));
    CHECK(!scheduler.isRunning() && scheduler.hasOwnerWorker() && !scheduler.isPaused());
    CHECK(scheduler.nowNs()==0 && scheduler.pendingEventCount()==0 && !scheduler.realTimeScheduleNs());
    bool refused=false;try{scheduler.parkOwnerAndReset();}catch(const std::runtime_error&){refused=true;}CHECK(refused);
    pending=true;scheduler.notifyCommandPending();finish(std::move(commandDone));CHECK(commandOnOwner && events==1);
    std::promise<void> held;auto heldDone=held.get_future();
    scheduler.scheduleAt(20,[&]{++events;scheduler.pause();held.set_value();});
    CHECK(heldDone.wait_for(std::chrono::milliseconds(15))==std::future_status::timeout);
    CHECK(scheduler.nowNs()==0 && events==1);
    scheduler.setFailNextStartForTesting(true);refused=false;try{scheduler.start();}catch(const std::runtime_error&){refused=true;}
    CHECK(refused && !scheduler.isRunning() && scheduler.hasOwnerWorker() && starts==1);
    scheduler.pause();scheduler.start();CHECK(scheduler.isRunning() && scheduler.isPaused() && starts==2);
    finish(scheduler.submitOwnerTask([&]{CHECK(std::this_thread::get_id()==owner);}));
    scheduler.resume();finish(std::move(heldDone));CHECK(events==2 && scheduler.nowNs()==20);
    finish(scheduler.submitOwnerTask([&]{scheduler.parkOwnerAndReset();}));
    std::thread::id stepOwner;scheduler.scheduleAt(7,[&]{stepOwner=std::this_thread::get_id();++events;});
    scheduler.runUntil(7);CHECK(stepOwner==owner && events==3 && scheduler.nowNs()==7 && !scheduler.isRunning() && starts==3);
    scheduler.start();scheduler.pause();CHECK(starts==4 && scheduler.isRunning());
    finish(scheduler.submitOwnerTask([&]{CHECK(std::this_thread::get_id()==owner);scheduler.parkOwnerAndReset();}));
    scheduler.stop();CHECK(!scheduler.hasOwnerWorker() && !scheduler.isRunning() && !scheduler.isCurrentThreadWorker());
    scheduler.setCommandDrainCallback({});scheduler.setCommandPendingCallback({});
    // A user pause must break a non-convergent solve before the owner task can
    // park/reset it. No hard thread termination or fake convergence is used.
    Scheduler* feedbackPtr=nullptr;std::atomic<bool> entered{false};
    Scheduler feedback(1,[&]{entered=true;feedbackPtr->dirtySet().clear();feedbackPtr->dirtySet().insert(0);return true;});feedbackPtr=&feedback;
    feedback.markDirty(0);feedback.start();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!entered.load()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}
    feedback.pause();finish(feedback.submitOwnerTask([&]{feedback.parkOwnerAndReset();}));
    CHECK(!feedback.isRunning() && feedback.hasOwnerWorker() && feedback.dirtyCount()==0 && feedback.nowNs()==0);feedback.stop();
    // An owner request created by an event must preempt the rest of a long
    // runUntil horizon, before a later virtual-time event can be consumed.
    Scheduler boundary(1,[]{return false;});boundary.setMaximumTimeStepNs(1000);boundary.pause();boundary.start();
    std::promise<void> boundaryDone;auto ready=boundaryDone.get_future();std::atomic<bool> late{false};uint64_t admittedAt=0;
    boundary.scheduleAt(10,[&]{(void)boundary.submitOwnerTask([&]{admittedAt=boundary.nowNs();boundary.pause();boundaryDone.set_value();});});
    boundary.scheduleAt(100,[&]{late=true;});boundary.resume();finish(std::move(ready));
    CHECK(admittedAt==10 && !late);boundary.stop();
    std::cout<<"Scheduler resident owner: identity=stable commands=drained events=held stale=cleared startFailure=parked explicitStep=owner nonconvergent=paused hardStop=joined\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
