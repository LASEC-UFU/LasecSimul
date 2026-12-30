"""Private IRQ experiment: read-only prefix prediction, execution at completion.
SPDX-License-Identifier: GPL-3.0-or-later

This is an isolated fixture probe. It does not certify asynchronous inputs,
MPU/exception planning, multicore, or arbitrary solver/RAM observations.
"""
from pathlib import Path

BASE=Path(__file__).with_name('build_current_irq_benchmark.py')


def scheduler(body):
    old='m_continuous?std::min<uint64_t>(1,lq_clock_budget'
    assert body.count(old)==2
    body=body.replace(old,'m_continuous?std::min<uint64_t>(std::max<uint64_t>(1,m_predictedUnits),lq_clock_budget')
    old='const uint64_t horizon=m_discreteAdmission?m_scheduler.nextEventSnapshotNs():m_scheduler.nextLoudEventSnapshotNs();'
    assert body.count(old)==1
    body=body.replace(old,'const uint64_t horizon=m_scheduler.nextEventSnapshotNs();')
    old='    // A Core event at ceil(ps/1000) runs before the settled CPU timer there.'
    assert body.count(old)==1
    body=body.replace(old,'''    if(planReadOnlyPrefix(now,horizon))return;
'''+old)
    old='int CheckedCpuScheduler::runAdmitted('
    assert body.count(old)==1
    body=body.replace(old,'''bool CheckedCpuScheduler::planReadOnlyPrefix(uint64_t now,uint64_t horizon)
{
    if(m_readOnlyPlanner && !m_epoch && !m_sleeping && !m_terminal && !m_predictedUnits &&
       edgeNs(0)==now && horizon>now && !m_cancel.load(std::memory_order_acquire)){
        ++m_predictionCalls;
        {
            const LqTime queued=horizon>maximumNs?LQ_TIME_NEVER-1:static_cast<LqTime>((horizon-1)*1000);
            uint64_t units=std::min<uint64_t>(64,lq_clock_budget_before(&m_clock,queued));
            uint64_t predicted=m_readOnlyPlanner(m_cpu,units);
            if(predicted>units)throw std::logic_error("read-only planner exceeded frontier");
            if(predicted<=1)return false;
            LqCpuIdleState native{};
            if(m_cpu.queryIdle(native) || native.sleeping)return false;
            if(native.deadline_ps!=LQ_TIME_NEVER){
                if(native.deadline_ps<0 || native.deadline_ps>LQ_TIME_NEVER-1-m_originPs)units=0;
                else units=std::min(units,lq_clock_budget_before(&m_clock,native.deadline_ps+m_originPs));
            }
            predicted=std::min(predicted,units);
            if(predicted>1){++m_predictionBlocks;m_predictionUnits+=predicted;m_predictedUnits=predicted;arm(edgeNs(predicted));return true;}
        }
    }
    return false;
}
'''+old)
    old='(!m_board.boundaryPending || !m_board.boundaryPending()))arm(edgeNs(1));'
    assert body.count(old)==1
    body=body.replace(old,'''(!m_board.boundaryPending || !m_board.boundaryPending())){
        if(planReadOnlyPrefix(now,m_scheduler.nextEventSnapshotNs()))return;
        arm(edgeNs(1));
    }''')
    old='        account(run.result.cycles,run.result.instructions,budget);'
    assert body.count(old)==1
    body=body.replace(old,old+'\n        if(m_predictedUnits)++m_predictionGrantRuns;\n        m_predictedUnits=0;')
    old='CheckedCpuScheduler::~CheckedCpuScheduler()\n{'
    assert body.count(old)==1
    body=body.replace(old,old+'''\n    if(m_readOnlyPlanner)std::fprintf(stderr,"irqReadOnlyPlan={\\"calls\\":%llu,\\"blocks\\":%llu,\\"predictedUnits\\":%llu,\\"grantRuns\\":%llu}\\n",
        static_cast<unsigned long long>(m_predictionCalls),static_cast<unsigned long long>(m_predictionBlocks),
        static_cast<unsigned long long>(m_predictionUnits),static_cast<unsigned long long>(m_predictionGrantRuns));''')
    return '#include <cstdio>\n'+body


