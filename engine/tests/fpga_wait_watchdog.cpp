// SPDX-License-Identifier: GPL-3.0-or-later
#include "fpga/FpgaComponent.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::fpga;
#define CHECK(x) do{if(!(x))throw std::runtime_error(#x);}while(false)
struct State {unsigned polls=0,waits=0,stops=0;bool running=false;uint64_t target=0;};
class Backend final:public RtlBackend {
    std::shared_ptr<State> s;std::string mode;
public:
    Backend(std::shared_ptr<State> state,std::string kind):s(std::move(state)),mode(std::move(kind)){}
    RtlCompileResult compile(const RtlCompileRequest&)override{return {true,{}};}
    void start()override{s->running=true;}
    void stop()override{s->running=false;++s->stops;}
    bool isRunning()const override{return s->running;}
    bool peerReady()const override{return s->running;}
    void requestAdvanceTo(uint64_t at,std::span<const GhdlChangeEntry>)override{
        s->target=at;if(mode=="dead")s->running=false;if(mode=="throws")throw std::runtime_error("deliberate backend refusal");}
    GhdlAdvanceReply pollReply()override{
        ++s->polls;GhdlAdvanceReply r;r.reachedTimeNs=s->target;
        r.ready=mode=="ready" || mode=="overflow" || (mode=="delayed" && s->polls>=4);r.overflow=mode=="overflow";return r;}
    std::string logs()const override{return {};}
    void waitForReply()override{++s->waits;std::this_thread::sleep_for(std::chrono::milliseconds(1));}
};
int wmain(){try{
    for(const std::string mode:{"ready","delayed","timeout","dead","throws","overflow"}){
        std::cout<<"FPGA_WAIT_CASE "<<mode<<'\n';
        simulation::Scheduler scheduler(1,[]{return false;});auto state=std::make_shared<State>();FpgaComponentConfig config;
        config.advanceTimeout=std::chrono::milliseconds(mode=="timeout"?20:500);
        FpgaComponent component(scheduler,std::make_unique<Backend>(state,mode),config);component.start();
        const auto start=std::chrono::steady_clock::now();component.advanceLockstep(0,10);
        CHECK(std::chrono::steady_clock::now()-start<std::chrono::seconds(2));
        if(mode=="ready" || mode=="delayed"){
            CHECK(component.health()==PluginHealthStatus::Ok && state->running && state->target==10);
            CHECK(mode=="ready" ? state->waits==0 : state->waits==3);
        }else{
            CHECK(component.health()==PluginHealthStatus::Faulted && !state->running && state->stops==1);
            if(mode=="timeout")CHECK(state->waits>0);
            const auto polls=state->polls,waits=state->waits;component.advanceLockstep(10,20);CHECK(state->polls==polls && state->waits==waits);
        }
    }
    std::cout<<"FPGA_WAIT_WATCHDOG modes=6 delayedWaitExercised=1 timeout=1 dead=1 overflow=1 refusal=1 faultIsTerminal=1\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
