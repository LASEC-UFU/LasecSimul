// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32DmaAdapter.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedMemorySource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
struct State {simulation::Scheduler* scheduler=nullptr;bool stop=false,paused=false,bound=false;unsigned invalidated=0,releases=0;
    std::vector<std::pair<uint64_t,CheckedIrqSource::CheckedIrq>> irqs;std::vector<std::array<uint64_t,6>> programs;std::vector<std::pair<uint64_t,uint64_t>> clocks;};
class Module final:public QemuModule,public CheckedTimedModule {
    std::unique_ptr<QemuModule> m_inner;std::shared_ptr<State> m_state;
public:
    Module(std::unique_ptr<QemuModule> p,std::shared_ptr<State> s):QemuModule(p->kind(),p->index(),p->memStart(),p->memEnd()),m_inner(std::move(p)),m_state(std::move(s)){}
    void reset() override {m_inner->reset();}
    uint64_t readRegister(uint64_t a) override {return m_inner->readRegister(a);}
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {auto* timed=dynamic_cast<CheckedTimedModule*>(m_inner.get());return timed?timed->readCheckedAt(a,at):m_inner->readRegister(a);}
    void writeRegister(uint64_t a,uint64_t v) override {m_inner->writeRegister(a,v);}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {m_inner->writeRegisterAt(a,v,at);
        if(kind()==ModuleKind::Dma && a>=memStart()+16 && (a-memStart()-16)%24==0 && (v&1)){
            m_state->programs.push_back({at,v,readCheckedAt(a+4,at),readCheckedAt(a+8,at),readCheckedAt(a+12,at),readCheckedAt(a+20,at)});
        }
        if(kind()==ModuleKind::Reset && a==memStart()+8)m_state->clocks.emplace_back(at,v);
    }
    uint64_t nextWakeupDelayNs(uint64_t at) const override {return m_inner->nextWakeupDelayNs(at);}
    void onWakeup(uint64_t at) override {m_inner->onWakeup(at);}
};
class Adapter final:public IMcuAdapter,public CheckedClockSource,public CheckedIrqSource,public CheckedAcceptedInputs,public CheckedMemorySource {
    std::unique_ptr<IMcuAdapter> m_inner;std::shared_ptr<State> m_state;
    CheckedClockSource* clock() const {return dynamic_cast<CheckedClockSource*>(m_inner.get());}
    CheckedMemorySource* memory() const {return dynamic_cast<CheckedMemorySource*>(m_inner.get());}
public:
    Adapter(std::span<const uint8_t> descriptor,std::shared_ptr<State> s):m_inner(makeCheckedStm32DmaAdapter(descriptor)),m_state(std::move(s)){}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view p) const override {return m_inner->buildLaunchArgs(p);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {auto modules=m_inner->createModules();for(auto& p:modules)if(p->kind()==ModuleKind::Dma || p->kind()==ModuleKind::Reset)p=std::make_unique<Module>(std::move(p),m_state);return modules;}
    bool requiresCheckedClock() const override {return true;}
    void startClock(uint64_t at) override {clock()->startClock(at);}
    bool clockBoundaryPending() const override {return clock()->clockBoundaryPending();}
    std::optional<Request> prepareClock(uint64_t at) override {return clock()->prepareClock(at);}
    void finishClock(uint64_t token,bool success) override {clock()->finishClock(token,success);}
    void stopClock() override {clock()->stopClock();}
    bool usesAcceptedInputs() const override {return true;}
    bool acceptInputs(uint64_t at) override {return dynamic_cast<CheckedAcceptedInputs*>(m_inner.get())->acceptInputs(at);}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {auto changes=dynamic_cast<CheckedIrqSource*>(m_inner.get())->sampleCheckedIrqs(at);for(const auto& c:changes)m_state->irqs.emplace_back(at,c);return changes;}
    void bindCheckedMemory(std::span<const CheckedMemoryRegion> regions) override {memory()->bindCheckedMemory(regions);m_state->bound=true;}
    bool setCheckedMemoryAccessGuard(AccessGuard guard) override {return memory()->setCheckedMemoryAccessGuard(std::move(guard));}
    std::vector<CheckedMemoryRange> takeCheckedMemoryWrites() override {auto writes=memory()->takeCheckedMemoryWrites();for(const auto& r:writes)m_state->invalidated+=static_cast<unsigned>(r.size);
        if(!writes.empty() && m_state->stop && !m_state->paused){m_state->paused=true;m_state->scheduler->pause();}return writes;}
    void releaseCheckedMemory() noexcept override {memory()->releaseCheckedMemory();m_state->bound=false;++m_state->releases;}
};
static void cold(std::span<const uint8_t> descriptor){
    auto plain=makeCheckedStm32GpioAdapter(descriptor);CHECK(!dynamic_cast<CheckedMemorySource*>(plain.get()));
    auto adapter=makeCheckedStm32DmaAdapter(descriptor);auto modules=adapter->createModules();
    auto* clock=dynamic_cast<CheckedClockSource*>(adapter.get());auto* memory=dynamic_cast<CheckedMemorySource*>(adapter.get());
    QemuModule* rcc=nullptr;QemuModule* dma=nullptr;for(const auto& p:modules){if(p->kind()==ModuleKind::Reset)rcc=p.get();if(p->kind()==ModuleKind::Dma)dma=p.get();}CHECK(rcc && dma && clock && memory);
    clock->startClock(0);auto bytes=std::make_shared<std::array<uint8_t,4096>>();(*bytes)[0]=0x5a;
    bool blocked=false;unsigned guarded=0;
    CHECK(memory->setCheckedMemoryAccessGuard([&](bool){++guarded;if(blocked)throw std::logic_error("private DMA preflight");}));
    const CheckedMemoryRegion region{0x20000000,4096,7,bytes->data(),bytes};memory->bindCheckedMemory(std::span(&region,1));
    auto plan=[&](uint32_t offset,uint32_t value,uint64_t at,bool success){rcc->writeRegisterAt(rcc->memStart()+offset,value,at);auto request=clock->prepareClock(at);CHECK(request);clock->finishClock(request->token,success);};
    auto rd=[&](unsigned offset,uint64_t at){return dynamic_cast<CheckedTimedModule*>(dma)->readCheckedAt(dma->memStart()+offset,at);};
    auto wr=[&](unsigned offset,unsigned value,uint64_t at){dma->writeRegisterAt(dma->memStart()+offset,value,at);};
    plan(0x30,0x00500001,0,false);CHECK(rcc->readRegister(rcc->memStart()+0x30)==0x100000 && rd(0x24,0)==0);
    plan(0x30,0x00500001,0,true);CHECK(rd(0x24,0)==0x21);
    wr(0x14,16,0);wr(0x18,0x20000000,0);wr(0x1c,0x20000100,0);wr(0x24,3,0);wr(0x10,0x695,0);CHECK(rd(0x24,0)==0x27);
    CHECK(dma->nextWakeupDelayNs(0)==63);
    const auto snapshot=*bytes;const auto previousGuards=guarded;blocked=true;bool denied=false;
    try{dma->onWakeup(63);}catch(const std::logic_error&){denied=true;}
    blocked=false;CHECK(denied && guarded==previousGuards+1 && *bytes==snapshot && rd(0x14,0)==16 && memory->takeCheckedMemoryWrites().empty());
    dma->onWakeup(63);CHECK(rd(0x14,63)==15 && memory->takeCheckedMemoryWrites().empty());
    plan(0x30,0x00100001,100,true);CHECK(dma->nextWakeupDelayNs(100)==QemuModule::kNoWakeup);
    dma->onWakeup(1000);CHECK(memory->takeCheckedMemoryWrites().empty());plan(0x30,0x00500001,1000,true);
    CHECK(rd(0x14,1000)==15 && dma->nextWakeupDelayNs(1000)==63);dma->onWakeup(1063);CHECK(rd(0x14,1063)==14);
    // Rejected CPU clock changes preserve the DMA rate/queue as well as RCC.
    plan(8,0x80,1100,false);CHECK(dma->nextWakeupDelayNs(1100)==25);
    plan(0x10,1u<<22,1100,true);CHECK(dma->nextWakeupDelayNs(1100)==QemuModule::kNoWakeup && rd(0x10,1100)==0);
    plan(0x10,0,1100,true);CHECK(rd(0x24,1100)==0x21 && rd(0x14,1100)==0 && (*bytes)[256]==0);
    CHECK(memory->takeCheckedMemoryWrites().empty());memory->releaseCheckedMemory();clock->stopClock();
    std::cout<<"dmaCold=clockRollback,gate,resume,reset,noLateWrite\n";
}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==7);const std::wstring mode=argv[6];const uint64_t origin=std::stoull(argv[5]);
    const char* env=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=mode==L"unsupported" || !env || std::string(env)!="rational";
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);
    cold(image.descriptor);
    uint8_t* ram=nullptr;std::weak_ptr<void> lease;
    {auto it=std::find_if(image.memory.begin(),image.memory.end(),[](const auto& m){return m.base==0x20000000;});CHECK(it!=image.memory.end());ram=static_cast<uint8_t*>(it->host);lease=it->owner;
        auto alias=*it;alias.base=0x21000000;alias.access=5;image.memory.push_back(std::move(alias));}
    auto word=[&](unsigned at){uint32_t value;std::memcpy(&value,ram+at,4);return value;};
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);auto state=std::make_shared<State>();state->scheduler=&session.scheduler();state->stop=mode==L"stop";
    session.components().registerFactory("dma",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::make_unique<Adapter>(image.descriptor,state),session.scheduler());});
    const auto chip=session.addComponent("dma",{});auto* component=session.mcuComponentForTesting(chip);
    session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
    bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::exception& e){if(!unsupported)std::cerr<<e.what()<<'\n';refused=true;}
    if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired() && !state->bound && state->releases);std::cout<<"Checked DMA: startup=unsupported leases=retired\n";return 0;}
    CHECK(!refused);session.scheduler().scheduleAt(origin+100000,[&]{session.scheduler().pause();});session.scheduler().resume();
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
    unsigned invalidated=0;
    session.scheduler().submitOwnerTask([&]{
        if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
        CHECK(state->bound && !lease.expired() && word(0)==1 && word(4)==1);
        if(state->stop){CHECK(state->paused && state->invalidated && !word(16));invalidated=state->invalidated;component->stopFirmware();CHECK(!state->bound && lease.expired());return;}
        const bool error=mode.starts_with(L"error");
        const bool fe=mode==L"burst-fe";const unsigned bytes=mode==L"burst-tail"?60:64;
        CHECK(word(8)==(fe?1u:7u) && word(12)==(fe?1u:7u) && word(16)==0x5a && word(40)==2);
        if(fe){CHECK(state->invalidated==0 && word(44)==1 && word(48)==16);for(unsigned i=0;i<16;++i)CHECK(word(0x2100+4*i)==0);}
        else if(error){CHECK(state->invalidated==128 && word(44)==(8u<<22));for(unsigned i=0;i<16;++i)CHECK(word(0x2100+4*i)==0);}
        else {CHECK(word(48)==0 && state->invalidated==4*bytes);for(unsigned i=0;i<16;++i)CHECK(word(0x2100+4*i)==(i<bytes/4?0x11223300+i:0));}
        unsigned rises=0,falls=0;for(const auto& [at,c]:state->irqs)if(c.line>=56){CHECK(at>=origin);if(c.level)++rises;else ++falls;}
        CHECK(rises==2 && falls==2);
        std::cout<<"dmaRam=";for(unsigned i=0;i<5;++i)std::cout<<word(4*i)<<",";
        std::cout<<"\ndmaData=";for(unsigned i=0;i<16;++i)std::cout<<word(0x2100+4*i)<<",";
        std::cout<<"\ndmaPrograms=";for(auto program:state->programs){program[0]-=origin;for(unsigned i=0;i<program.size();++i)std::cout<<(i?":":"")<<program[i];std::cout<<",";}
        std::cout<<"\ndmaClocks=";for(const auto& [at,v]:state->clocks)std::cout<<at-origin<<":"<<v<<",";
        std::cout<<"\ndmaIrqs=";for(const auto& [at,c]:state->irqs)if(c.line>=56)std::cout<<c.line<<":"<<c.level<<"@"<<at-origin<<",";std::cout<<"\n";
    }).get();
    if(state->stop){session.scheduler().resume();paused();session.scheduler().submitOwnerTask([&]{CHECK(state->invalidated==invalidated && !state->bound && lease.expired());}).get();}
    session.stopSimulation();CHECK(!state->bound && lease.expired() && state->releases);
    std::cout<<"Checked DMA: "<<(state->stop?"cancelled":mode.starts_with(L"error")?"bus=denied TEIF=1":"m2m=1 fifo=1 irq=1 aliases=coherent")<<" leases=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
