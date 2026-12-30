"""Private Core client for aggregate native receipts and read-only planning.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import build_irq_frontier_experiment as frontier

HERE=Path(__file__).resolve().parent


def session_source(body):
    old='    LqCpu* cpu=nullptr;';assert body.count(old)==1
    body=body.replace(old,'''    LqTestIrqRunFunction receiptRun=nullptr;
    LqTestIrqRunReceipt receiptCache{};
    bool cachedRegisters=false,verifyReceipt=false,receiptGuardsVerified=false;
'''+old)
    old='    m_state->api=api;\n    using IdleLookup='
    assert body.count(old)==1
    body=body.replace(old,'''    m_state->api=api;
    m_state->receiptRun=reinterpret_cast<LqTestIrqRunFunction>(GetProcAddress(module,"lq_test_irq_run_receipt"));
    m_state->verifyReceipt=std::getenv("LQEMU_TEST_VERIFY_RUN_RECEIPT")!=nullptr;
    using IdleLookup=''')
    old='return m_state->api->run(m_state->cpu,budget,&result);';assert body.count(old)==1
    body=body.replace(old,'m_state->cachedRegisters=false;'+old)
    old='return m_state->api->get_reg(m_state->cpu,reg,&value,&bits);';assert body.count(old)==1
    body=body.replace(old,'''if(m_state->cachedRegisters && (reg<16 || reg==25)){
    value=reg==25?m_state->receiptCache.xpsr:m_state->receiptCache.regs[reg];bits=32;return 0;}'''+old)
    old='int CheckedCpuSession::setReg(';assert body.count(old)==1
    body=body.replace(old,'''int CheckedCpuSession::runWithReceipt(uint64_t budget,LqTestIrqRunReceipt& out)
{
    if(const int status=accessStatus())return status;
    if(!m_state->receiptRun || m_state->service)return -ENOTSUP;
    m_state->cachedRegisters=false;
    if(m_state->verifyReceipt && !m_state->receiptGuardsVerified){
        LqTestIrqRunReceipt refused;std::memset(&refused,0xa5,sizeof(refused));
        const auto before=refused;uint64_t cyclesBefore=0,cyclesAfter=0;
        if(m_state->api->cycles(m_state->cpu,&cyclesBefore) ||
           m_state->receiptRun(m_state->cpu,64,sizeof(refused)-1,&refused)!=-EINVAL ||
           std::memcmp(&refused,&before,sizeof(refused)) ||
           m_state->receiptRun(m_state->cpu,64,sizeof(refused),nullptr)!=-EINVAL ||
           m_state->receiptRun(nullptr,64,sizeof(refused),&refused)!=-EINVAL ||
           std::memcmp(&refused,&before,sizeof(refused)) ||
           m_state->api->cycles(m_state->cpu,&cyclesAfter) || cyclesBefore!=cyclesAfter)
            throw std::runtime_error("aggregate refusal changed output or executed guest");
        m_state->receiptGuardsVerified=true;
    }
    LqTestIrqRunReceipt next{};
    const int status=m_state->receiptRun(m_state->cpu,budget,sizeof(next),&next);
    if(status<0)return status;
    if(next.struct_size!=sizeof(next) || next.version!=1 || next.reserved || next.sample_status)
        throw std::runtime_error("aggregate run sample invalid after guest execution");
    if(m_state->verifyReceipt){
        for(unsigned i=0;i<17;++i){uint64_t value=0;unsigned bits=0;
            const unsigned index=i==16?25:i;
            if(m_state->api->get_reg(m_state->cpu,index,&value,&bits) || bits!=32 ||
               value!=(i==16?next.xpsr:next.regs[i]))throw std::runtime_error("aggregate register sample differs from GDB");
        }
        uint64_t counter=0;LqCpuIdleState idle{};
        if(m_state->api->cycles(m_state->cpu,&counter) || counter!=next.absolute_cycles ||
           m_state->idleApi->query(m_state->cpu,&idle) || idle.deadline_ps!=next.idle.deadline_ps ||
           idle.sleeping!=next.idle.sleeping || idle.own.now_ps!=next.idle.own.now_ps ||
           idle.own.period_num!=next.idle.own.period_num || idle.own.denominator!=next.idle.own.denominator ||
           idle.own.phase!=next.idle.own.phase || idle.own.frequency_hz!=next.idle.own.frequency_hz)
            throw std::runtime_error("aggregate clock/counter sample differs from separate query");
    }
    m_state->receiptCache=next;m_state->cachedRegisters=true;out=next;return status;
}
'''+old)
    # Every external mutation already passes this common access guard. A
    # refused mutation also invalidates the optimization; it never authorizes
    # using an old register sample after reset/debug/IRQ/clock application.
    old='int CheckedCpuSession::accessStatus(bool external,const simulation::AcceptedAccessPermit* permit) const\n{'
    assert body.count(old)==1
    replacement=old+'\n    if(const int status=ownerStatus())return status;'
    expected=old+'\n    if(const int status=ownerStatus())return status;'
    assert body.count(expected)==1
    body=body.replace(expected,replacement+'\n    if(external)m_state->cachedRegisters=false;')
    return '#include <cstdlib>\n#include <cstring>\n'+body


def scheduler_source(body):
    body=frontier.scheduler(body)
    old=':m_cpu.run(budget,run);';assert body.count(old)==1
    body=body.replace(old,':runWithReceipt(budget,run);')
    old='int CheckedCpuScheduler::runAdmitted(';assert body.count(old)==1
    body=body.replace(old,'''int CheckedCpuScheduler::runWithReceipt(uint64_t budget,LqCpuCheckedRun& out)
{
    m_haveReceipt=false;
    if(m_epoch)return m_cpu.run(budget,out);
    const int status=m_cpu.runWithReceipt(budget,m_runReceipt);
    if(status==-ENOTSUP)return m_cpu.run(budget,out);
    if(status<0)return status;
    m_haveReceipt=true;out=m_runReceipt.run;return status;
}
'''+old)
    old='if(m_cpu.cycles(native) || native!=m_result.cycles)';assert body.count(old)==1
    body=body.replace(old,'if((m_accountReceipt?(native=m_runReceipt.absolute_cycles,0):m_cpu.cycles(native)) || native!=m_result.cycles)')
    old='        account(run.result.cycles,run.result.instructions,budget);';assert body.count(old)==1
    body=body.replace(old,'        m_accountReceipt=m_haveReceipt;\n'+old+'\n        m_accountReceipt=false;')
    old='if(planReadOnlyPrefix(now,m_scheduler.nextEventSnapshotNs()))return;';assert body.count(old)==1
    body=body.replace(old,'if(planReadOnlyPrefix(now,m_scheduler.nextEventSnapshotNs(),true))return;')
    old='bool CheckedCpuScheduler::planReadOnlyPrefix(uint64_t now,uint64_t horizon)';assert body.count(old)==1
    body=body.replace(old,old[:-1]+',bool fresh)')
    old='if(m_cpu.queryIdle(native) || native.sleeping)return false;';assert body.count(old)==1
    body=body.replace(old,'''if(fresh && m_haveReceipt)native=m_runReceipt.idle;
            else if(m_cpu.queryIdle(native))return false;
            if(native.sleeping)return false;''')
    return body


def extra_builder(code):
    old='env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,'''receiptHeader=Path('''+repr(str(HERE/'irq_run_receipt.h'))+''')
    receiptTool=Path('''+repr(str(Path(__file__).resolve()))+''')
    inputs[str(receiptHeader)]=sha(receiptHeader);inputs[str(receiptTool)]=sha(receiptTool)
    shutil.copy2(receiptHeader,out/receiptHeader.name);artifacts[str(out/receiptHeader.name)]=sha(out/receiptHeader.name)
    sessionHeader=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.hpp';inputs[str(sessionHeader)]=sha(sessionHeader)
    text=sessionHeader.read_text(encoding='utf-8')
    marker='    int idle(uint64_t maximum,'
    assert text.count(marker)==1
    text=text.replace(marker,'    int runWithReceipt(uint64_t,LqTestIrqRunReceipt&);\\n'+marker)
    text='#include "irq_run_receipt.h"\\n'+text
    (out/sessionHeader.name).write_bytes(text.encode('utf-8'));artifacts[str(out/sessionHeader.name)]=sha(out/sessionHeader.name)
    driverHeader=out/'CheckedCpuScheduler.hpp';text=driverHeader.read_text(encoding='utf-8')
    marker='    bool planReadOnlyPrefix(uint64_t now,uint64_t horizon);'
    assert text.count(marker)==1
    text=text.replace(marker,'    bool planReadOnlyPrefix(uint64_t now,uint64_t horizon,bool fresh=false);\\n    LqTestIrqRunReceipt m_runReceipt{};\\n    bool m_haveReceipt=false,m_accountReceipt=false;\\n    int runWithReceipt(uint64_t,LqCpuCheckedRun&);')
    driverHeader.write_bytes(text.encode('utf-8'));artifacts[str(driverHeader)]=sha(driverHeader)
    env=vc_environment();commands=[];artifacts.update({})''')
    old="variants=[('benchmark',[plain,driver]),('traced',[trace,driver])]";assert code.count(old)==1
    code=code.replace(old,"sessionSource=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp'\n    import sys\n    sys.path.insert(0,"+repr(str(HERE))+")\n    from build_irq_receipt_experiment import session_source\n    session=compile('receipt-session',sessionSource,session_source(sessionSource.read_text(encoding='utf-8')))\n    variants=[('benchmark',[plain,driver,session]),('traced',[trace,driver,session])]")
    old='readOnlyFrontierExperiment=True,productionPromotion=False';assert code.count(old)==1
    code=code.replace(old,'readOnlyFrontierExperiment=True,aggregateRunReceipt=True,productionPromotion=False')
    return code


if __name__=='__main__':frontier.main(extra=extra_builder,scheduler_impl=scheduler_source)
