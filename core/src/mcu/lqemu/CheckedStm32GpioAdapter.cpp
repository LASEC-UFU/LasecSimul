// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedStm32GpioAdapter.hpp"
#include "lqemu/chip.h"
#include "lqemu/st_gpio.h"
#include <map>
#include <set>
#include <stdexcept>
namespace lasecsimul::mcu::lqemu {
namespace {
struct Port { uint32_t index,base,size;LqStGpioConfig reset; };
class Module final:public QemuModule {
    LqStGpio m_gpio{};
public:
    explicit Module(const Port& p):QemuModule(ModuleKind::Gpio,p.index,p.base,uint64_t(p.base)+p.size-1){lq_st_gpio_init(&m_gpio,p.reset);}
    void reset() override {lq_st_gpio_reset(&m_gpio);}
    uint64_t readRegister(uint64_t a) override {
        uint32_t v;if(!owns(a) || !lq_st_gpio_read(&m_gpio,static_cast<uint32_t>(a-memStart()),4,&v))throw std::runtime_error("STM32 GPIO read outside implemented registers");return v;
    }
    void writeRegister(uint64_t a,uint64_t v) override {
        if(!owns(a) || !lq_st_gpio_write(&m_gpio,static_cast<uint32_t>(a-memStart()),4,static_cast<uint32_t>(v)))throw std::runtime_error("STM32 GPIO write outside implemented registers");
    }
    bool isOutputEnabled(uint32_t bit) const override {return lq_st_gpio_pad(&m_gpio,bit).enabled;}
    bool outputLevel(uint32_t bit) const override {return lq_st_gpio_pad(&m_gpio,bit).high;}
    PullState pullState(uint32_t bit) const override {const unsigned p=lq_st_gpio_pad(&m_gpio,bit).pull;return p==1?PullState::Up:p==2?PullState::Down:PullState::None;}
    void setInputLevel(uint32_t bit,bool v) override {lq_st_gpio_input(&m_gpio,bit,v);}
};
class Adapter final:public IMcuAdapter {
    std::string m_name;std::vector<Port> m_ports;std::vector<MemoryRegion> m_regions;std::vector<PinMapping> m_pins;
public:
    explicit Adapter(std::span<const uint8_t> descriptor) {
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
        std::vector<std::unique_ptr<QemuModule>> out;for(const auto& p:m_ports)out.push_back(std::make_unique<Module>(p));return out;
    }
};
}
std::unique_ptr<IMcuAdapter> makeCheckedStm32GpioAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor);}
}
