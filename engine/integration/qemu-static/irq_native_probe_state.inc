// Private benchmark-only snapshots at accepted warm/end frontiers.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <nlohmann/json.hpp>
static nlohmann::json sampleNativeProbeCpu()
{
    auto* cpu=native_frontier_probe::observedCpu;
    if(!cpu)throw std::runtime_error("native frontier fixture has no observed CPU");
    std::array<uint64_t,17> registers{};
    for(unsigned i=0;i<17;++i){unsigned bits=0;
        if(cpu->getReg(i==16?25:i,registers[i],bits) || bits!=32)throw std::runtime_error("native frontier accepted register read failed");}
    LqCpuClockState clock{};uint64_t cycles=0;
    if(cpu->clock(clock) || cpu->cycles(cycles))throw std::runtime_error("native frontier accepted clock read failed");
    return {{"regs",registers},{"logicalCycles",cycles},
        {"clock",{{"nowPs",clock.now_ps},{"periodNum",clock.period_num},{"denominator",clock.denominator},{"phase",clock.phase},{"frequencyHz",clock.frequency_hz}}}};
}
