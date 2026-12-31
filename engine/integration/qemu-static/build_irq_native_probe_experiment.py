"""Replace the private Thumb forecast with a rollback-only real-TCG probe.
Only the closed, static single-MCU IRQ fixture is authorized by this builder.
This does not certify asynchronous inputs or enable production lookahead.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import build_irq_frontier_experiment as frontier
import sys

CORRUPT='--corrupt-count' in sys.argv
if CORRUPT:sys.argv.remove('--corrupt-count')
BASELINE='--baseline' in sys.argv
if BASELINE:sys.argv.remove('--baseline')
assert not (BASELINE and CORRUPT)


def component(body):
    old='        auto progress=[this](uint64_t at){publishPosition(at);};';assert body.count(old)==1
    body=body.replace(old,old+'''
        auto planned=[this](std::unique_ptr<lqemu::CheckedCpuScheduler> driver){
            native_frontier_probe::observedCpu=&driver->session();
#ifdef LQ_NATIVE_PROBE_BASELINE
            return driver;
#endif
            if(m_image.serviceBinding || m_image.model!="cortex-m4f")return driver;
            auto stats=std::make_shared<native_frontier_probe::Stats>();
            driver->setReadOnlyPlanner([this,stats,maps=m_image.memory,refused=std::unordered_set<uint32_t>{}](lqemu::CheckedCpuSession& cpu,uint64_t maximum) mutable {
                uint64_t pc=0;unsigned bits=0;
                if(cpu.getReg(15,pc,bits) || bits!=32 || refused.contains(uint32_t(pc)))return uint64_t(0);
                std::function<std::vector<uint8_t>()> copy;
                if(std::getenv("LQEMU_TEST_VERIFY_NATIVE_FRONTIER"))copy=[maps]{
                    std::vector<uint8_t> bytes;
                    for(const auto& map:maps){
                        if(map.managed)throw std::runtime_error("native forecast fixture requires raw closed mappings");
                        const auto size=map.bytes?map.bytes->size():map.size;
                        const auto* host=map.bytes?map.bytes->data():static_cast<const uint8_t*>(map.host);
                        if(!host || !size)throw std::runtime_error("native forecast mapping is incomplete");
                        bytes.insert(bytes.end(),host,host+size);
                    }
                    return bytes;
                };
                const auto count=native_frontier_probe::count(m_owner.m_scheduler,cpu,maximum,*stats,copy);
                // Remembering a refusal can only select ordinary unit stepping.
                if(count<=1)refused.insert(uint32_t(pc));
                return count;
            });
            return driver;
        };''')
    old='return std::make_unique<lqemu::CheckedCpuScheduler>(';assert body.count(old)==2
    body=body.replace(old,'return planned(std::make_unique<lqemu::CheckedCpuScheduler>(')
    old='std::move(progress),true);';assert body.count(old)==2
    body=body.replace(old,'std::move(progress),true));')
    return '#include "native_frontier_probe.hpp"\n#include <unordered_set>\n'+body


def extra(code):
    old="with_name('irq_readonly_plan.hpp')";assert code.count(old)==1
    code=code.replace(old,"with_name('native_frontier_probe.hpp')")
    old='shutil.copy2(planner,out/planner.name);';assert code.count(old)==1
    if CORRUPT:code=code.replace(old,"(out/planner.name).write_bytes(b'#define LQ_NATIVE_PROBE_CORRUPT_COUNT 1\\n'+planner.read_bytes());")
    if BASELINE:code=code.replace(old,"(out/planner.name).write_bytes(b'#define LQ_NATIVE_PROBE_BASELINE 1\\n'+planner.read_bytes());")
    old="    bench=compile('benchmark',ROOT/'engine/tests/core_checked_irq_bench.cpp')";assert code.count(old)==1
    code=code.replace(old,"""    entry=ROOT/'engine/tests/core_checked_irq_bench.cpp';entryBody=entry.read_text(encoding='utf-8')
    state=Path(__file__).with_name('irq_native_probe_state.inc');inputs[str(state.resolve())]=sha(state)
    shutil.copy2(state,out/state.name);artifacts[str(out/state.name)]=sha(out/state.name)
    old='    std::vector<uint8_t> warmRam,endRam;';assert entryBody.count(old)==1
    entryBody=entryBody.replace(old,old+'\\n    nlohmann::json warmCpu,endCpu;')
    for which in ('warm','end'):
        old=which+'Ram.assign(ram,ram+ramSize);';assert entryBody.count(old)==1
        entryBody=entryBody.replace(old,old+which+'Cpu=sampleNativeProbeCpu();')
    old='{"warmRamHex",hex(warmRam)},{"endRamHex",hex(endRam)}';assert entryBody.count(old)==1
    entryBody=entryBody.replace(old,old+',{"warmCpu",warmCpu},{"endCpu",endCpu}')
    old='CHECK(scheduler.nowNs()==end && session.mcuComponentForTesting(chip)->firmwareRunning()';assert entryBody.count(old)==1
    entryBody=entryBody.replace(old,'if(!session.mcuComponentForTesting(chip)->firmwareRunning())std::cerr<<session.mcuComponentForTesting(chip)->qemuLogs();'+old)
    bench=compile('benchmark',ROOT/'core/src/main.cpp','#include "native_frontier_probe.hpp"\\n#include "irq_native_probe_state.inc"\\n'+entryBody)
""")
    old='    env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,"    experiment=Path(__file__).with_name('build_irq_native_probe_experiment.py');inputs[str(experiment.resolve())]=sha(experiment)\n"+old)
    code=code.replace('readOnlyFrontierExperiment=True','nativeProbeExperiment='+str(not BASELINE)+',nativeProbeCpuSnapshots=True,nativeProbeCorruptCount='+str(CORRUPT))
    return code


if __name__=='__main__':frontier.main(extra=extra,component_impl=component,scheduler_impl=(lambda body:body) if BASELINE else frontier.scheduler)
