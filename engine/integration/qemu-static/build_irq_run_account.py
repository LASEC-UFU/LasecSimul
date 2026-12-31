"""Private IRQ client removing per-run duplicate counter dispatch only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import sys
import build_irq_frontier_experiment as frontier
import build_irq_native_probe_experiment as snapshot

BASELINE=snapshot.BASELINE
# Reuse accepted warm/end CPU snapshots, never install the rejected planner.
snapshot.BASELINE=True
HERE=Path(__file__).resolve().parent


def session(body):
    body=body.replace('    LqCpu* cpu=nullptr;','    LqRunAccountFunction accountRun=nullptr;\n    bool verifyAccount=false;\n    LqCpu* cpu=nullptr;',1)
    old='    m_state->api=api;\n    using IdleLookup=';assert body.count(old)==1
    body=body.replace(old,'''    m_state->api=api;
    m_state->accountRun=reinterpret_cast<LqRunAccountFunction>(GetProcAddress(module,"lq_test_run_account"));
    m_state->verifyAccount=std::getenv("LQEMU_TEST_VERIFY_ACCOUNT")!=nullptr;
    using IdleLookup=''')
    old='int CheckedCpuSession::setReg(';assert body.count(old)==1
    body=body.replace(old,'''int CheckedCpuSession::runAccount(uint64_t budget,LqRunAccountReceipt& out)
{
    if(const int status=accessStatus())return status;
    if(!m_state->accountRun || m_state->service)return -ENOTSUP;
    LqRunAccountReceipt receipt{};
    const int status=m_state->accountRun(m_state->cpu,budget,sizeof(receipt),&receipt);
    if(status<0)return status;
    if(receipt.struct_size!=sizeof(receipt) || receipt.version!=1 || receipt.reserved)
        throw std::runtime_error("minimal run receipt layout invalid");
    if(m_state->verifyAccount){uint64_t counter=0;
        if(m_state->api->cycles(m_state->cpu,&counter) || counter!=receipt.absolute_cycles)
            throw std::runtime_error("minimal run counter differs from separate query");}
    out=receipt;return status;
}
'''+old)
    return '#include <cstdlib>\n#include "run_account_receipt.h"\n'+body


def driver(body):
    if BASELINE:return body
    old=':m_cpu.run(budget,run);';assert body.count(old)==1
    body=body.replace(old,':runAccount(budget,run);')
    old='if(m_cpu.cycles(native) || native!=m_result.cycles)';assert body.count(old)==1
    body=body.replace(old,'if((m_accountReceipt?(native=m_runAccount.absolute_cycles,0):m_cpu.cycles(native)) || native!=m_result.cycles)')
    old='        account(run.result.cycles,run.result.instructions,budget);';assert body.count(old)==1
    body=body.replace(old,'        m_accountReceipt=m_haveAccount;\n'+old+'\n        m_accountReceipt=false;')
    old='int CheckedCpuScheduler::runAdmitted(';assert body.count(old)==1
    body=body.replace(old,'''int CheckedCpuScheduler::runAccount(uint64_t budget,LqCpuCheckedRun& out)
{
    m_haveAccount=false;
    if(m_epoch)return m_cpu.run(budget,out);
    int status=m_cpu.runAccount(budget,m_runAccount);
    if(status==-ENOTSUP)return m_cpu.run(budget,out);
    if(status<0)return status;
    out=m_runAccount.run;m_haveAccount=true;return status;
}
'''+old)
    return body


def extra(code):
    code=snapshot.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,'''    file=Path(__file__).with_name('run_account_receipt.h');inputs[str(file.resolve())]=sha(file)
    shutil.copy2(file,out/file.name);artifacts[str(out/file.name)]=sha(out/file.name)
    header=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.hpp';text=header.read_text(encoding='utf-8');inputs[str(header)]=sha(header)
    marker='    int idle(uint64_t maximum,';assert text.count(marker)==1
    text=text.replace(marker,'    int runAccount(uint64_t,LqRunAccountReceipt&);\\n'+marker)
    file=out/header.name;file.write_bytes(('#include "run_account_receipt.h"\\n'+text).encode());artifacts[str(file)]=sha(file)
    file=out/'CheckedCpuScheduler.hpp';text=file.read_text(encoding='utf-8')
    marker='    bool m_stepPlanning=false,m_planPending=false;';assert text.count(marker)==1
    text=text.replace(marker,marker+'\\n    LqRunAccountReceipt m_runAccount{};\\n    bool m_haveAccount=false,m_accountReceipt=false;\\n    int runAccount(uint64_t,LqCpuCheckedRun&);')
    file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
'''+old)
    old="variants=[('benchmark',[plain,driver]),('traced',[trace,driver])]";assert code.count(old)==1
    code=code.replace(old,"sessionSource=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp'\n    from build_irq_run_account import session\n    client=compile('account-session',sessionSource,session(sessionSource.read_text(encoding='utf-8')))\n    variants=[('benchmark',[plain,driver,client]),('traced',[trace,driver,client])]")
    code=code.replace('nativeProbeExperiment=False,','minimalRunAccounting='+str(not BASELINE)+',')
    return code


if __name__=='__main__':frontier.main(extra=extra,component_impl=snapshot.component,scheduler_impl=driver)
