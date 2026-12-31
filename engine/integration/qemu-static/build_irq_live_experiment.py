"""Closed static IRQ pilot with live private CPU/RAM and sparse publication.
No general observer/producer closure or asynchronous recovery is certified.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import build_irq_frontier_experiment as frontier
import build_irq_retained_experiment as retained
import sys

BASELINE=retained.BASELINE
CORRUPT='--corrupt-counter' in sys.argv
if CORRUPT:sys.argv.remove('--corrupt-counter')


def session(body):
    old='    LqCpu* cpu=nullptr;';assert body.count(old)==1
    body=body.replace(old,'    const LqLiveApi* liveApi=nullptr;\n    LqLiveReceipt lastLive{};\n    bool verifyLiveAccount=false;\n'+old)
    old='int CheckedCpuSession::setReg(';assert body.count(old)==1
    body=body.replace(old,'''int CheckedCpuSession::liveBind(std::span<const LqLiveBinding> bindings,uint64_t revision)
{
    if(const int status=accessStatus())return status;
    if(m_state->service || !m_state->module)return -ENOTSUP;
    auto lookup=reinterpret_cast<LqLiveLookup>(GetProcAddress(static_cast<HMODULE>(m_state->module),"lq_test_live_block_api"));
    auto api=lookup?lookup(1):nullptr;
    if(!api || api->struct_size!=sizeof(*api) || api->version!=1 || !api->bind || !api->execute || !api->resolve)return -ENOTSUP;
    m_state->liveApi=api;m_state->verifyLiveAccount=std::getenv("LQEMU_TEST_VERIFY_LIVE_ACCOUNT")!=nullptr;
    return api->bind(m_state->cpu,bindings.data(),uint32_t(bindings.size()),revision);
}
int CheckedCpuSession::liveExecute(bool future,uint64_t budget,uint64_t accepted,uint64_t revision,LqLiveReceipt& out)
{
    if(const int status=accessStatus())return status;
    if(!m_state->liveApi)return -ENOTSUP;
    int rc=m_state->liveApi->execute(m_state->cpu,future,budget,accepted,revision,sizeof(out),&out);
    if(!rc)m_state->lastLive=out;return rc;
}
int CheckedCpuSession::liveResolve(uint64_t token,bool commit,uint64_t accepted,uint64_t revision,LqLiveReceipt& out)
{
    if(const int status=accessStatus())return status;
    if(!m_state->liveApi)return -ENOTSUP;
    int rc=m_state->liveApi->resolve(m_state->cpu,token,commit,accepted,revision,sizeof(out),&out);
    if(!rc)m_state->lastLive=out;return rc;
}
int CheckedCpuSession::liveCounter(uint64_t& out)
{
    if(const int status=accessStatus())return status;
    const auto& receipt=m_state->lastLive;
    if(!m_state->liveApi || receipt.struct_size!=sizeof(receipt) || receipt.version!=1 || receipt.token ||
       (receipt.stage!=LQ_LIVE_STEP && receipt.stage!=LQ_LIVE_ACCEPTED))return -EINVAL;
    if(m_state->verifyLiveAccount){
        uint64_t counter=0;LqCpuClockState clock{};
        if(m_state->api->cycles(m_state->cpu,&counter) || counter!=receipt.end_cycles ||
           m_state->clockApi->get(m_state->cpu,&clock) || std::memcmp(&clock,&receipt.own,sizeof(clock)))
            throw std::runtime_error("live aggregate counter or clock differs from separate query");
    }
    out=receipt.end_cycles;return 0;
}
'''+old)
    if CORRUPT:body=body.replace('out=receipt.end_cycles;return 0;','out=receipt.end_cycles+1;return 0;')
    return '#include <cstring>\n#include <cstdlib>\n'+body


def component(body):
    if BASELINE:return retained.snapshot.component(body)
    marker='    std::unique_ptr<lqemu::CheckedCpuScheduler> m_driver;';assert body.count(marker)==1
    body=body.replace(marker,'    std::shared_ptr<live_frontier::State> m_closedLive;\n'+marker)
    old='        auto progress=[this](uint64_t at){publishPosition(at);};';assert body.count(old)==1
    body=body.replace(old,old+'''
        auto planned=[this](std::unique_ptr<lqemu::CheckedCpuScheduler> driver){
            native_frontier_probe::observedCpu=&driver->session();
            if(m_image.serviceBinding || m_image.model!="cortex-m4f")return driver;
            m_closedLive=std::make_shared<live_frontier::State>(m_image.memory);auto state=m_closedLive;
            driver->setReadOnlyPlanner([this,state,refused=std::unordered_set<uint32_t>{}](lqemu::CheckedCpuSession& cpu,uint64_t maximum) mutable {
                uint64_t pc=0;unsigned bits=0;
                if(cpu.getReg(15,pc,bits) || bits!=32 || refused.contains(uint32_t(pc)))return uint64_t(0);
                const auto count=state->plan(m_owner.m_scheduler,cpu,maximum);
                if(count<=1)refused.insert(uint32_t(pc));return count;
            });
            driver->setLiveRunner([state](lqemu::CheckedCpuSession& cpu,uint64_t at,uint64_t budget,LqCpuCheckedRun& out){return state->accept(cpu,at,budget,out);},
                [state](lqemu::CheckedCpuSession& cpu,uint64_t at,uint64_t budget,LqCpuCheckedRun& out){return state->normal(cpu,at,budget,out);},
                [state](lqemu::CheckedCpuSession& cpu){state->discard(cpu);});
            return driver;
        };''')
    old='return std::make_unique<lqemu::CheckedCpuScheduler>(';assert body.count(old)==2
    body=body.replace(old,'return planned(std::make_unique<lqemu::CheckedCpuScheduler>(')
    old='std::move(progress),true);';assert body.count(old)==2;body=body.replace(old,'std::move(progress),true));')
    old='''            for(const auto& map:m_image.memory){
                if(map.managed){''';assert body.count(old)==1
    body=body.replace(old,'''            for(const auto& map:m_image.memory){
                if(m_closedLive){const int s=m_closedLive->map(cpu,map);if(s)return s;continue;}
                if(map.managed){''')
    old='            const int reset=cpu.reset(LQ_RESET_POWER);if(reset)return reset;';assert body.count(old)==1
    body=body.replace(old,old+'\n            if(m_closedLive){const int s=m_closedLive->bind(cpu,m_owner.m_scheduler.nowNs());if(s)return s;}')
    return '#include "live_frontier.hpp"\n'+body


def driver(body):
    body=retained.driver(body)
    if BASELINE:return body
    old='if(m_cpu.cycles(native) || native!=m_result.cycles)';assert body.count(old)==1
    body=body.replace(old,'if((m_liveAccounting?m_cpu.liveCounter(native):m_cpu.cycles(native)) || native!=m_result.cycles)')
    old='        account(run.result.cycles,run.result.instructions,budget);';assert body.count(old)==1
    body=body.replace(old,'        m_liveAccounting=bool(m_liveNormal);\n'+old+'\n        m_liveAccounting=false;')
    old='''    return m_cpu.run(budget,out);
}
int CheckedCpuScheduler::runAdmitted(''';assert body.count(old)==1
    body=body.replace(old,'''    if(m_liveNormal){const auto now=m_scheduler.nowNs();
        if(now>maximumNs || static_cast<LqTime>(now*1000)<m_originPs)throw std::overflow_error("live normal accepted time invalid");
        return m_liveNormal(m_cpu,uint64_t(static_cast<LqTime>(now*1000)-m_originPs),budget,out);
    }
    return m_cpu.run(budget,out);
}
int CheckedCpuScheduler::runAdmitted(''')
    return body


def extra(code):
    code=retained.snapshot.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,'''    builder=Path(__file__).with_name('build_irq_live_experiment.py');inputs[str(builder.resolve())]=sha(builder)
    inherited=Path(__file__).with_name('build_irq_retained_experiment.py');inputs[str(inherited.resolve())]=sha(inherited)
    for name in ('live_block.h','live_frontier.hpp'):
        file=Path(__file__).with_name(name);inputs[str(file.resolve())]=sha(file)
        shutil.copy2(file,out/name);artifacts[str(out/name)]=sha(out/name)
    header=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.hpp';inputs[str(header)]=sha(header);text=header.read_text(encoding='utf-8')
    marker='    int idle(uint64_t maximum,';assert text.count(marker)==1
    text=text.replace(marker,'    int liveBind(std::span<const LqLiveBinding>,uint64_t);\\n    int liveExecute(bool,uint64_t,uint64_t,uint64_t,LqLiveReceipt&);\\n    int liveResolve(uint64_t,bool,uint64_t,uint64_t,LqLiveReceipt&);\\n    int liveCounter(uint64_t&);\\n'+marker)
    file=out/header.name;file.write_bytes(('#include "live_block.h"\\n'+text).encode());artifacts[str(file)]=sha(file)
    file=out/'CheckedCpuScheduler.hpp';text=file.read_text(encoding='utf-8')
    marker='    CheckedCpuSession& session()';assert text.count(marker)==1
    text=text.replace(marker,'    void setLiveRunner(std::function<bool(CheckedCpuSession&,uint64_t,uint64_t,LqCpuCheckedRun&)> resolve,std::function<int(CheckedCpuSession&,uint64_t,uint64_t,LqCpuCheckedRun&)> normal,std::function<void(CheckedCpuSession&)> discard) {m_retainedResolver=std::move(resolve);m_liveNormal=std::move(normal);m_retainedDiscard=std::move(discard); }\\n'+marker)
    marker='    bool m_stepPlanning=false,m_planPending=false;';assert text.count(marker)==1
    text=text.replace(marker,marker+'\\n    std::function<bool(CheckedCpuSession&,uint64_t,uint64_t,LqCpuCheckedRun&)> m_retainedResolver;\\n    std::function<int(CheckedCpuSession&,uint64_t,uint64_t,LqCpuCheckedRun&)> m_liveNormal;\\n    std::function<void(CheckedCpuSession&)> m_retainedDiscard;\\n    bool m_liveAccounting=false;\\n    int runRetained(uint64_t,LqCpuCheckedRun&);')
    file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
'''+old)
    old="variants=[('benchmark',[plain,driver]),('traced',[trace,driver])]";assert code.count(old)==1
    code=code.replace(old,"sessionSource=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp'\n    from build_irq_live_experiment import session\n    client=compile('live-session',sessionSource,session(sessionSource.read_text(encoding='utf-8')))\n    variants=[('benchmark',[plain,driver,client]),('traced',[trace,driver,client])]")
    code=code.replace('nativeProbeExperiment=False,','livePrefixExperiment='+str(not BASELINE)+',liveAggregateCounter=True,liveCounterCorrupt='+str(CORRUPT)+',')
    return code


if __name__=='__main__':frontier.main(extra=extra,component_impl=component,scheduler_impl=driver)
