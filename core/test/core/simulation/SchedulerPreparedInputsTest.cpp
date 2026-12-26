// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include "mcu/lqemu/CheckedPeripheralAccess.hpp"
#include <cstdio>
#include <cstdlib>
using namespace lasecsimul::simulation;
using lasecsimul::mcu::lqemu::CheckedPeripheralGuard;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"prepared inputs line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
template<class F> static void refused(F call){bool failed=false;try{call();}catch(const std::logic_error&){failed=true;}CHECK(failed);}
int main(){try{
    unsigned scenarios=0;
    for(unsigned mode=0;mode<6;++mode){
        Scheduler scheduler(1,[]{return false;});using K=InputDomain::Kind;
        auto cpu=scheduler.registerInputProducer(K::NativeCpu),memory=scheduler.registerInputProducer(K::BorrowedMemory),
            settle=scheduler.registerInputProducer(K::Settle),inputs=scheduler.registerInputProducer(K::AcceptedInputs);
        CHECK(cpu.publish(0,200) && memory.publish(0,200) && settle.publish(0,200));
        scheduler.setAcceptedInputsCallback([](uint64_t){});
        unsigned prepared=0,restored=0,mutations=0;uint64_t active=0;
        const auto prepare=[&](uint64_t at){CHECK(at==0);++prepared;CHECK(inputs.invalidate());
            if(mode==1 && prepared==1)throw std::runtime_error("injected preparation failure");
            if(mode!=2)CHECK(inputs.publish(at,100));
        };scheduler.setSpeculationInputsCallback(prepare);
        refused([&]{(void)scheduler.guardSpeculation([]{});});CHECK(!prepared);
        CheckedPeripheralGuard access;CHECK(access.bind(scheduler.acceptedAccessView(),[&]{return inputs.invalidate();}));
        CHECK(!access.bind(scheduler.acceptedAccessView(),[&]{return inputs.invalidate();}));
        auto event=Scheduler::makeSettledTimer([&]{
            if(mode==1){bool failed=false;try{(void)scheduler.guardSpeculation([]{});}catch(const std::runtime_error&){failed=true;}CHECK(failed && prepared==1);}
            active=scheduler.guardSpeculation([&]{CHECK(!scheduler.acceptedAccessView().available());++restored;
                if(mode==3 && restored==1)throw std::runtime_error("injected prepared restore failure");});
            auto poll=scheduler.speculationPoll(active);CHECK(!poll.cancelled());scheduler.reserveSpeculationAccess(active);
            const auto window=scheduler.speculationInputWindow(active,150);
            CHECK(window.inputs.closed==(mode!=2));if(mode!=2)CHECK(window.inputs.deadlineNs==100);
            const auto before=prepared;
            std::thread foreign([&]{refused([&]{(void)scheduler.guardSpeculation([]{});});});foreign.join();
            refused([&]{(void)scheduler.guardSpeculation([]{});});CHECK(prepared==before);
            if(mode==4)refused([&]{access.release();});
            else refused([&]{access.beforeMutation();++mutations;});
            CHECK(!mutations && poll.cancelled());
        });scheduler.setTimer(event,0,LockstepSync::Soft,1);
        bool failed=false;try{scheduler.runUntil(0);}catch(const std::runtime_error&){failed=true;}
        CHECK(failed==(mode==3));if(failed){refused([&]{access.beforeMutation();});scheduler.rollbackSpeculation(active);}
        CHECK(scheduler.acceptedAccessView().available() && !mutations && restored==(failed?2u:1u));
        CHECK(prepared==(mode==1?2u:1u));access.beforeMutation();++mutations;CHECK(mutations==1);access.release();++scenarios;
    }
    {
        auto scheduler=std::make_unique<Scheduler>(1,[]{return false;});
        auto source=scheduler->registerInputProducer(InputDomain::Kind::AcceptedInputs);
        CheckedPeripheralGuard access;CHECK(access.bind(scheduler->acceptedAccessView(),[&]{return source.invalidate();}));
        scheduler.reset();refused([&]{access.beforeMutation();});access.release();++scenarios;
    }
    std::printf("Prepared inputs passed: scenarios=%u preparationBeforeFence=1 failedPreparationReusable=1 refusedMutation=1 failedRestoreClosed=1 nativeCalls=0 futureTimeAccepted=0\n",scenarios);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
