// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuFactory.hpp"
#include "CheckedAvrGpioAdapter.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/McuComponent.hpp"
#include "registry/ComponentRegistry.hpp"
#include <cmath>
#include <set>
namespace lasecsimul::mcu::lqemu {
void registerCheckedMcuFactory(registry::ComponentRegistry& factories,simulation::Scheduler& scheduler){
    factories.registerFactory("mcu.checked",[&scheduler](const registry::ComponentParams& params){
        if(params.checkedMcuProfile!="avr-gpio")throw std::invalid_argument("unsupported checked MCU creation profile");
        if(params.checkedChipDescriptor.empty())throw std::invalid_argument("checked MCU requires chipDescriptor");
        auto descriptor=readCheckedChipDescriptorFile(std::filesystem::u8path(params.checkedChipDescriptor));
        auto adapter=makeCheckedAvrGpioAdapter(descriptor);std::set<std::string> supplied;
        for(const auto& pin:params.pinList){
            if(!std::isfinite(pin.x) || !std::isfinite(pin.y) || !supplied.insert(pin.id).second ||
               std::none_of(adapter->pinMap().begin(),adapter->pinMap().end(),[&](const PinMapping& map){return map.pinId==pin.id;}))
                throw std::invalid_argument("checked MCU pin is duplicated, unknown or has invalid coordinates");
        }
        return std::make_unique<McuComponent>(std::move(adapter),scheduler,params.pinList);
    });
}
}
