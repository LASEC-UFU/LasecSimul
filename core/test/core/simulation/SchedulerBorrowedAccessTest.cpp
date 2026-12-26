// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
using namespace lasecsimul::simulation;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"borrowed access line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
int main(){try{
    Scheduler::AcceptedAccessView retired;
    AcceptedAccessPermit stale;
    unsigned scenarios=0;
    for(unsigned mode=0;mode<6;++mode){
        Scheduler scheduler(1,[]{return false;});auto view=scheduler.acceptedAccessView();retired=view;
        Scheduler other(1,[]{return false;});
        auto input=scheduler.registerInputProducer(InputDomain::Kind::NativeCpu);
        AcceptedAccessPermit permit;
        CHECK(view.available());unsigned restores=0,commits=0;uint64_t active=0;
        auto event=Scheduler::makeSettledTimer([&]{
            active=scheduler.guardSpeculation([&]{
                CHECK(!view.available() && permit.allows(view));++restores;
                if(mode==2 && restores==1)throw std::runtime_error("injected restore failure");
            });
            (void)scheduler.speculationPoll(active);CHECK(view.available());
            bool refused=false;try{(void)scheduler.speculationAccessPermit(active);}catch(const std::logic_error&){refused=true;}CHECK(refused);
            scheduler.reserveSpeculationAccess(active);CHECK(!view.available());
            permit=scheduler.speculationAccessPermit(active);stale=permit;
            CHECK(permit.allows(view) && !permit.allows(other.acceptedAccessView()));
            CHECK(!AcceptedAccessPermit{}.allows(view));
            bool foreign=true;std::thread thread([&]{foreign=permit.allows(view);});thread.join();CHECK(!foreign);
            if(mode==0){CHECK(input.invalidate());CHECK(permit.allows(view));
                refused=false;try{(void)scheduler.speculationAccessPermit(active);}catch(const std::logic_error&){refused=true;}CHECK(refused);}
            if(mode==1 || mode==3 || mode==4){
                const auto participant=[&]{CHECK(!view.available());++commits;
                    if(mode==4)throw std::runtime_error("injected participant failure");return mode==1;};
                try{CHECK(scheduler.commitSpeculationAt(active,0,participant)==(mode==1));}
                catch(const std::runtime_error&){CHECK(mode==4);}
                CHECK(view.available()==(mode==1));
            }
            if(mode==5){scheduler.rollbackSpeculation(active);CHECK(view.available());}
        });scheduler.setTimer(event,0,LockstepSync::Soft,1);
        bool failed=false;try{scheduler.runUntil(0);}catch(const std::runtime_error&){failed=true;}
        CHECK(failed==(mode==2));
        if(failed){CHECK(!view.available());scheduler.rollbackSpeculation(active);}
        CHECK(view.available() && !permit.allows(view) && restores==(mode==1?0u:mode==2?2u:1u));
        auto next=Scheduler::makeSettledTimer([&]{
            auto token=scheduler.guardSpeculation([]{});(void)scheduler.speculationPoll(token);
            scheduler.reserveSpeculationAccess(token);CHECK(!permit.allows(view));
            CHECK(scheduler.speculationAccessPermit(token).allows(view));
        });scheduler.setTimer(next,0,LockstepSync::Soft,2);scheduler.runUntil(0);++scenarios;
    }
    CHECK(!retired.available() && retired.retired() && !stale.allows(retired) && !Scheduler::AcceptedAccessView{}.available());
    std::printf("Borrowed access passed: scenarios=%u failedRestoreClosed=1 lifetime=1\n",scenarios);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
