// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32DmaAdapter.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedMemorySource.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "components/sources/FixedVolt.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lqemu/chip.h"
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>
#include <tuple>
using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
struct Trace {
    struct Write {uint32_t kind,index,offset,value;uint64_t at;};
    struct Read {uint32_t index,offset,value;uint64_t at;};
    std::vector<Read> reads;
    struct Clock {uint64_t at,hz,cfgr,gate;};
    std::vector<Write> writes;std::vector<Clock> clocks;
    std::vector<std::pair<uint64_t,unsigned>> edges;
    std::vector<std::tuple<uint32_t,bool,uint64_t>> irqs;
};
class ModuleProbe final:public QemuModule,public CheckedTimedModule {
    std::unique_ptr<QemuModule> m_inner;CheckedTimedModule* m_timed;Trace& m_trace;
public:
    ModuleProbe(std::unique_ptr<QemuModule> inner,Trace& trace):QemuModule(inner->kind(),inner->index(),inner->memStart(),inner->memEnd()),m_inner(std::move(inner)),m_timed(dynamic_cast<CheckedTimedModule*>(m_inner.get())),m_trace(trace){}
    void reset() override {m_inner->reset();}
    void writeRegister(uint64_t a,uint64_t v) override {m_inner->writeRegister(a,v);}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {m_inner->writeRegisterAt(a,v,at);m_trace.writes.push_back({kind()==ModuleKind::Gpio?0u:kind()==ModuleKind::Dma?3u:2u,index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(v),at});}
    uint64_t readRegister(uint64_t a) override {return m_inner->readRegister(a);}
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {const auto value=m_timed?m_timed->readCheckedAt(a,at):m_inner->readRegister(a);if(kind()==ModuleKind::Usart)m_trace.reads.push_back({index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value),at});return value;}
    bool isOutputEnabled(uint32_t bit) const override {return m_inner->isOutputEnabled(bit);}
    bool outputLevel(uint32_t bit) const override {return m_inner->outputLevel(bit);}
    PullState pullState(uint32_t bit) const override {return m_inner->pullState(bit);}
    void setInputLevel(uint32_t bit,bool level) override {m_inner->setInputLevel(bit,level);}
    uint64_t nextWakeupDelayNs(uint64_t now) const override {return m_inner->nextWakeupDelayNs(now);}
    void onWakeup(uint64_t at) override {m_inner->onWakeup(at);}
};
class AdapterProbe final:public IMcuAdapter,public CheckedClockSource,public CheckedIrqSource,public CheckedAcceptedInputs,public CheckedMemorySource {
    std::unique_ptr<IMcuAdapter> m_inner;CheckedClockSource* m_clock;CheckedIrqSource* m_irq;Trace& m_trace;
    mutable QemuModule* m_rcc=nullptr;mutable std::vector<QemuModule*> m_timers;
    std::optional<Request> m_request;uint64_t m_at=0;
public:
    AdapterProbe(std::span<const uint8_t> descriptor,Trace& trace):m_inner(makeCheckedStm32DmaAdapter(descriptor)),m_clock(dynamic_cast<CheckedClockSource*>(m_inner.get())),m_irq(dynamic_cast<CheckedIrqSource*>(m_inner.get())),m_trace(trace){CHECK(m_clock && m_irq);}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view p) const override {return m_inner->buildLaunchArgs(p);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        auto result=m_inner->createModules();for(auto& m:result){if(m->kind()==ModuleKind::Reset)m_rcc=m.get();
            if(m->kind()==ModuleKind::Usart || m->kind()==ModuleKind::Gpio || m->kind()==ModuleKind::Dma)m=std::make_unique<ModuleProbe>(std::move(m),m_trace);
            if(m->kind()==ModuleKind::Usart || m->kind()==ModuleKind::Dma)m_timers.push_back(m.get());}
        return result;
    }
    void bindCheckedMemory(std::span<const CheckedMemoryRegion> regions) override {dynamic_cast<CheckedMemorySource*>(m_inner.get())->bindCheckedMemory(regions);}
    std::vector<CheckedMemoryRange> takeCheckedMemoryWrites() override {return dynamic_cast<CheckedMemorySource*>(m_inner.get())->takeCheckedMemoryWrites();}
    void releaseCheckedMemory() noexcept override {dynamic_cast<CheckedMemorySource*>(m_inner.get())->releaseCheckedMemory();}
    bool usesAcceptedInputs() const override {return true;}
    bool acceptInputs(uint64_t at) override {return dynamic_cast<CheckedAcceptedInputs*>(m_inner.get())->acceptInputs(at);}
    bool requiresCheckedClock() const override {return true;}
    void startClock(uint64_t at) override {m_clock->startClock(at);m_trace.clocks.push_back({at,16000000,0,0});}
    bool clockBoundaryPending() const override {return m_clock->clockBoundaryPending();}
    std::optional<Request> prepareClock(uint64_t at) override {m_at=at;m_request=m_clock->prepareClock(at);return m_request;}
    void finishClock(uint64_t token,bool success) override {
        m_clock->finishClock(token,success);
        if(success && m_request){const uint64_t base=m_rcc->memStart();const Trace::Clock now{m_at,m_request->hz,m_rcc->readRegister(base+8),m_rcc->readRegister(base+0x40)};
            const auto& old=m_trace.clocks.back();if(now.hz!=old.hz || now.cfgr!=old.cfgr || now.gate!=old.gate)m_trace.clocks.push_back(now);}
        m_request.reset();
    }
    void stopClock() override {m_clock->stopClock();}
    bool noWakeups(uint64_t at) const {for(auto* t:m_timers)if(t->nextWakeupDelayNs(at)!=UINT64_MAX)return false;return true;}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {auto result=m_irq->sampleCheckedIrqs(at);for(const auto& irq:result)if((irq.line>=11 && irq.line<=17) || irq.line==47 || irq.line==38 || irq.line==39)m_trace.irqs.emplace_back(irq.line,irq.level,at);return result;}
};

