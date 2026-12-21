// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedStm32GpioAdapter.hpp"
#include "CheckedStm32RccAdapter.hpp"
#include "CheckedIrqSource.hpp"
#include "lqemu/chip.h"
#include "lqemu/chip_cpu.h"
#include "lqemu/st_gpio.h"
#include "lqemu/st_exti.h"
#include "lqemu/st_rcc.h"
#include <array>
#include <map>
#include <set>
#include <stdexcept>
namespace lasecsimul::mcu::lqemu {
namespace {
struct Port { uint32_t index,base,size;LqStGpioConfig reset; };
struct Signals {std::array<LqStGpio,9> gpio{};LqStExti exti{};LqStRcc rcc{};std::array<bool,7> published{};bool inputsDirty=true,irqDirty=true,withRcc=false;};
class Module final:public QemuModule {
    std::shared_ptr<Signals> m_signals;LqStGpio& m_gpio;
public:
    Module(const Port& p,std::shared_ptr<Signals> signals):QemuModule(ModuleKind::Gpio,p.index,p.base,uint64_t(p.base)+p.size-1),m_signals(std::move(signals)),m_gpio(m_signals->gpio[p.index]){lq_st_gpio_init(&m_gpio,p.reset);}
    void reset() override {lq_st_gpio_reset(&m_gpio);m_signals->inputsDirty=true;}
    uint64_t readRegister(uint64_t a) override {
        if(!owns(a) || a%4 || a-memStart()>0x24)throw std::runtime_error("STM32 GPIO read outside implemented registers");
        if(m_signals->withRcc && !lq_st_rcc_gpio_access(&m_signals->rcc,index()))return 0;
        uint32_t v;if(!owns(a) || !lq_st_gpio_read(&m_gpio,static_cast<uint32_t>(a-memStart()),4,&v))throw std::runtime_error("STM32 GPIO read outside implemented registers");return v;
    }
    void writeRegister(uint64_t a,uint64_t v) override {
        if(!owns(a) || a%4 || a-memStart()>0x24)throw std::runtime_error("STM32 GPIO write outside implemented registers");
        if(m_signals->withRcc && !lq_st_rcc_gpio_access(&m_signals->rcc,index()))return;
        if(!owns(a) || !lq_st_gpio_write(&m_gpio,static_cast<uint32_t>(a-memStart()),4,static_cast<uint32_t>(v)))throw std::runtime_error("STM32 GPIO write outside implemented registers");
        m_signals->inputsDirty=true;
    }
    bool isOutputEnabled(uint32_t bit) const override {return lq_st_gpio_pad(&m_gpio,bit).enabled;}
    bool outputLevel(uint32_t bit) const override {return lq_st_gpio_pad(&m_gpio,bit).high;}
    PullState pullState(uint32_t bit) const override {const unsigned p=lq_st_gpio_pad(&m_gpio,bit).pull;return p==1?PullState::Up:p==2?PullState::Down:PullState::None;}
    void setInputLevel(uint32_t bit,bool v) override {const auto old=m_gpio.pads;lq_st_gpio_input(&m_gpio,bit,v);if(old!=m_gpio.pads)m_signals->inputsDirty=true;}
};
struct Block {uint32_t base=0,size=0;};
class ExtiModule final:public QemuModule {
    std::shared_ptr<Signals> m_signals;bool m_route;
public:
    ExtiModule(Block b,bool route,std::shared_ptr<Signals> signals):QemuModule(ModuleKind::IoMux,route?0:1,b.base,uint64_t(b.base)+b.size-1),m_signals(std::move(signals)),m_route(route){}
    void reset() override {lq_st_exti_reset(&m_signals->exti);m_signals->inputsDirty=true;m_signals->irqDirty=true;}
    uint64_t readRegister(uint64_t address) override {
        if(m_route && (!owns(address) || address%4 || address-memStart()<8 || address-memStart()>20))throw std::runtime_error("unsupported checked SYSCFG read");
        if(m_route && m_signals->withRcc && !lq_st_rcc_syscfg_access(&m_signals->rcc))return 0;
        uint32_t value;auto& e=m_signals->exti;
        if(!owns(address) || !(m_route?lq_st_exti_route_read(&e,static_cast<uint32_t>(address-memStart()),&value):lq_st_exti_read(&e,static_cast<uint32_t>(address-memStart()),&value)))throw std::runtime_error("unsupported checked SYSCFG/EXTI read");return value;
    }
    void writeRegister(uint64_t address,uint64_t value) override {
        if(m_route && (!owns(address) || address%4 || address-memStart()<8 || address-memStart()>20))throw std::runtime_error("unsupported checked SYSCFG write");
        if(m_route && m_signals->withRcc && !lq_st_rcc_syscfg_access(&m_signals->rcc))return;
        auto& e=m_signals->exti;
        if(!owns(address) || !(m_route?lq_st_exti_route_write(&e,static_cast<uint32_t>(address-memStart()),static_cast<uint32_t>(value)):lq_st_exti_write(&e,static_cast<uint32_t>(address-memStart()),static_cast<uint32_t>(value))))throw std::runtime_error("unsupported checked SYSCFG/EXTI write (GPIO interrupts only)");
        m_signals->irqDirty=true;
    }
};
class RccModule final:public QemuModule {
    std::shared_ptr<Signals> m_signals;
public:
    RccModule(Block b,std::shared_ptr<Signals> signals):QemuModule(ModuleKind::Reset,0,b.base,uint64_t(b.base)+b.size-1),m_signals(std::move(signals)){}
    void reset() override {if(!lq_st_rcc_init(&m_signals->rcc,16000000))throw std::logic_error("RCC reset failed");}
    uint64_t readRegister(uint64_t a) override {uint32_t value;if(!owns(a) || !lq_st_rcc_read(&m_signals->rcc,static_cast<uint32_t>(a-memStart()),&value))throw std::runtime_error("unsupported checked RCC read");return value;}
    void writeRegister(uint64_t a,uint64_t value) override {
        LqStRccEffects effects{};
        if(!owns(a) || !lq_st_rcc_write(&m_signals->rcc,static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value),&effects))throw std::runtime_error("unsupported checked RCC clock/peripheral change");
        for(unsigned i=0;i<9;++i)if((effects.gpio_reset>>i)&1)lq_st_gpio_reset(&m_signals->gpio[i]);
        if(effects.syscfg_reset)lq_st_exti_route_reset(&m_signals->exti);
        m_signals->inputsDirty=true;m_signals->irqDirty=true;
    }
};
class Adapter final:public IMcuAdapter,public CheckedIrqSource {
    std::string m_name;std::vector<Port> m_ports;std::vector<MemoryRegion> m_regions;std::vector<PinMapping> m_pins;
    bool m_withExti,m_withRcc;Block m_syscfg,m_exti,m_rcc;std::array<uint32_t,7> m_irqs{};mutable std::weak_ptr<Signals> m_signals;
public:
    explicit Adapter(std::span<const uint8_t> descriptor,bool exti=false,bool rcc=false):m_withExti(exti),m_withRcc(rcc) {
        LqChipView view{};if(!lq_chip_open(&view,descriptor.data(),descriptor.size()))throw std::runtime_error("invalid GPIO chip descriptor");
        m_name=lq_chip_name(&view);std::set<unsigned> ports;
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){
            const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
            if(std::string_view(lq_chip_string(&view,lq_chip_word(r,1)))!="st-gpio")continue;
            if(std::string_view(lq_chip_string(&view,lq_chip_word(r,2)))!="v1")throw std::runtime_error("unsupported STM32 GPIO IP version");
            std::map<std::string,uint32_t> args;
            for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* a=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);
                if(lq_chip_word(a,0)==i && !args.emplace(lq_chip_string(&view,lq_chip_word(a,1)),lq_chip_word(a,2)).second)throw std::runtime_error("duplicate GPIO parameter");}
            if(!args.contains("port") || !args.contains("moder-reset") || !args.contains("pupdr-reset") || args.at("port")>8 || !ports.insert(args.at("port")).second)throw std::runtime_error("invalid GPIO reset/port parameters");
            Port port{args.at("port"),lq_chip_word(r,3),lq_chip_word(r,4),{args.at("moder-reset"),0,args.at("pupdr-reset")}};
            if(port.size<0x28 || port.base%4)throw std::runtime_error("invalid GPIO register range");
            port.reset.ospeedr=args.contains("ospeedr-reset")?args.at("ospeedr-reset"):port.index==0?0x0c000000u:port.index==1?0xc0u:0;
            m_regions.push_back({port.base,uint64_t(port.base)+port.size-1,ModuleKind::Gpio,port.index});m_ports.push_back(port);
        }
        if(m_ports.empty())throw std::runtime_error("descriptor has no STM32 GPIO v1 ports");
        if(m_withRcc){
            LqChipCpuConfig cpu{};if(!lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu) || cpu.reset_hz!=16000000)throw std::runtime_error("RCC profile requires nominal HSI 16 MHz until native clock rebase");
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
                if(std::string_view(lq_chip_string(&view,lq_chip_word(r,1)))!="st-rcc")continue;
                if(m_rcc.size || std::string_view(lq_chip_string(&view,lq_chip_word(r,2)))!="f4")throw std::runtime_error("unsupported or duplicate RCC IP");
                m_rcc={lq_chip_word(r,3),lq_chip_word(r,4)};if(m_rcc.base%4 || m_rcc.size<0x48)throw std::runtime_error("invalid RCC range");
            }
            if(!m_rcc.size)throw std::runtime_error("descriptor needs RCC");
            m_regions.push_back({m_rcc.base,uint64_t(m_rcc.base)+m_rcc.size-1,ModuleKind::Reset,0});
        }
        if(m_withExti){
            uint32_t owner=LQ_CHIP_NONE;unsigned found=0;
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
                const std::string_view ip=lq_chip_string(&view,lq_chip_word(r,1)),version=lq_chip_string(&view,lq_chip_word(r,2));
                if(ip!="st-exti" && ip!="st-syscfg")continue;
                const bool route=ip=="st-syscfg";
                if(version!=(route?"f4":"v1"))throw std::runtime_error("unsupported SYSCFG/EXTI version");
                auto& b=route?m_syscfg:m_exti;if(b.size)throw std::runtime_error("duplicate SYSCFG/EXTI IP");
                b={lq_chip_word(r,3),lq_chip_word(r,4)};if(b.base%4 || b.size<24)throw std::runtime_error("invalid SYSCFG/EXTI range");
                m_regions.push_back({b.base,uint64_t(b.base)+b.size-1,ModuleKind::IoMux,route?0u:1u});if(!route)owner=i;++found;
            }
            if(found!=2)throw std::runtime_error("descriptor needs SYSCFG and EXTI");
            const std::array<std::string_view,7> names={"line0","line1","line2","line3","line4","lines5-9","lines10-15"};
            std::set<uint32_t> lines;std::array<bool,7> seen{};LqChipCpuConfig cpu{};
            if(!lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu))throw std::runtime_error("invalid EXTI CPU topology");
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_IRQ);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_IRQ,i);if(lq_chip_word(r,0)!=owner)continue;
                // IRQ records are {peripheral index, external line, name}.
                const std::string_view name=lq_chip_string(&view,lq_chip_word(r,2));size_t group=0;while(group<names.size() && names[group]!=name)++group;
                const uint32_t line=lq_chip_word(r,1);
                if(group==7 || seen[group] || line>=cpu.external_irqs || !lines.insert(line).second)throw std::runtime_error("invalid EXTI IRQ mapping");
                seen[group]=true;m_irqs[group]=line;
            }
            for(bool present:seen)if(!present)throw std::runtime_error("missing EXTI IRQ group");
        }
        std::set<std::string> pins;
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PIN);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PIN,i);
            if(lq_chip_word(r,1)!=LQ_CHIP_NONE)continue;const std::string name=lq_chip_string(&view,lq_chip_word(r,0));
            if(name=="NRST")continue;
            if(name.size()<3 || name.size()>4 || name[0]!='P' || name[1]<'A' || name[1]>'I')throw std::runtime_error("unsupported STM32 pad name");
            unsigned bit=0;for(size_t j=2;j<name.size();++j){if(name[j]<'0' || name[j]>'9')throw std::runtime_error("invalid STM32 pad number");bit=bit*10+name[j]-'0';}
            const unsigned port=name[1]-'A';if(bit>15 || !ports.contains(port) || !pins.insert(name).second || name!="P"+std::string(1,name[1])+std::to_string(bit))throw std::runtime_error("invalid or duplicate STM32 pad");
            m_pins.push_back({name,ModuleKind::Gpio,port,bit});
        }
        if(m_pins.empty())throw std::runtime_error("descriptor has no GPIO package pins");
    }
    const char* chipId() const override {return m_name.c_str();}
    QemuLaunchSpec buildLaunchArgs(std::string_view) const override {throw std::runtime_error("checked GPIO profile requires in-process LQEMU");}
    std::span<const MemoryRegion> memoryRegions() const override {return m_regions;}
    std::span<const PinMapping> pinMap() const override {return m_pins;}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        if(m_withExti && !m_signals.expired())throw std::runtime_error("EXTI adapter already has live modules");
        auto signals=std::make_shared<Signals>();m_signals=signals;
        signals->withRcc=m_withRcc;if(m_withRcc && !lq_st_rcc_init(&signals->rcc,16000000))throw std::logic_error("RCC initialization failed");
        std::vector<std::unique_ptr<QemuModule>> out;for(const auto& p:m_ports)out.push_back(std::make_unique<Module>(p,signals));
        if(m_withExti){out.push_back(std::make_unique<ExtiModule>(m_syscfg,true,signals));out.push_back(std::make_unique<ExtiModule>(m_exti,false,signals));}
        if(m_withRcc)out.push_back(std::make_unique<RccModule>(m_rcc,signals));return out;
    }
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t) override {
        std::vector<CheckedIrq> changes;const auto signals=m_signals.lock();if(!m_withExti || !signals)return changes;
        if(signals->inputsDirty){for(const auto& port:m_ports){uint32_t pads=0;lq_st_gpio_read(&signals->gpio[port.index],16,4,&pads);lq_st_exti_sample(&signals->exti,port.index,static_cast<uint16_t>(pads));}signals->inputsDirty=false;signals->irqDirty=true;}
        if(!signals->irqDirty)return changes;signals->irqDirty=false;
        const uint16_t active=lq_st_exti_irq(&signals->exti);const std::array<uint16_t,7> masks={1,2,4,8,16,0x3e0,0xfc00};
        for(size_t i=0;i<masks.size();++i){const bool level=(active&masks[i])!=0;if(level!=signals->published[i]){changes.push_back({m_irqs[i],level});signals->published[i]=level;}}
        return changes;
    }
};
}
std::unique_ptr<IMcuAdapter> makeCheckedStm32GpioAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32ExtiAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32RccAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true,true);}
}
