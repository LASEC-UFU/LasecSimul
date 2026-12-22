// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "mcu/McuComponent.hpp"
#include <functional>
#include <stdexcept>
using namespace lasecsimul;
struct GroupState {
    simulation::Scheduler* scheduler=nullptr;
    bool output=false,input=false;unsigned reads=0,writes=0;uint32_t echo=0;
    uint64_t writeAt=0,readAt=0,echoAt=0;
    std::function<void()> irqDuringRead;
    bool irqQueued=false;std::function<void()> echoComplete;
};
class GroupGpio final:public QemuModule {
    std::shared_ptr<GroupState> m_state;
public:
    explicit GroupGpio(std::shared_ptr<GroupState> state):QemuModule(ModuleKind::Gpio,0,0x40000000,0x4000000b),m_state(std::move(state)){}
    void reset() override {m_state->output=false;m_state->input=false;}
    uint64_t readRegister(uint64_t a) override {
        if(a!=memStart()+4)throw std::runtime_error("test board read address");
        ++m_state->reads;m_state->readAt=m_state->scheduler->nowNs();
        if(m_state->irqDuringRead)m_state->irqDuringRead();return m_state->input;
    }
    void writeRegister(uint64_t a,uint64_t v) override {writeRegisterAt(a,v,m_state->scheduler->nowNs());}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {
        ++m_state->writes;
        if(a==memStart()){m_state->output=(v&1)!=0;m_state->writeAt=at;}
        else {if(a!=memStart()+8)throw std::runtime_error("test board write address");m_state->echo=static_cast<uint32_t>(v);m_state->echoAt=at;m_state->echoComplete();}
    }
    bool isOutputEnabled(uint32_t bit) const override {return bit==0;}
    bool outputLevel(uint32_t bit) const override {return bit==0 && m_state->output;}
    void setInputLevel(uint32_t bit,bool v) override {if(bit==1)m_state->input=v;}
};
class GroupAdapter final:public IMcuAdapter {
    std::shared_ptr<GroupState> m_state;
    const std::array<MemoryRegion,1> m_regions{{{0x40000000,0x4000000b,ModuleKind::Gpio,0}}};
    const std::array<PinMapping,2> m_pins{{{"OUT",ModuleKind::Gpio,0,0},{"IN",ModuleKind::Gpio,0,1}}};
public:
    explicit GroupAdapter(std::shared_ptr<GroupState> state):m_state(std::move(state)){}
    const char* chipId() const override {return "checked-session-contract";}
    QemuLaunchSpec buildLaunchArgs(std::string_view) const override {throw std::runtime_error("legacy launch must not occur");}
    std::span<const MemoryRegion> memoryRegions() const override {return m_regions;}
    std::span<const PinMapping> pinMap() const override {return m_pins;}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        std::vector<std::unique_ptr<QemuModule>> modules;modules.push_back(std::make_unique<GroupGpio>(m_state));return modules;
    }
};
