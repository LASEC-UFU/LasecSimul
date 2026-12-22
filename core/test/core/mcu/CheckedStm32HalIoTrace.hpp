#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32DmaAdapter.hpp"
#include "mcu/lqemu/CheckedStm32UsartAdapter.hpp"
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
    explicit TracedAdapter(std::span<const uint8_t> image,bool dma=true):m_inner(dma?makeCheckedStm32DmaAdapter(image):makeCheckedStm32UsartAdapter(image)),m_clock(dynamic_cast<CheckedClockSource*>(m_inner.get())),m_irq(dynamic_cast<CheckedIrqSource*>(m_inner.get())){CHECK(m_clock && m_irq);}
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
    void bindCheckedMemory(std::span<const CheckedMemoryRegion> regions) override {if(auto* memory=dynamic_cast<CheckedMemorySource*>(m_inner.get()))memory->bindCheckedMemory(regions);}
    std::vector<CheckedMemoryRange> takeCheckedMemoryWrites() override {auto* memory=dynamic_cast<CheckedMemorySource*>(m_inner.get());auto ranges=memory?memory->takeCheckedMemoryWrites():std::vector<CheckedMemoryRange>{};invalidations.insert(invalidations.end(),ranges.begin(),ranges.end());return ranges;}
    void releaseCheckedMemory() noexcept override {if(auto* memory=dynamic_cast<CheckedMemorySource*>(m_inner.get()))memory->releaseCheckedMemory();}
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
