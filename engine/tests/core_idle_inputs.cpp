// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32RccAdapter.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "components/passive/Resistor.hpp"
#include "components/other/Ground.hpp"
#include <cstring>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::registry;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
struct InputState {uint64_t origin=0,highAccepted=0,lowAccepted=0;unsigned rejected=0;std::vector<uint64_t> irqs;};
class TrialVoltage final:public IComponentModel {
    std::array<Pin,1> m_pins{Pin{"p"}};InputState& m_state;TransientStepContext m_context{};double m_trial=0,m_committed=0;
public:
    explicit TrialVoltage(InputState& state):m_state(state){}
    const char* typeId() const override {return "test.trial-voltage";}
    std::span<Pin> pins() override {return m_pins;}
    void stamp(MnaMatrixView& matrix) override {matrix.addConductanceToGround(m_pins[0],1e6);matrix.addCurrentToGround(m_pins[0],m_trial*1e6);}
    void postStep(uint64_t) override {}
    size_t getState(uint8_t*,size_t) const override {return 0;}
    void setState(const uint8_t*,size_t) override {}
    bool isReactive() const override {return true;}
    void beginTransientStep(const TransientStepContext& context) override {m_context=context;m_trial=context.timeNs>=m_state.origin+20000 && context.timeNs<m_state.origin+40000?3.3:0;}
    double transientErrorRatio(double,double) const override {return m_context.timeNs>=m_state.origin+20000 && m_context.deltaNs>500?2:0;}
    void commitTransientStep() override {
        if(m_trial>m_committed && !m_state.highAccepted)m_state.highAccepted=m_context.timeNs;
        if(m_trial<m_committed && !m_state.lowAccepted)m_state.lowAccepted=m_context.timeNs;
        m_committed=m_trial;
    }
    void rollbackTransientStep() override {++m_state.rejected;m_trial=m_committed;}
};
class IrqTrace final:public IMcuAdapter,public mcu::lqemu::CheckedIrqSource {
    std::unique_ptr<IMcuAdapter> m_inner;InputState& m_state;
public:
    IrqTrace(std::span<const uint8_t> descriptor,InputState& state):m_inner(mcu::lqemu::makeCheckedStm32RccAdapter(descriptor)),m_state(state){}
    const char* chipId() const override {return m_inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view path) const override {return m_inner->buildLaunchArgs(path);}
    std::span<const MemoryRegion> memoryRegions() const override {return m_inner->memoryRegions();}
    std::span<const PinMapping> pinMap() const override {return m_inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {return m_inner->createModules();}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at) override {
        auto result=dynamic_cast<CheckedIrqSource*>(m_inner.get())->sampleCheckedIrqs(at);
        for(const auto& irq:result)if(irq.line==6 && irq.level){
            const auto committed=m_state.irqs.empty()?m_state.highAccepted:m_state.lowAccepted;
            if(!committed || at<committed)throw std::runtime_error("IRQ preceded accepted voltage");
            m_state.irqs.push_back(at);
        }return result;
    }
};
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==6);InputState state;state.origin=std::stoull(argv[5]);mcu::CheckedFirmwareFile file;file.library=argv[1];file.descriptor=argv[2];file.firmware=argv[3];auto image=mcu::loadCheckedFirmwareFile(file);
    uint8_t* ram=nullptr;std::weak_ptr<void> lease;for(const auto& map:image.memory)if(map.base==0x20000000){ram=static_cast<uint8_t*>(map.host);lease=map.owner;}CHECK(ram);
    auto word=[&](unsigned offset){uint32_t value;std::memcpy(&value,ram+offset,4);return value;};
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);auto adapter=std::make_unique<IrqTrace>(image.descriptor,state);
    session.components().registerFactory("mcu",[&](const ComponentParams&){return std::make_unique<mcu::McuComponent>(std::move(adapter),session.scheduler());});
    session.components().registerFactory("trial",[&](const ComponentParams&){return std::make_unique<TrialVoltage>(state);});
    session.components().registerFactory("r",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000);});
    session.components().registerFactory("g",[](const ComponentParams&){return std::make_unique<components::Ground>(Pin{"p"});});
    const auto chip=session.addComponent("mcu",{}),voltage=session.addComponent("trial",{}),r=session.addComponent("r",{}),g=session.addComponent("g",{});
    session.connectWire(chip,"PA0",voltage,"p");session.connectWire(chip,"PC13",r,"p");session.connectWire(r,"n",g,"p");
    TransientSettings settings;settings.initialStepNs=10000;settings.maximumStepNs=10000;settings.minimumStepNs=1;session.setTransientSettings(settings);
    auto& scheduler=session.scheduler();scheduler.setRealTimeRate(std::stod(argv[4]));if(state.origin)scheduler.runUntil(state.origin);scheduler.pause();scheduler.start();session.loadCheckedMcuFirmware(chip,std::move(image));
    scheduler.scheduleAt(state.origin+100000,[&]{scheduler.pause();});scheduler.resume();const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(20);
    while(!scheduler.isPaused()){CHECK(std::chrono::steady_clock::now()<end);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    scheduler.submitOwnerTask([&]{if(!session.mcuComponentForTesting(chip)->firmwareRunning())throw std::runtime_error(session.mcuComponentForTesting(chip)->qemuLogs());
        CHECK(state.rejected>0 && state.highAccepted>=state.origin+20000 && state.lowAccepted>=state.origin+40000);
        CHECK(state.irqs.size()==2 && word(0)==2 && word(4)==22 && word(8)==0);
        CHECK(session.nodeVoltageOfPin(chip,"PC13")<0.1);
    }).get();session.stopSimulation();CHECK(lease.expired());
    std::cout<<"idleInputs origin="<<state.origin<<" highAccepted="<<state.highAccepted<<" lowAccepted="<<state.lowAccepted<<" irq="<<state.irqs[0]<<","<<state.irqs[1]<<" rejected="<<state.rejected<<" earlyIRQ=0 leases=retired\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
