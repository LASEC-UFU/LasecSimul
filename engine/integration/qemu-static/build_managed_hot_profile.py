"""Sample the real managed pilot and identify unit-stepped PCs, not throughput.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
import build_irq_managed_failure as failure
import build_irq_frontier_experiment as frontier


def scope(body,pattern,index):
    body,count=re.subn(pattern,lambda m:m[0]+'\n    managed_hot_profile::Scope hot('+str(index)+');',body)
    assert count==1,(pattern,count);return body


def component(body):
    body=failure.managed.component(body)
    old='const auto count=state->plan(';assert body.count(old)==1
    body=body.replace(old,'managed_hot_profile::data.currentPc=uint32_t(pc);'+old)
    old='if(count<=1)refused.insert(uint32_t(pc));return count;';assert body.count(old)==1
    body=body.replace(old,'managed_hot_profile::plan(uint32_t(pc),count);'+old)
    old='            },[this](uint64_t at){';assert body.count(old)==1
    body=body.replace(old,old+'\n                  managed_hot_profile::Scope hot(7);')
    body=scope(body,r'void afterIo\(uint64_t at\)\s*\{',8)
    return '#include "managed_hot_profile.hpp"\n'+body


def driver(body):
    body=failure.driver(body)
    body=scope(body,r'void CheckedCpuScheduler::pump\(\) noexcept\n\{',0)
    body=scope(body,r'void CheckedCpuScheduler::account\([^\n]+\)\n\{',6)
    return '#include "managed_hot_profile.hpp"\n'+body


def session(body):
    body=failure.managed.session(body)
    old='    int rc=m_state->liveApi->execute(';assert body.count(old)==1
    body=body.replace(old,'''    if(!future){uint64_t pc=0;unsigned bits=0;
        if(getReg(15,pc,bits) || bits!=32)throw std::runtime_error("profile normal PC query failed");
        managed_hot_profile::normal(uint32_t(pc));}
    managed_hot_profile::Scope hot(1);
'''+old)
    old='if(!rc)m_state->lastLive=out;return rc;';assert body.count(old)==2
    body=body.replace(old,'if(future && !rc)managed_hot_profile::future(out.run_status,out.prepare_status,out.run.result.stop,out.blocked,out.end_cycles-out.start_cycles);'+old,1)
    for name,index in (('liveResolve',2),('setIrq',3),('getReg',4),('queryIdle',5)):
        body=scope(body,r'int CheckedCpuSession::'+name+r'\([^\n]+\)\n\{',index)
    return '#include "managed_hot_profile.hpp"\n'+body


def extra(code):
    assert not failure.managed.BASELINE
    code=failure.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,'''    for name in ('managed_hot_profile.hpp','build_managed_hot_profile.py'):
        file=Path(__file__).with_name(name);inputs[str(file.resolve())]=sha(file)
        if file.suffix=='.hpp':shutil.copy2(file,out/file.name);artifacts[str(out/file.name)]=sha(out/file.name)
'''+old)
    code=code.replace('from build_irq_managed_live import session','from build_managed_hot_profile import session')
    return code.replace('handledRecoveryFailure=True,','handledRecoveryFailure=True,sampledManagedHotPath=True,throughputEvidence=False,')


if __name__=='__main__':frontier.main(extra=extra,component_impl=component,scheduler_impl=driver)
