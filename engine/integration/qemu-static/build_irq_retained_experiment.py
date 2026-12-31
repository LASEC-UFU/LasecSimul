"""Closed static IRQ pilot: retain the TCG prefix instead of replaying it.
No asynchronous recovery, observer closure or production acceptance is implied.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import sys
import build_irq_frontier_experiment as frontier
import build_irq_native_probe_experiment as snapshot

BASELINE=snapshot.BASELINE
snapshot.BASELINE=True


def session(body):
    old='int CheckedCpuSession::setReg(';assert body.count(old)==1
    body=body.replace(old,'''int CheckedCpuSession::retainedResult(uint32_t op,uint64_t token,uint64_t accepted,LqRetainedReceipt& out,const simulation::AcceptedAccessPermit* permit)
{
    if(const int status=accessStatus(false,permit))return status;
    if(m_state->service || !m_state->module)return -ENOTSUP;
    auto fn=reinterpret_cast<LqRetainedFunction>(GetProcAddress(static_cast<HMODULE>(m_state->module),"lq_test_retained_block"));
    return fn?fn(m_state->cpu,op,token,accepted,sizeof(out),&out):-ENOTSUP;
}
'''+old)
    return body


def component(body):
    if BASELINE:return snapshot.component(body)
    old='        auto progress=[this](uint64_t at){publishPosition(at);};';assert body.count(old)==1
    body=body.replace(old,old+'''
        auto planned=[this](std::unique_ptr<lqemu::CheckedCpuScheduler> driver){
            native_frontier_probe::observedCpu=&driver->session();
            if(m_image.serviceBinding || m_image.model!="cortex-m4f")return driver;
            auto state=std::make_shared<retained_frontier::State>();
            driver->setReadOnlyPlanner([this,state,refused=std::unordered_set<uint32_t>{}](lqemu::CheckedCpuSession& cpu,uint64_t maximum) mutable {
                uint64_t pc=0;unsigned bits=0;
                if(cpu.getReg(15,pc,bits) || bits!=32 || refused.contains(uint32_t(pc)))return uint64_t(0);
                const auto count=state->plan(m_owner.m_scheduler,cpu,maximum);
                // Refusing another attempt only selects ordinary stepping.
                if(count<=1)refused.insert(uint32_t(pc));
                return count;
            });
            driver->setRetainedResolver([state](lqemu::CheckedCpuSession& cpu,uint64_t accepted,uint64_t budget,LqCpuCheckedRun& out){
                return state->resolve(cpu,accepted,budget,out);
            },[state](lqemu::CheckedCpuSession& cpu){state->discard(cpu);});
            return driver;
        };''')
    old='return std::make_unique<lqemu::CheckedCpuScheduler>(';assert body.count(old)==2
    body=body.replace(old,'return planned(std::make_unique<lqemu::CheckedCpuScheduler>(')
    old='std::move(progress),true);';assert body.count(old)==2
    return '#include "retained_frontier.hpp"\n#include <unordered_set>\n'+body.replace(old,'std::move(progress),true));')


def driver(body):
    if BASELINE:return body
    body=frontier.scheduler(body)
    old='''            uint64_t predicted=m_readOnlyPlanner(m_cpu,units);
            if(predicted>units)throw std::logic_error("read-only planner exceeded frontier");
            if(predicted<=1)return false;
''';assert body.count(old)==1;body=body.replace(old,'')
    old='            predicted=std::min(predicted,units);';assert body.count(old)==1
    body=body.replace(old,'''            if(units<=1)return false;
            if(m_board.beforeRun)m_board.beforeRun(now);
            m_inputWakePending.store(false,std::memory_order_release);
            uint64_t predicted=m_readOnlyPlanner(m_cpu,units);
            if(predicted>units)throw std::logic_error("retained planner exceeded frontier");''')
    old=':m_cpu.run(budget,run);';assert body.count(old)==1
    body=body.replace(old,':runRetained(budget,run);')
    old='int CheckedCpuScheduler::runAdmitted(';assert body.count(old)==1
    body=body.replace(old,'''int CheckedCpuScheduler::runRetained(uint64_t budget,LqCpuCheckedRun& out)
{
    if(m_retainedResolver){
        if(m_clock.now_ps<m_originPs)throw std::logic_error("retained own clock precedes origin");
        const auto now=m_scheduler.nowNs();
        if(now>maximumNs || static_cast<LqTime>(now*1000)<m_originPs)throw std::overflow_error("retained accepted time invalid");
        if(m_retainedResolver(m_cpu,uint64_t(static_cast<LqTime>(now*1000)-m_originPs),budget,out))return 0;
    }
    return m_cpu.run(budget,out);
}
'''+old)
    for old in ('void CheckedCpuScheduler::complete()\n{','int CheckedCpuScheduler::abort()\n{'):
        assert body.count(old)==1;body=body.replace(old,old+'\n    if(m_retainedDiscard)m_retainedDiscard(m_cpu);')
    return body


def extra(code):
    code=snapshot.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,'''    builder=Path(__file__).with_name('build_irq_retained_experiment.py');inputs[str(builder.resolve())]=sha(builder)
    for name in ('retained_block.h','retained_frontier.hpp'):
        file=Path(__file__).with_name(name);inputs[str(file.resolve())]=sha(file)
        shutil.copy2(file,out/name);artifacts[str(out/name)]=sha(out/name)
    header=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.hpp';inputs[str(header)]=sha(header);text=header.read_text(encoding='utf-8')
    marker='    int idle(uint64_t maximum,';assert text.count(marker)==1
    text=text.replace(marker,'    int retainedResult(uint32_t,uint64_t,uint64_t,LqRetainedReceipt&,const simulation::AcceptedAccessPermit* permit=nullptr);\\n'+marker)
    file=out/header.name;file.write_bytes(('#include "retained_block.h"\\n'+text).encode());artifacts[str(file)]=sha(file)
    file=out/'CheckedCpuScheduler.hpp';text=file.read_text(encoding='utf-8')
    marker='    CheckedCpuSession& session()';assert text.count(marker)==1
    text=text.replace(marker,'    void setRetainedResolver(std::function<bool(CheckedCpuSession&,uint64_t,uint64_t,LqCpuCheckedRun&)> resolve,std::function<void(CheckedCpuSession&)> discard) {m_retainedResolver=std::move(resolve);m_retainedDiscard=std::move(discard); }\\n'+marker)
    marker='    bool m_stepPlanning=false,m_planPending=false;';assert text.count(marker)==1
    text=text.replace(marker,marker+'\\n    std::function<bool(CheckedCpuSession&,uint64_t,uint64_t,LqCpuCheckedRun&)> m_retainedResolver;\\n    std::function<void(CheckedCpuSession&)> m_retainedDiscard;\\n    int runRetained(uint64_t,LqCpuCheckedRun&);')
    file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
'''+old)
    old="variants=[('benchmark',[plain,driver]),('traced',[trace,driver])]";assert code.count(old)==1
    code=code.replace(old,"sessionSource=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp'\n    from build_irq_retained_experiment import session\n    client=compile('retained-session',sessionSource,session(sessionSource.read_text(encoding='utf-8')))\n    variants=[('benchmark',[plain,driver,client]),('traced',[trace,driver,client])]")
    code=code.replace('nativeProbeExperiment=False,','retainedPrefixExperiment='+str(not BASELINE)+',')
    return code


if __name__=='__main__':frontier.main(extra=extra,component_impl=component,scheduler_impl=driver)
