// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace lasecsimul::registry {class ComponentRegistry;}
namespace lasecsimul::simulation {class Scheduler;}
namespace lasecsimul::mcu::lqemu {
// Explicit SDK type mcu.checked, not a palette/Arduino board declaration.
void registerCheckedMcuFactory(registry::ComponentRegistry&,simulation::Scheduler&);
}
