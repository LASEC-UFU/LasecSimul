// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulation/Scheduler.hpp"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
using namespace lasecsimul::simulation;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"borrowed access line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
int main(){try{
    Scheduler::AcceptedAccessView retired;
    unsigned scenarios=0;
    for(unsigned mode=0;mode<6;++mode){
        Scheduler scheduler(1,[]{return false;});auto view=scheduler.acceptedAccessView();retired=view;
        CHECK(view.available());unsigned restores=0,commits=0;uint64_t active=0;
        auto event=Scheduler::makeSettledTimer([&]{
            active=scheduler.guardSpeculation([&]{
                CHECK(!view.available());++restores;
                if(mode==2 && restores==1)throw std::runtime_error("injected restore failure");
            });
            (void)scheduler.speculationPoll(active);CHECK(view.available());
            scheduler.reserveSpeculationAccess(active);CHECK(!view.available());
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
        CHECK(view.available() && restores==(mode==1?0u:mode==2?2u:1u));++scenarios;
    }
    CHECK(!retired.available() && !Scheduler::AcceptedAccessView{}.available());
    std::printf("Borrowed access passed: scenarios=%u failedRestoreClosed=1 lifetime=1\n",scenarios);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
