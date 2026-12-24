// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuFactory.hpp"
#include "CheckedAvrGpioAdapter.hpp"
#include "CheckedSam3xAdapter.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/McuComponent.hpp"
#include "registry/ComponentRegistry.hpp"
#include "lqemu/chip_cpu.h"
#include <algorithm>
#include <cmath>
#include <set>
namespace lasecsimul::mcu::lqemu {
namespace {
enum class Profile {AvrGpio,Sam3xPioClock};
Profile parseProfile(std::string_view name){
    if(name=="avr-gpio")return Profile::AvrGpio;
    if(name=="sam3x-pio-clock")return Profile::Sam3xPioClock;
    throw std::invalid_argument("unsupported checked MCU creation profile");
}
std::unique_ptr<IMcuAdapter> adapterFor(Profile profile,std::span<const uint8_t> descriptor){
    if(profile==Profile::AvrGpio)return makeCheckedAvrGpioAdapter(descriptor);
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
    for(const auto& region:adapter->memoryRegions())if(region.moduleKind==ModuleKind::Usart)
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
