// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuFactory.hpp"
#include "CheckedAvrGpioAdapter.hpp"
#include "CheckedSam3xAdapter.hpp"
#include "CheckedStm32DmaAdapter.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/McuComponent.hpp"
#include "registry/ComponentRegistry.hpp"
#include "lqemu/chip_cpu.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>
namespace lasecsimul::mcu::lqemu {
namespace {
enum class Profile {AvrGpio,Sam3xPioClock,Stm32F411ce};
Profile parseProfile(std::string_view name){
    if(name=="avr-gpio")return Profile::AvrGpio;
    if(name=="sam3x-pio-clock")return Profile::Sam3xPioClock;
    if(name=="stm32f411ce")return Profile::Stm32F411ce;
    throw std::invalid_argument("unsupported checked MCU creation profile");
}
std::unique_ptr<IMcuAdapter> adapterFor(Profile profile,std::span<const uint8_t> descriptor){
    if(profile==Profile::AvrGpio)return makeCheckedAvrGpioAdapter(descriptor);
    if(profile==Profile::Stm32F411ce){
        LqChipView view{};LqChipCpuConfig cpu{};
        if(!lq_chip_open(&view,descriptor.data(),descriptor.size()) ||
           std::string_view(lq_chip_name(&view))!="stm32f411ce-hal-dma-profile" ||
           !lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu) ||
           std::string_view(cpu.model)!="cortex-m4f" || std::string_view(cpu.architecture)!="armv7em" || cpu.format!=3 || cpu.reset_hz!=16000000 ||
           cpu.external_irqs!=86 || cpu.priority_bits!=4)
            throw std::invalid_argument("STM32F411CE editor profile requires the F411CE HAL/DMA descriptor");
        struct Memory {std::string_view name;uint32_t base,size,access,kind;};
        static constexpr Memory expected[]={{"flash",0x08000000,0x80000,5,3},{"boot",0,0x80000,5,4},{"sram",0x20000000,0x20000,7,1}};
        std::set<std::string_view> names;
        if(lq_chip_count(&view,LQ_CHIP_MEMORY)!=3)throw std::invalid_argument("STM32F411CE editor memory map differs");
        for(uint32_t i=0;i<3;++i){
            const auto* row=lq_chip_record(&view,LQ_CHIP_MEMORY,i);const std::string_view name=lq_chip_string(&view,lq_chip_word(row,0));
            const auto spec=std::find_if(std::begin(expected),std::end(expected),[&](const Memory& memory){return memory.name==name;});
            if(spec==std::end(expected) || !names.insert(name).second || lq_chip_word(row,1)!=spec->base ||
               lq_chip_word(row,2)!=spec->size || lq_chip_word(row,3)!=spec->access || lq_chip_word(row,4)!=spec->kind)
                throw std::invalid_argument("STM32F411CE editor memory map differs");
            if(spec->kind==4){const auto* target=lq_chip_record(&view,LQ_CHIP_MEMORY,lq_chip_word(row,5));
                if(!target || lq_chip_word(target,1)!=0x08000000 || lq_chip_word(target,4)!=3)throw std::invalid_argument("STM32F411CE editor boot alias differs");}
        }
        auto adapter=makeCheckedStm32DmaAdapter(descriptor);
        if(adapter->pinMap().size()!=36)throw std::invalid_argument("STM32F411CE editor profile requires the UFQFPN48 GPIO map");
        return adapter;
    }
    return makeCheckedSam3xAdapter(descriptor);
}
}
CheckedMcuProfileInfo inspectCheckedMcuProfile(const std::filesystem::path& path){
    return inspectCheckedMcuProfile(path,"avr-gpio");
}
CheckedMcuProfileInfo inspectCheckedMcuProfile(const std::filesystem::path& path,std::string_view name){
    const auto profile=parseProfile(name);
    const auto descriptor=readCheckedChipDescriptorFile(path);
    const auto adapter=adapterFor(profile,descriptor);LqChipCpuConfig cpu{};
    if(!lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu))throw std::invalid_argument("invalid checked MCU descriptor");
    CheckedMcuProfileInfo info;info.model=cpu.model;
    for(const auto& pin:adapter->pinMap())info.pinIds.push_back(pin.pinId);
    // STM32 currently exposes wire-level USART, without a byte-monitor drain.
    for(const auto& region:adapter->memoryRegions())if(profile!=Profile::Stm32F411ce && region.moduleKind==ModuleKind::Usart)
        info.serialPorts.push_back({"UART"+std::to_string(region.moduleIndex),region.moduleIndex,false});
    return info;
}
void registerCheckedMcuFactory(registry::ComponentRegistry& factories,simulation::Scheduler& scheduler){
    factories.registerFactory("mcu.checked",[&scheduler](const registry::ComponentParams& params){
        const auto profile=parseProfile(params.checkedMcuProfile);
        if(params.checkedChipDescriptor.empty())throw std::invalid_argument("checked MCU requires chipDescriptor");
        auto descriptor=readCheckedChipDescriptorFile(std::filesystem::u8path(params.checkedChipDescriptor));
        auto adapter=adapterFor(profile,descriptor);std::set<std::string> supplied;
        for(const auto& pin:params.pinList){
            if(!std::isfinite(pin.x) || !std::isfinite(pin.y) || !supplied.insert(pin.id).second ||
               std::none_of(adapter->pinMap().begin(),adapter->pinMap().end(),[&](const PinMapping& map){return map.pinId==pin.id;}))
                throw std::invalid_argument("checked MCU pin is duplicated, unknown or has invalid coordinates");
        }
        return std::make_unique<McuComponent>(std::move(adapter),scheduler,params.pinList);
    });
}
}
