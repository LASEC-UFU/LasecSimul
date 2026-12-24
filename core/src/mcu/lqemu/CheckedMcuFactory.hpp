// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
namespace lasecsimul::registry {class ComponentRegistry;}
namespace lasecsimul::simulation {class Scheduler;}
namespace lasecsimul::mcu::lqemu {
struct CheckedMcuProfileInfo {std::string model;std::vector<std::string> pinIds;};
CheckedMcuProfileInfo inspectCheckedMcuProfile(const std::filesystem::path& descriptor);
CheckedMcuProfileInfo inspectCheckedMcuProfile(const std::filesystem::path& descriptor,std::string_view profile);
// Explicit SDK type mcu.checked, not a palette/Arduino board declaration.
void registerCheckedMcuFactory(registry::ComponentRegistry&,simulation::Scheduler&);
}
