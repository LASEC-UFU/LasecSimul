"""Combine restricted wake planning, managed rollback and full CPU snapshots.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import build_irq_managed_failure as failure
import build_irq_frontier_experiment as frontier


def driver(body):
    body=failure.driver(body)
    if failure.managed.BASELINE:return body
    old='bool CheckedCpuScheduler::planReadOnlyPrefix(uint64_t now,uint64_t horizon)';assert body.count(old)==1
    body=body.replace(old,old[:-1]+',bool wake)')
    old='edgeNs(0)==now && horizon>now';assert body.count(old)==1
    body=body.replace(old,'(wake?edgeNs(0)<=now:edgeNs(0)==now) && horizon>now')
    old='''        sleeping(false);
        m_wakeJoin=static_cast<bool>(m_epoch);''';assert body.count(old)==1
    return body.replace(old,old+'\n        if(!m_epoch && planReadOnlyPrefix(now,m_scheduler.nextEventSnapshotNs(),true))return;')


def extra(code):
    code=failure.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})';assert code.count(old)==1
    code=code.replace(old,'''    builder=Path(__file__).with_name('build_managed_boundary_probe.py');inputs[str(builder.resolve())]=sha(builder)
    file=out/'CheckedCpuScheduler.hpp';text=file.read_text()
    old='bool planReadOnlyPrefix(uint64_t now,uint64_t horizon);';assert text.count(old)==1
    text=text.replace(old,'bool planReadOnlyPrefix(uint64_t now,uint64_t horizon,bool wake=false);')
    file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
    file=out/'managed_live_frontier.hpp';text=file.read_text()
    old='m_injectionMode=std::string_view(value)=="zero"?1:2;';assert text.count(old)==1
    text=text.replace(old,'m_injectionMode=std::string_view(value)=="zero"?1:std::string_view(value)=="irq"?3:2;')
    old='m_injectionMode && units>2';assert text.count(old)==1
    text=text.replace(old,'m_injectionMode && (m_injectionMode==3?(units==2 && scheduler.nowNs()>=10000):units>2)')
    old='(m_injectionMode==1?1:100)';assert text.count(old)==1
    text=text.replace(old,'(m_injectionMode==1 || m_injectionMode==3?1:100)')
    file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
'''+old)
    old="    shutil.copy2(state,out/state.name);artifacts[str(out/state.name)]=sha(out/state.name)";assert code.count(old)==1
    code=code.replace(old,old+"\n    from build_managed_boundary_probe import snapshot\n    file=out/state.name;file.write_bytes(snapshot(file.read_text()).encode());artifacts[str(file)]=sha(file)")
    old='    entryBody=managed_entry(entryBody)';assert code.count(old)==1
    code=code.replace(old,old+'''\n    entryBody=entryBody.replace('const bool service=backend==L"service",snapshot=argc==12;','const bool service=backend==L"service",snapshot=argc==12;nativeFullSnapshotEnabled=!service;')''')
    return code.replace('handledRecoveryFailure=True,','handledRecoveryFailure=True,instructionBoundaryProbe=True,fullPublicCpuSnapshots=True,')


def snapshot(body):
    old='    return {{"regs",registers}';assert body.count(old)==1
    return 'inline bool nativeFullSnapshotEnabled=true;\n'+body.replace(old,"""    std::string hex;
    if(nativeFullSnapshotEnabled){size_t needed=0;int rc=cpu->save(nullptr,0,needed);
    if((rc && rc!=-ENOSPC) || needed<288)throw std::runtime_error("full snapshot size query failed");
    std::vector<uint8_t> blob(needed);if(cpu->save(blob.data(),blob.size(),needed) || needed!=blob.size())throw std::runtime_error("full snapshot save failed");
    static const char* digits="0123456789abcdef";hex.reserve(blob.size()*2);
    for(auto value:blob){hex+=digits[value>>4];hex+=digits[value&15];}}
    return {{"fullSnapshotAvailable",nativeFullSnapshotEnabled},{"fullSnapshotHex",hex},{"regs",registers}""")


if __name__=='__main__':frontier.main(extra=extra,component_impl=failure.managed.component,scheduler_impl=driver)