int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==7);const std::wstring mode=argv[6];const bool stop=mode==L"stop",negative=mode==L"wrong" || mode==L"badpar";
        const bool wide=mode==L"wide",blocks=mode.ends_with(L"double") || mode.ends_with(L"circular");const uint64_t origin=std::stoull(argv[5]);
        const char* clockMode=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=mode==L"unsupported" || !clockMode || std::string(clockMode)!="rational";
        mcu::CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(options);
        Trace trace;auto adapter=std::make_unique<AdapterProbe>(image.descriptor,trace);auto* probe=adapter.get();uint8_t* ram=nullptr;std::weak_ptr<void> lease;
        for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
        auto word=[&](unsigned at){uint32_t v;std::memcpy(&v,ram+at,4);return v;};
        auto data=[&](unsigned base,unsigned i){unsigned at=base+i*(wide?2:1);if(mode.ends_with(L"double") && i>=4)at=base+32+i-4;unsigned v=ram[at];if(wide)v|=unsigned(ram[at+1])<<8;return v;};
        plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
        session.components().registerFactory("serial",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
        session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
        session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
        const auto chip=session.addComponent("serial",{}),ground=session.addComponent("g",{}),resistor=session.addComponent("r",{});
        session.connectWire(chip,"PA2",chip,"PB11");session.connectWire(chip,"PB10",chip,"PA3");
        const auto back=session.addComponent("r",{});session.connectWire(chip,"PB10",back,"p");session.connectWire(back,"n",ground,"p");session.connectWire(chip,"PA2",resistor,"p");session.connectWire(resistor,"n",ground,"p");
        auto* component=session.mcuComponentForTesting(chip);unsigned mask=0;uint64_t version=0;std::shared_ptr<simulation::Scheduler::Timer> sampler;
        sampler=simulation::Scheduler::makeSettledTimer([&]{const auto at=session.scheduler().nowNs();unsigned level=0;for(unsigned i=0;i<2;++i){const auto v=session.nodeVoltageOfPin(chip,i?"PB10":"PA2");CHECK(v<0.1 || v>3.0);if(v>3.0)level|=1u<<i;}
            if(level!=mask){trace.edges.emplace_back(at,level);mask=level;}
            if(at<origin+180000)session.scheduler().setTimer(sampler,at+1,simulation::LockstepSync::Quiet,++version);
        });
        session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
        bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::runtime_error& e){if(!unsupported)std::cerr<<e.what()<<'\n';refused=true;}
        if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked USART DMA: startup=unsupported leases=retired\n";return 0;}CHECK(!refused);
        session.scheduler().setTimer(sampler,origin,simulation::LockstepSync::Quiet,++version);
        session.scheduler().scheduleAt(origin+(stop?35000:200000),[&]{session.scheduler().pause();});session.scheduler().resume();
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
        if(stop){session.scheduler().submitOwnerTask([&]{CHECK(component->firmwareRunning() && !word(16));component->stopFirmware();CHECK(lease.expired());}).get();const auto edges=trace.edges.size(),irqs=trace.irqs.size();
            session.scheduler().scheduleAt(origin+200000,[&]{session.scheduler().pause();});session.scheduler().resume();paused();
            session.scheduler().submitOwnerTask([&]{CHECK(trace.edges.size()==edges && trace.irqs.size()==irqs && probe->noWakeups(origin+200000));}).get();session.stopSimulation();std::cout<<"Checked USART DMA: stop=1 staleCallbacks=inert leases=retired\n";return 0;}
        session.scheduler().submitOwnerTask([&]{
            if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
            const std::array<unsigned,8> sent2={wide?0x155u:0x55u,0xa6,wide?0x1ffu:0xffu,wide?0x100u:0u,0x12,wide?0x1e3u:0xe3u,wide?0x184u:0x84u,0x27};
            const std::array<unsigned,8> sent3={wide?0x10fu:0x0fu,wide?0x1e1u:0xe1u,0x3c,wide?0x1c3u:0xc3u,wide?0x196u:0x96u,wide?0x169u:0x69u,0x55,wide?0x1aau:0xaau};
            CHECK(word(0)==(blocks?2:1) && word(12)==(blocks?2:1));
            CHECK(word(4)==(negative?0:blocks?2:1) && word(8)==(mode==L"wrong"?0:blocks?2:1) && word(16)==(negative?0:0x5a));
            if(!negative)CHECK(!(word(40)&64) && !(word(44)&64));
            for(unsigned i=0;i<8;++i){const unsigned j=mode.ends_with(L"circular")?i%4:i;
                const unsigned base2=mode.ends_with(L"circular")?0x100:0x1000,base3=mode.ends_with(L"circular")?0x140:0x1100;
                CHECK(data(base2,i)==sent3[j] && data(base3,i)==(negative?0:sent2[j]));
            }
            for(const auto& w:trace.writes)CHECK(w.kind!=2 || w.offset!=4); // no CPU USART_DR write
            for(const auto& r:trace.reads)CHECK(r.offset!=4); // no CPU USART_DR read
            std::cout<<"serialDmaRam=";for(unsigned i=0;i<12;++i)std::cout<<word(i*4)<<",";
            std::cout<<"\nserialDmaData=";for(unsigned side=0;side<2;++side)for(unsigned i=0;i<8;++i)std::cout<<data(mode.ends_with(L"circular")?(side?0x140:0x100):(side?0x1100:0x1000),i)<<",";
            std::cout<<"\nserialDmaWrites=";for(const auto& w:trace.writes)std::cout<<w.kind<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<"@"<<w.at-origin<<",";
            std::cout<<"\nserialDmaEdges=";for(const auto& [at,level]:trace.edges)std::cout<<level<<"@"<<at-origin<<",";
            std::cout<<"\nserialDmaIrqs=";for(const auto& [line,level,at]:trace.irqs)std::cout<<line<<":"<<level<<"@"<<at-origin<<",";std::cout<<"\n";
        }).get();session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked USART DMA: physical=1 request=metadata noCpuDR=1 leases=retired\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
