// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32DmaAdapter.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include "lqemu/chip.h"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "components/sources/FixedVolt.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedMemorySource.hpp"
#include <tuple>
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
struct Change {uint64_t hz,at;};
struct Write {ModuleKind kind;uint32_t index,offset,value,size;uint64_t at;};
class ModuleProbe final:public QemuModule,public CheckedTimedModule,public CheckedSubwordModule {
    std::unique_ptr<QemuModule> m_inner;CheckedTimedModule* m_timed;CheckedSubwordModule* m_subword;std::vector<Write>& m_writes;std::vector<Write>& m_reads;
public:
    ModuleProbe(std::unique_ptr<QemuModule> p,std::vector<Write>& writes,std::vector<Write>& reads):QemuModule(p->kind(),p->index(),p->memStart(),p->memEnd()),m_inner(std::move(p)),m_timed(dynamic_cast<CheckedTimedModule*>(m_inner.get())),m_subword(dynamic_cast<CheckedSubwordModule*>(m_inner.get())),m_writes(writes),m_reads(reads){}
    void reset() override {m_inner->reset();}
    uint64_t readRegister(uint64_t a) override {return m_inner->readRegister(a);}
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {const auto v=m_timed?m_timed->readCheckedAt(a,at):m_inner->readRegister(a);if(kind()==ModuleKind::Usart)m_reads.push_back({kind(),index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(v),4,at});return v;}
    void writeRegister(uint64_t a,uint64_t v) override {m_inner->writeRegister(a,v);}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {m_inner->writeRegisterAt(a,v,at);m_writes.push_back({kind(),index(),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(v),4,at});}
    bool supportsCheckedWidth(uint64_t a,unsigned size,bool write) const override {return m_subword && m_subword->supportsCheckedWidth(a,size,write);}
    uint32_t readCheckedWidth(uint64_t a,unsigned size,uint64_t at) override {CHECK(m_subword);return m_subword->readCheckedWidth(a,size,at);}
    void writeCheckedWidth(uint64_t a,uint32_t v,unsigned size,uint64_t at) override {CHECK(m_subword);m_subword->writeCheckedWidth(a,v,size,at);m_writes.push_back({kind(),index(),static_cast<uint32_t>(a-memStart()),v,size,at});}
    bool isOutputEnabled(uint32_t b) const override {return m_inner->isOutputEnabled(b);}
    bool outputLevel(uint32_t b) const override {return m_inner->outputLevel(b);}
    PullState pullState(uint32_t b) const override {return m_inner->pullState(b);}
    void setInputLevel(uint32_t b,bool v) override {m_inner->setInputLevel(b,v);}
    uint64_t nextWakeupDelayNs(uint64_t at) const override {return m_inner->nextWakeupDelayNs(at);}
    void onWakeup(uint64_t at) override {m_inner->onWakeup(at);}
};
class TracedAdapter final:public IMcuAdapter,public CheckedClockSource,public CheckedIrqSource,public CheckedAcceptedInputs,public CheckedMemorySource {
    std::unique_ptr<IMcuAdapter> m_inner;CheckedClockSource* m_clock;CheckedIrqSource* m_irq;
    std::optional<Request> m_request;uint64_t m_at=0;mutable QemuModule *m_rcc=nullptr,*m_flash=nullptr,*m_power=nullptr;
public:
    mutable std::vector<Write> writes,reads;mutable std::vector<QemuModule*> peripherals;
    std::vector<std::tuple<unsigned,bool,uint64_t>> irqs;
    std::vector<CheckedMemoryRange> invalidations;
    std::vector<Change> changes;std::vector<std::pair<uint64_t,bool>> ready;
    explicit TracedAdapter(std::span<const uint8_t> image):m_inner(makeCheckedStm32DmaAdapter(image)),m_clock(dynamic_cast<CheckedClockSource*>(m_inner.get())),m_irq(dynamic_cast<CheckedIrqSource*>(m_inner.get())){CHECK(m_clock && m_irq);}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view p) const override {return m_inner->buildLaunchArgs(p);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {auto modules=m_inner->createModules();for(auto& m:modules){if(m->kind()==ModuleKind::Reset && m->index()==0)m_rcc=m.get();if(m->kind()==ModuleKind::Flash)m_flash=m.get();if(m->kind()==ModuleKind::Power)m_power=m.get();if(m->kind()==ModuleKind::Timer || m->kind()==ModuleKind::Usart || m->kind()==ModuleKind::Dma)peripherals.push_back(m.get());m=std::make_unique<ModuleProbe>(std::move(m),writes,reads);}CHECK(m_rcc);return modules;}
    uint64_t flash() const {CHECK(m_flash);return m_flash->readRegister(m_flash->memStart());}
    uint64_t power() const {CHECK(m_power);return m_power->readRegister(m_power->memStart());}
    uint64_t cfgr() const {return m_rcc->readRegister(m_rcc->memStart()+8);}
    uint64_t cr() const {return m_rcc->readRegister(m_rcc->memStart());}
    uint64_t next(uint64_t now) const {return m_rcc->nextWakeupDelayNs(now);}
    bool noWakeups(uint64_t at) const {for(auto* p:peripherals)if(p->nextWakeupDelayNs(at)!=UINT64_MAX)return false;return true;}
    void startClock(uint64_t origin) override {m_clock->startClock(origin);}
    void bindCheckedMemory(std::span<const CheckedMemoryRegion> regions) override {dynamic_cast<CheckedMemorySource*>(m_inner.get())->bindCheckedMemory(regions);}
    std::vector<CheckedMemoryRange> takeCheckedMemoryWrites() override {auto ranges=dynamic_cast<CheckedMemorySource*>(m_inner.get())->takeCheckedMemoryWrites();invalidations.insert(invalidations.end(),ranges.begin(),ranges.end());return ranges;}
    void releaseCheckedMemory() noexcept override {dynamic_cast<CheckedMemorySource*>(m_inner.get())->releaseCheckedMemory();}
    bool usesAcceptedInputs() const override {return true;}
    bool acceptInputs(uint64_t at) override {return dynamic_cast<CheckedAcceptedInputs*>(m_inner.get())->acceptInputs(at);}
    bool requiresCheckedClock() const override {return true;}
    bool clockBoundaryPending() const override {return m_clock->clockBoundaryPending();}
    std::optional<Request> prepareClock(uint64_t at) override {m_at=at;m_request=m_clock->prepareClock(at);return m_request;}
    void finishClock(uint64_t token,bool success) override {
        m_clock->finishClock(token,success);
        if(success && m_request && m_request->nativeChange)changes.push_back({m_request->hz,m_at});
        m_request.reset();
    }
    void stopClock() override {m_clock->stopClock();}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {
        auto result=m_irq->sampleCheckedIrqs(at);for(const auto& irq:result)if(irq.line==28 || irq.line==38 || irq.line==16 || irq.line==17)irqs.emplace_back(irq.line,irq.level,at);return result;
    }
};
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==7);const uint64_t origin=std::stoull(argv[5]);const std::wstring mode=argv[6];
    const bool stop=mode==L"stop",disconnected=mode==L"disconnected",wrong=mode==L"wrong";
    const char* env=std::getenv("LASECSIMUL_LQEMU_CLOCK");const bool unsupported=!env || std::string(env)!="rational";
    mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);
    auto adapter=std::make_unique<TracedAdapter>(image.descriptor);auto* trace=adapter.get();CHECK(adapter->memoryRegions().size()==14 && adapter->pinMap().size()==50);
    uint8_t* ram=nullptr;std::weak_ptr<void> lease;for(const auto& m:image.memory)if(m.base==0x20000000){ram=static_cast<uint8_t*>(m.host);lease=m.owner;}CHECK(ram);
    auto word=[&](unsigned i){uint32_t v;std::memcpy(&v,ram+4*i,4);return v;};
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    session.components().registerFactory("hal",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("hal",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PA2",r,"p");session.connectWire(r,"n",g,"p");
    if(!disconnected)session.connectWire(chip,"PA2",chip,"PA3");auto* component=session.mcuComponentForTesting(chip);
    std::vector<std::pair<uint64_t,bool>> edges;bool level=false;uint64_t version=0;std::shared_ptr<simulation::Scheduler::Timer> sampler;
    sampler=simulation::Scheduler::makeSettledTimer([&]{const auto at=session.scheduler().nowNs();const double voltage=session.nodeVoltageOfPin(chip,"PA2");CHECK(voltage<0.1 || voltage>3.0);const bool high=voltage>3.0;
        if(high!=level){edges.emplace_back(at-origin,high);level=high;}if(at<origin+200000)session.scheduler().setTimer(sampler,at+5,simulation::LockstepSync::Quiet,++version);});
    session.scheduler().setRealTimeRate(std::stod(argv[4]));if(origin)session.scheduler().runUntil(origin);session.scheduler().pause();session.scheduler().start();
    bool refused=false;try{session.loadCheckedMcuFirmware(chip,std::move(image));}catch(const std::exception& e){if(!unsupported)std::cerr<<e.what()<<'\n';refused=true;}
    if(unsupported){CHECK(refused);session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked F401 HAL DMA: startup=unsupported leases=retired\n";return 0;}CHECK(!refused);
    session.scheduler().setTimer(sampler,origin,simulation::LockstepSync::Quiet,++version);session.scheduler().scheduleAt(origin+(stop?80000:1000000),[&]{session.scheduler().pause();});session.scheduler().resume();
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    auto paused=[&]{while(!session.scheduler().isPaused()){CHECK(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}};paused();
    session.scheduler().submitOwnerTask([&]{
        if(!component->firmwareRunning())throw std::runtime_error(component->qemuLogs());
        CHECK(word(0)==0x48414c34 && word(1)==0x01080600);
        for(unsigned i=2;i<=4;++i)CHECK(!word(i));for(unsigned i=9;i<=12;++i)CHECK(!word(i));
        CHECK(word(5)==84000000 && word(6)==84000000 && word(7)==42000000 && word(8)==84000000);
        CHECK(trace->changes.size()==1 && trace->changes[0].hz==84000000);
        if(stop){CHECK(!word(19) && word(16)<5 && !word(14));CHECK(!edges.empty() && !trace->invalidations.empty());component->stopFirmware();CHECK(lease.expired());return;}
        CHECK(!word(13) && !word(15) && word(16)==5 && !word(17) && word(19)==0x5a);
        CHECK(!word(28) && !word(29));if(disconnected || wrong){CHECK(!word(14));for(unsigned i=20;i<28;++i)CHECK(!word(i));}
        else {CHECK(word(14)==1);const unsigned expected[]={0x55,0xaa,0,0xff,0x81,0x7e,0x42,0x24};for(unsigned i=0;i<8;++i)CHECK(word(20+i)==expected[i]);}
        CHECK(word(30)==(wrong?0u:1u) && word(31)==(disconnected || wrong?0u:1u) && word(32)==(wrong?0u:1u));CHECK(word(34)==(disconnected || wrong?8u:0u) && word(35)==(wrong?8u:0u));
        for(const auto& w:trace->writes)CHECK(w.kind!=ModuleKind::Usart || w.offset!=4);
        CHECK(trace->flash()==0x702 && trace->power()==0x8000 && trace->cfgr()==0x100a);
        std::cout<<"ioRam=";for(unsigned i=0;i<36;++i)std::cout<<word(i)<<",";
        std::cout<<"\nioEdges=";for(const auto& [at,high]:edges)std::cout<<high<<"@"<<at<<",";
        std::cout<<"\nioWrites=";for(const auto& w:trace->writes)std::cout<<static_cast<unsigned>(w.kind)<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<":"<<w.size<<"@"<<w.at-origin<<",";
        std::cout<<"\nioReads=";for(const auto& w:trace->reads)std::cout<<static_cast<unsigned>(w.kind)<<":"<<w.index<<":"<<w.offset<<":"<<w.value<<":"<<w.size<<"@"<<w.at-origin<<",";
        std::cout<<"\nioIrqs=";for(const auto& [line,high,at]:trace->irqs)std::cout<<line<<":"<<high<<"@"<<at-origin<<",";
        std::cout<<"\nioInvalidations=";for(const auto& range:trace->invalidations)std::cout<<range.address<<":"<<range.size<<",";
        std::cout<<"\nioClock=";for(const auto& c:trace->changes)std::cout<<c.hz<<"@"<<c.at-origin<<",";std::cout<<"\n";
    }).get();
    if(stop){const auto count=trace->writes.size(),irqs=trace->irqs.size(),ranges=trace->invalidations.size();session.scheduler().scheduleAt(origin+1000000,[&]{session.scheduler().pause();});session.scheduler().resume();paused();session.scheduler().submitOwnerTask([&]{CHECK(trace->writes.size()==count && trace->irqs.size()==irqs && trace->invalidations.size()==ranges && lease.expired() && trace->next(origin+1000000)==UINT64_MAX && trace->noWakeups(origin+1000000));}).get();}
    session.stopSimulation();CHECK(lease.expired());std::cout<<"Checked F401 HAL DMA: "<<(stop?"stop=1 callbacks=inert":wrong?"channel=unmatched":disconnected?"rx=disconnected timer=HAL":"uart=DMA circuit=1 timer=HAL")<<" leases=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
