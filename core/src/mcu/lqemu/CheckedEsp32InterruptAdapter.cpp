// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedEsp32InterruptAdapter.hpp"
#include "CheckedAcceptedInputs.hpp"
#include "CheckedEpochSource.hpp"
#include "CheckedFirmwareProfile.hpp"
#include "CheckedIrqSource.hpp"
#include "CheckedTimedModule.hpp"
#include "lqemu/esp_irq.h"
#include "lqemu/chip_cpu.h"
#include <cstring>
#include <stdexcept>
#include <utility>
namespace lasecsimul::mcu::lqemu {
struct CheckedEsp32InterruptGroup::State {
    LqEspIrq matrix{};LqEspIrqLayout layout{};std::vector<uint8_t> descriptor;
    std::array<std::vector<CheckedIrqSource::CheckedIrq>,2> pending;
    std::array<bool,2> inputChanged{};
    std::function<void(const Access&)> observer;unsigned bound=0;
    explicit State(std::span<const uint8_t> bytes):descriptor(bytes.begin(),bytes.end()){
        LqChipCpuConfig cpu{};if(!lq_chip_cpu_xtensa_config(bytes.data(),bytes.size(),&cpu))throw std::invalid_argument("interrupt profile needs an LX6/LX7 v3 descriptor");
        const unsigned model=std::strcmp(cpu.model,"esp32-lx6")==0?LQ_ESP_IRQ_LX6:LQ_ESP_IRQ_LX7;
        if(!lq_esp_irq_init(&matrix,model) || !lq_esp_irq_layout(model,&layout))throw std::logic_error("interrupt layout");
    }
    std::array<uint32_t,2> outputs() const {return {lq_esp_irq_outputs(&matrix,0),lq_esp_irq_outputs(&matrix,1)};}
    void transitions(const std::array<uint32_t,2>& before){
        const auto after=outputs();for(unsigned cpu=0;cpu<2;++cpu)if(bound&(1u<<cpu)){
            const uint32_t changed=before[cpu]^after[cpu];
            for(unsigned line=0;line<32;++line)if(changed&(UINT32_C(1)<<line)){
                const int index=lq_esp_irq_external_index(line);if(index<0)throw std::logic_error("matrix drove an internal CPU interrupt");
                pending[cpu].push_back({static_cast<uint32_t>(index),bool(after[cpu]&(UINT32_C(1)<<line))});
                inputChanged[cpu]=true;
            }
        }
    }
    void trace(unsigned cpu,uint32_t address,uint32_t value,uint64_t at,bool write){if(observer)observer(Access{at,address,value,cpu,write,outputs()});}
};
CheckedEsp32InterruptGroup::CheckedEsp32InterruptGroup(std::span<const uint8_t> descriptor):m_state(std::make_shared<State>(descriptor)){}
void CheckedEsp32InterruptGroup::observe(std::function<void(const Access&)> observer){m_state->observer=std::move(observer);}
CheckedEsp32InterruptGroup::Snapshot CheckedEsp32InterruptGroup::snapshot() const {return {m_state->matrix.software,m_state->outputs(),m_state->bound};}
namespace {
using State=CheckedEsp32InterruptGroup::State;
class Module final:public QemuModule,public CheckedTimedModule {
    std::shared_ptr<State> state;unsigned cpu;
public:
    Module(std::shared_ptr<State> s,unsigned c,const MemoryRegion& region):QemuModule(region.moduleKind,region.moduleIndex,region.start,region.end),state(std::move(s)),cpu(c){}
    uint64_t readRegister(uint64_t) override {throw std::runtime_error("interrupt read needs accepted time");}
    uint64_t readCheckedAt(uint64_t address,uint64_t at) override {
        uint32_t value=0;if(address>UINT32_MAX || !lq_esp_irq_read(&state->matrix,static_cast<uint32_t>(address),&value))throw std::runtime_error("unsupported ESP32 interrupt register read");
        state->trace(cpu,static_cast<uint32_t>(address),value,at,false);return value;
    }
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("interrupt write needs accepted time");}
    void writeRegisterAt(uint64_t address,uint64_t value,uint64_t at) override {
        const auto before=state->outputs();if(address>UINT32_MAX || value>UINT32_MAX || !lq_esp_irq_write(&state->matrix,static_cast<uint32_t>(address),static_cast<uint32_t>(value)))throw std::runtime_error("unsupported ESP32 interrupt register write");
        state->transitions(before);state->trace(cpu,static_cast<uint32_t>(address),static_cast<uint32_t>(value),at,true);
    }
};
class Adapter final:public IMcuAdapter,public CheckedAcceptedInputs,public CheckedEpochSource,public CheckedIrqSource,public CheckedFirmwareProfile {
    std::shared_ptr<State> state;unsigned cpu;std::vector<MemoryRegion> regions;bool active=false,observed=false;uint64_t accepted=0;
public:
    Adapter(std::shared_ptr<State> s,unsigned c):state(std::move(s)),cpu(c){
        const auto& l=state->layout;auto add=[&](uint32_t base,unsigned size){regions.push_back({base,uint64_t(base)+size-1,ModuleKind::IoMux,static_cast<uint32_t>(regions.size())});};
        add(l.software,16);for(unsigned i=0;i<2;++i){add(l.map[i],l.sources*4);add(l.status[i],l.status_words*4);}
    }
    const char* chipId() const override {return state->matrix.model==LQ_ESP_IRQ_LX6?"esp32-checked-interrupts":"esp32s3-checked-interrupts";}
    QemuLaunchSpec buildLaunchArgs(std::string_view) const override {throw std::runtime_error("interrupt profile requires checked service");}
    std::span<const MemoryRegion> memoryRegions() const override {return regions;}
    std::span<const PinMapping> pinMap() const override {return {};}
    bool acceptsCheckedDescriptor(std::span<const uint8_t> descriptor) const override {return descriptor.size()==state->descriptor.size() && std::equal(descriptor.begin(),descriptor.end(),state->descriptor.begin());}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        std::vector<std::unique_ptr<QemuModule>> modules;for(const auto& region:regions)modules.push_back(std::make_unique<Module>(state,cpu,region));return modules;
    }
    void startCheckedEpoch(uint64_t origin) override {
        if(active || (state->bound&(1u<<cpu)))throw std::runtime_error("interrupt slot already bound");
        if(!state->bound){lq_esp_irq_reset(&state->matrix);for(auto& queue:state->pending)queue.clear();}
        if(!lq_esp_irq_reset_routes(&state->matrix,cpu))throw std::logic_error("interrupt slot");
        state->pending[cpu].clear();state->inputChanged[cpu]=false;state->bound|=1u<<cpu;active=true;observed=false;accepted=origin;
    }
    void stopCheckedEpoch() override {
        if(!active)return;
        (void)lq_esp_irq_reset_routes(&state->matrix,cpu);state->pending[cpu].clear();state->inputChanged[cpu]=false;state->bound&=~(1u<<cpu);active=false;
        if(!state->bound){lq_esp_irq_reset(&state->matrix);for(auto& queue:state->pending)queue.clear();}
    }
    bool usesAcceptedInputs() const override {return true;}
    bool acceptInputs(uint64_t at) override {
        if(!active)return false;
        if(observed && at<accepted)throw std::runtime_error("interrupt accepted time moved backwards");
        // Notify each accepted transition once. The FIFO remains until the
        // driver reaches its IRQ admission edge. Repeating a wake merely
        // because that FIFO is nonempty would starve the settled CPU timer
        // with owner tasks at the same virtual instant.
        accepted=at;observed=true;return std::exchange(state->inputChanged[cpu],false);
    }
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t) override {
        if(!active)return {};
        std::vector<CheckedIrq> changes;changes.swap(state->pending[cpu]);return changes;
    }
};
}
std::unique_ptr<IMcuAdapter> makeCheckedEsp32InterruptAdapter(std::shared_ptr<CheckedEsp32InterruptGroup> group,unsigned core){
    if(!group || core>1)throw std::invalid_argument("invalid ESP32 interrupt group/core");
    return std::make_unique<Adapter>(group->m_state,core);
}
}
