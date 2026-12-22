// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32UsartAdapter.hpp"
#include "mcu/lqemu/CheckedMemoryBus.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
struct State {
    CheckedMemoryBus bus;simulation::Scheduler* scheduler=nullptr;
    bool skip=false,stop=false;unsigned commands=0,bindings=0,releases=0,drained=0;
    std::vector<std::pair<unsigned,uint64_t>> events;
    std::vector<CheckedMemoryRange> invalidations;
};
class Module final:public QemuModule {
    std::unique_ptr<QemuModule> m_inner;std::shared_ptr<State> m_state;
public:
    Module(std::unique_ptr<QemuModule> p,std::shared_ptr<State> s):QemuModule(p->kind(),p->index(),p->memStart(),p->memEnd()),m_inner(std::move(p)),m_state(std::move(s)){}
    void reset() override {m_inner->reset();}
    void writeRegister(uint64_t a,uint64_t v) override {m_inner->writeRegister(a,v);}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {
        m_inner->writeRegisterAt(a,v,at);if(a!=memStart()+24)return;
        auto& s=*m_state;uint32_t value=0;CHECK(s.scheduler->isCurrentThreadWorker());
        if(v==1){CHECK(s.bus.read(0x20001000,2,value)==LQ_MEM_OK && value==0x2001);CHECK(s.bus.write(0x20001000,2,0x2007)==LQ_MEM_OK);
            CHECK(s.bus.read(0x21001000,2,value)==LQ_MEM_OK && value==0x2007);if(s.stop)s.scheduler->pause();}
        else if(v==2){CHECK(s.bus.read(0x20002000,4,value)==LQ_MEM_OK && value==0x11223344);CHECK(s.bus.write(0x20002004,4,value)==LQ_MEM_OK);}
        else if(v==4){CHECK(s.bus.write(0x08000000,4,0)==LQ_MEM_DENIED);CHECK(s.bus.read(0x08000000,4,value)==LQ_MEM_OK && value==0x2001f000);
            value=123;CHECK(s.bus.read(0x40020000,4,value)==LQ_MEM_UNMAPPED && value==123);}
        else CHECK(false);
        ++s.commands;s.events.emplace_back(static_cast<unsigned>(v),at);
    }
    uint64_t readRegister(uint64_t a) override {return m_inner->readRegister(a);}
    bool isOutputEnabled(uint32_t bit) const override {return m_inner->isOutputEnabled(bit);}
    bool outputLevel(uint32_t bit) const override {return m_inner->outputLevel(bit);}
    PullState pullState(uint32_t bit) const override {return m_inner->pullState(bit);}
    void setInputLevel(uint32_t bit,bool high) override {m_inner->setInputLevel(bit,high);}
};
class Adapter final:public IMcuAdapter,public CheckedClockSource,public CheckedIrqSource,public CheckedAcceptedInputs,public CheckedMemorySource {
    std::unique_ptr<IMcuAdapter> m_inner;std::shared_ptr<State> m_state;
    CheckedClockSource* clock() const {return dynamic_cast<CheckedClockSource*>(m_inner.get());}
public:
    Adapter(std::span<const uint8_t> descriptor,std::shared_ptr<State> s):m_inner(makeCheckedStm32UsartAdapter(descriptor)),m_state(std::move(s)){}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view p) const override {return m_inner->buildLaunchArgs(p);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {auto out=m_inner->createModules();for(auto& m:out)if(m->kind()==ModuleKind::Gpio && m->index()==0)m=std::make_unique<Module>(std::move(m),m_state);return out;}
    bool requiresCheckedClock() const override {return true;}
    void startClock(uint64_t at) override {clock()->startClock(at);}
    bool clockBoundaryPending() const override {return clock()->clockBoundaryPending();}
    std::optional<Request> prepareClock(uint64_t at) override {return clock()->prepareClock(at);}
    void finishClock(uint64_t token,bool success) override {clock()->finishClock(token,success);}
    void stopClock() override {clock()->stopClock();}
    bool usesAcceptedInputs() const override {return true;}
    bool acceptInputs(uint64_t at) override {return dynamic_cast<CheckedAcceptedInputs*>(m_inner.get())->acceptInputs(at);}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {return dynamic_cast<CheckedIrqSource*>(m_inner.get())->sampleCheckedIrqs(at);}
    void bindCheckedMemory(std::span<const CheckedMemoryRegion> regions) override {m_state->bus.bind(regions);++m_state->bindings;}
    std::vector<CheckedMemoryRange> takeCheckedMemoryWrites() override {auto writes=m_state->bus.takeWrites();m_state->drained+=static_cast<unsigned>(writes.size());m_state->invalidations.insert(m_state->invalidations.end(),writes.begin(),writes.end());return m_state->skip?std::vector<CheckedMemoryRange>{}:std::move(writes);}
    void releaseCheckedMemory() noexcept override {m_state->bus.release();++m_state->releases;}
};
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==7);const std::wstring mode=argv[6];const uint64_t origin=std::stoull(argv[5]);
        const char* env=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=mode==L"unsupported" || !env || std::string(env)!="rational";
        mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);
        uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        {auto it=std::find_if(image.memory.begin(),image.memory.end(),[](const auto& m){return m.base==0x20000000;});CHECK(it!=image.memory.end());ram=static_cast<uint8_t*>(it->host);lease=it->owner;
            auto alias=*it;alias.base=mode==L"bad-bind"?it->base:0x21000000;alias.access=5;image.memory.push_back(std::move(alias));}
        auto word=[&](unsigned at){uint32_t value;std::memcpy(&value,ram+at,4);return value;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);auto state=std::make_shared<State>();state->scheduler=&session.scheduler();state->skip=mode==L"omit-invalidate";state->stop=mode==L"stop";
        session.components().registerFactory("memory",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<Adapter>(image.descriptor,state),session.scheduler());});
        const auto chip=session.addComponent("memory",{});auto* component=session.mcuComponentForTesting(chip);
        session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
        bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::exception&){refused=true;}
        if(mode==L"bad-bind" || unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired() && !state->bus.bound() && state->releases);
            std::cout<<(mode==L"bad-bind"?"Checked peripheral memory: binding=refused native=unstarted leases=retired\n":"Checked peripheral memory: startup=unsupported leases=retired\n");return 0;}
        CHECK(!refused);session.scheduler().scheduleAt(origin+20000,[&]{session.scheduler().pause();});session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
        session.scheduler().submitOwnerTask([&]{
            if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
            CHECK(state->bindings==1 && state->bus.bound() && !lease.expired() && word(0)==1 && word(4)==1);
            if(state->stop){CHECK(state->commands==1 && !state->drained && !word(20));component->stopFirmware();CHECK(!state->bus.bound() && lease.expired());return;}
            CHECK(state->commands==3 && word(20)==0x5a && word(16)==0x11223344 && state->drained==4);
            const unsigned expected=state->skip?1:7;CHECK(word(8)==expected && word(12)==expected);
            std::cout<<"memoryRam=";for(unsigned i=0;i<6;++i)std::cout<<word(i*4)<<",";
            std::cout<<"\nmemoryEvents=";for(const auto& [command,at]:state->events)std::cout<<command<<"@"<<at-origin<<",";
            std::cout<<"\nmemoryInvalidations=";for(const auto& r:state->invalidations)std::cout<<r.address<<":"<<r.size<<",";std::cout<<"\n";
        }).get();
        if(state->stop){session.scheduler().resume();paused();session.scheduler().submitOwnerTask([&]{CHECK(state->commands==1 && !state->drained && !state->bus.bound() && lease.expired());}).get();}
        session.stopSimulation();CHECK(!state->bus.bound() && lease.expired() && state->releases);
        uint32_t value=123;CHECK(state->bus.read(0x20000000,4,value)==LQ_MEM_UNMAPPED && value==123);
        std::cout<<"Checked peripheral memory: shared=1 aliases=1 code="<<(state->skip?"stale-control":state->stop?"cancelled":"coherent")<<" leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