def component(body):
    old='        auto progress=[this](uint64_t at){publishPosition(at);};'
    assert body.count(old)==1
    body=body.replace(old,old+'''
        auto planned=[this](std::unique_ptr<lqemu::CheckedCpuScheduler> driver){
            // Only the closed, single-MCU IRQ fixture is authorized by this
            // private build. The production continuous profile is untouched.
            auto maps=m_image.memory;
            driver->setReadOnlyPlanner([maps,refused=std::unordered_set<uint32_t>{}](lqemu::CheckedCpuSession& cpu,uint64_t maximum) mutable {
                auto memory=[&](uint32_t address,unsigned size,bool code,uint32_t& value){
                    for(const auto& map:maps){
                        if(map.managed)return false;
                        const auto length=map.bytes?map.bytes->size():map.size;
                        const auto* data=map.bytes?map.bytes->data():static_cast<const uint8_t*>(map.host);
                        const unsigned required=code?5:1;
                        if(!data || (map.access&required)!=required || (code && (map.access&2)) ||
                           size>length || address<map.base || address-map.base>length-size)continue;
                        value=0;for(unsigned i=0;i<size;++i)value|=uint32_t(data[address-map.base+i])<<(8*i);
                        return true;
                    }
                    return false;
                };
                auto writable=[&](uint32_t address,unsigned size){
                    for(const auto& map:maps){
                        if(map.managed)return false;
                        const auto length=map.bytes?map.bytes->size():map.size;
                        if((map.access&2) && size<=length && address>=map.base && address-map.base<=length-size)return true;
                    }
                    return false;
                };
                std::array<uint32_t,26> registers{};uint32_t known=0;
                auto reg=[&](unsigned index,uint32_t& value){
                    if(!(known&(1u<<index))){uint64_t native=0;unsigned bits=0;
                        if(cpu.getReg(index,native,bits) || bits!=32)return false;
                        registers[index]=uint32_t(native);known|=1u<<index;
                    }
                    value=registers[index];return true;
                };
                uint32_t pc=0;if(!reg(15,pc) || refused.contains(pc))return uint64_t(0);
                const auto count=irq_readonly_plan::count(memory,writable,reg,maximum);
                // A remembered refusal only forces unit stepping. It never
                // authorizes execution if code/registers change later.
                if(count<=1)refused.insert(pc);
                return count;
            });
            return driver;
        };''')
    old='return std::make_unique<lqemu::CheckedCpuScheduler>('
    assert body.count(old)==2
    body=body.replace(old,'return planned(std::make_unique<lqemu::CheckedCpuScheduler>(')
    for old in ('std::move(progress),true);','std::move(progress),true);'):
        assert old in body
        body=body.replace(old,old[:-2]+'));',1)
    return '#include "irq_readonly_plan.hpp"\n#include <unordered_set>\n'+body


def main(extra=lambda code:code,scheduler_impl=scheduler,component_impl=component):
    code=BASE.read_text(encoding='utf-8')
    old='env=vc_environment();commands=[];artifacts={}'
    assert code.count(old)==1
    code=code.replace(old,'''commands=[];artifacts={};inputs[str(BASE.resolve())]=sha(BASE)
    planner=Path(__file__).with_name('irq_readonly_plan.hpp');inputs[str(planner.resolve())]=sha(planner)
    shutil.copy2(planner,out/planner.name);artifacts[str(out/planner.name)]=sha(out/planner.name)
    header=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.hpp';inputs[str(header)]=sha(header)
    text=header.read_text(encoding='utf-8')
    old='    CheckedCpuSession& session() { return m_cpu; }'
    assert text.count(old)==1
    text=text.replace(old,'    void setReadOnlyPlanner(std::function<uint64_t(CheckedCpuSession&,uint64_t)> plan) {m_readOnlyPlanner=std::move(plan); }\\n'+old)
    old='    bool m_stepPlanning=false,m_planPending=false;'
    assert text.count(old)==1
    text=text.replace(old,old+'\\n    std::function<uint64_t(CheckedCpuSession&,uint64_t)> m_readOnlyPlanner;\\n    uint64_t m_predictedUnits=0,m_predictionCalls=0,m_predictionBlocks=0,m_predictionUnits=0,m_predictionGrantRuns=0;\\n    bool planReadOnlyPrefix(uint64_t now,uint64_t horizon);')
    (out/header.name).write_bytes(text.encode('utf-8'));artifacts[str(out/header.name)]=sha(out/header.name)
    env=vc_environment();commands=[];artifacts.update({})''')
    # Keep the base builder's trace insertion, then install the same planner
    # in traced and untraced component variants.
    old="trace=compile('mmio-trace',original,'#include <cstdio>\\n'+body)"
    assert code.count(old)==1
    code=code.replace(old,"trace=compile('mmio-trace',original,'#include <cstdio>\\n'+component(body))\n    plain=compile('planned-component',original,component(original.read_text(encoding='utf-8')))\n    driverSource=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp'\n    driver=compile('planned-driver',driverSource,scheduler(driverSource.read_text(encoding='utf-8')))")
    old="variants=[('benchmark',[]),('traced',[trace])]"
    assert code.count(old)==1
    code=code.replace(old,"variants=[('benchmark',[plain,driver]),('traced',[trace,driver])]")
    old='currentCoreObjectGraph=True,productObjectsRebuilt=0'
    assert code.count(old)==1
    code=code.replace(old,'currentCoreObjectGraph=True,readOnlyFrontierExperiment=True,productionPromotion=False,productObjectsRebuilt=0')
    code=extra(code)
    exec(compile(code,str(BASE),'exec'),dict(__name__='__main__',__file__=__file__,BASE=BASE,scheduler=scheduler_impl,component=component_impl))


if __name__=='__main__':main()
