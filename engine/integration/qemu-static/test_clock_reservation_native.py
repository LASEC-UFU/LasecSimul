"""Privately compile and test clock reservation against the accepted native graph.
No accepted provider or source bundle is modified. No throughput measurement.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
from native_packet_sdk import sha, save, environment
from prepare_provider_resources import dependencies
from test_context_retirement import verify


def replace_once(text,old,new):
    assert text.count(old)==1,old
    return text.replace(old,new)


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','snapshot','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    base=json.loads(a.native.read_text(encoding='utf-8'))
    snapshot=json.loads(a.snapshot.read_text(encoding='utf-8'))
    verify(base)
    assert snapshot['passed'] and snapshot['functionalProcesses']==12
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    project=Path(__file__).resolve().parents[3]
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.snapshot,Path(__file__))}
    generated,artifacts,commands={},{},[]
    for name in ('clock_reservation.h','clock_reservation.inc'):
        f=project/'engine/cpu/tcg'/name;inputs[str(f)]=sha(f)
    for name in ('tcg-clock-reservation-hook.inc','cpu_checked_clock_reservation_client.c',
                 'cpu_checked_snapshot_time_client.c'):
        f=(Path(__file__).parent/name if name.endswith('.inc') else project/'engine/tests'/name)
        inputs[str(f)]=sha(f)
    descriptor=next(Path(f).resolve() for f in snapshot['inputs'] if f.endswith('.lqchip'))
    for f,h in snapshot['inputs'].items():
        assert sha(f)==h,f
    inputs[str(descriptor)]=sha(descriptor)
    reference_exe=Path(next(iter(snapshot['artifacts'])))
    assert sha(reference_exe)==snapshot['artifacts'][str(reference_exe)]
    inputs[str(reference_exe)]=sha(reference_exe)
    rows=[]
    for row in base['commands']:
        if '-c' not in row['command']:continue
        f=Path(row['command'][row['command'].index('-c')+1])
        if not f.is_absolute():f=(Path(row['cwd'])/f).resolve()
        if f.name=='clock-composed.c':rows.append((f,row))
    assert len(rows)==1
    original,row=rows[0]
    composed=original.read_text(encoding='utf-8')
    capture=Path(re.findall(r'#include "([^"]*clock_capture\.inc)"',composed)[0])
    allowed={Path(f).resolve():h for group in ('sourceHashes','externalHashes','dependencyHashes') for f,h in base[group].items()}
    assert sha(capture)==allowed[capture.resolve()]
    capture_text=replace_once(capture.read_text(encoding='utf-8'),
        'int lq_tcg_clock_capture(CPUState *cpu, LqTcgClockSample *out)',
        'int lq_tcg_clock_capture_uninstrumented(CPUState *, LqTcgClockSample *);\n'
        'int lq_tcg_clock_capture_uninstrumented(CPUState *cpu, LqTcgClockSample *out)')
    restore=Path(re.findall(r'#include "([^"]*clock_restore\.inc)"',composed)[0])
    assert sha(restore)==allowed[restore.resolve()]
    restore_text=replace_once(restore.read_text(encoding='utf-8'),'#include "clock_restore.h"',
        '#include "clock_restore.h"\n#include "clock_reservation.h"')
    restore_text=replace_once(restore_text,
        'int lq_tcg_clock_publish_completed_single(CPUState *cpu)\n{\n    LqTcgClockSample current;\n    int status = lq_tcg_clock_capture(cpu, &current);',
        'int lq_tcg_clock_publish_completed_single(CPUState *cpu)\n{\n'
        '    bool deferred;\n    int status=lq_tcg_clock_reservation_publication(cpu,&deferred);\n'
        '    if(status || deferred)return status;\n'
        '    LqTcgClockSample current;\n    status = lq_tcg_clock_capture(cpu, &current);')
    env=environment(Path(base['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):
            env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'

    def run(name,cmd,cwd=out,expected=(0,)):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=result.returncode,
            expected=list(expected),log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace')
        assert result.returncode in expected,(name,body[-5000:])
        return body,result.returncode

    def write(file,body):
        file.write_bytes(body.encode('utf-8'));generated[str(file)]=sha(file)
        allowed[file.resolve()]=sha(file)

    # One compile at a time. Six variants change the same single native unit.
    providers={}
    for variant in ('normal','drop-own','drop-phase','drop-freeze','drop-token','drop-cancel'):
        folder=out/variant;folder.mkdir()
        inc=(project/'engine/cpu/tcg/clock_reservation.inc').read_text(encoding='utf-8')
        if variant=='drop-own':
            inc=replace_once(inc,'        lq_cpu_clock_store(cpu,&lq_clock_reservation.saved.own);','        /* Deliberately omit own-clock restore. */')
        elif variant=='drop-phase':
            inc=replace_once(inc,'        lq_cpu_clock_store(cpu,&lq_clock_reservation.saved.own);',
                '        LqClock wrong=lq_clock_reservation.saved.own;wrong.phase=0;lq_cpu_clock_store(cpu,&wrong);')
        elif variant=='drop-freeze':
            inc=replace_once(inc,'    icount_speculating=true;','    icount_speculating=false;')
        elif variant=='drop-token':
            inc=replace_once(inc,'if(lq_clock_reservation.cpu!=cpu || !token || token!=lq_clock_reservation.token)return -EINVAL;',
                'if(lq_clock_reservation.cpu!=cpu)return -EINVAL;\n    (void)token;')
        elif variant=='drop-cancel':
            inc=replace_once(inc,'    icount_speculating=false;',
                '    icount_speculating=false;\n    qatomic_set(&cpu->exit_request,0);')
        for name,body in (
            ('clock_capture.inc',capture_text),('clock_reservation.inc',inc),
            ('clock_restore.inc',restore_text),
            ('clock_reservation.h',(project/'engine/cpu/tcg/clock_reservation.h').read_text(encoding='utf-8')),
            ('tcg-clock-reservation-hook.inc',Path(__file__).with_name('tcg-clock-reservation-hook.inc').read_text(encoding='utf-8'))):
            write(folder/name,body)
        source=folder/'clock-composed.c'
        text=replace_once(composed,capture.as_posix(),(folder/'clock_capture.inc').as_posix())
        text=replace_once(text,restore.as_posix(),(folder/'clock_restore.inc').as_posix())
        text+='\n#define lq_tcg_clock_capture lq_tcg_clock_capture_uninstrumented\n#include "clock_reservation.inc"\n'
        text+='#undef lq_tcg_clock_capture\n#include "tcg-clock-reservation-hook.inc"\n'
        write(source,text)
        scan=list(row['dependencies'])
        position=next(i for i,v in enumerate(scan) if Path(v).name==original.name)
        scan[position]=str(source);scan[1:1]=['-I'+str(folder),'-I'+str(original.parent)]
        body,_=run('deps-'+variant,scan,row['cwd'])
        closure=dependencies(body.encode(),Path(row['cwd']))
        assert all(g in allowed and sha(g)==allowed[g] for g in closure)
        save(out/(variant+'-closure.json'),{str(g):sha(g) for g in closure})
        cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(source)
        cmd[1:1]=['-I'+str(folder),'-I'+str(original.parent)]
        obj=folder/'clock.obj'
        for flag,value in (('-o',obj),('-MF',folder/'clock.d'),('-MQ',obj)):
            cmd[cmd.index(flag)+1]=str(value)
        run('compile-'+variant,cmd,row['cwd']);artifacts[str(obj)]=sha(obj)
        link=list(base['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'))
        objects=shlex.split(Path(link[index][1:]).read_text(encoding='utf-8'))
        assert objects.count(row['output'])==1
        rsp=folder/'objects.rsp'
        write(rsp,'\n'.join(shlex.quote(str(obj) if v==row['output'] else v) for v in objects)+'\n')
        dll=folder/'reservation.dll';link[index]='@'+str(rsp);link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(folder/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        run('link-'+variant,link,base['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);providers[variant]=dll
    exe=out/'clock-reservation.exe';compiler=Path(base['sdkRoot'])/'bin/gcc.exe'
    run('compile-client',[compiler,'-std=c11','-O2','-Wall','-Wextra','-Werror','-municode','-static-libgcc',
        '-I'+str(project/'engine/cpu/include'),project/'engine/tests/cpu_checked_clock_reservation_client.c','-o',exe])
    artifacts[str(exe)]=sha(exe)
    observations=[]
    for hz in (12000000,16000000,168000000):
        body,_=run('normal-'+str(hz),[exe,providers['normal'],descriptor,hz])
        rows=[json.loads(s.split('=',1)[1]) for s in body.splitlines() if s.startswith('clockReservation=')]
        assert len(rows)==6 and [r['operation'] for r in rows]==['begin','inspect','abort','begin','inspect','commit']
        first,preview,abort,second,preview2,commit=rows
        assert first['globalPs']==preview['globalPs']==abort['globalPs']
        assert first['globalPhase']==preview['globalPhase']==abort['globalPhase']
        assert (first['ownPs'],first['phase'])==(abort['ownPs'],abort['phase'])
        assert preview['ownPs']>preview['globalPs'] and preview2['ownPs']>preview2['globalPs']
        assert (commit['ownPs'],commit['phase'])==(commit['globalPs'],commit['globalPhase'])
        assert abort['raw']==674 and commit['raw']==1348
        assert commit['refusals']==44
        assert '"cpuRamReplayEqual":true' in body and '"virtualCycles":1011' in body
        assert 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
        observations.append(dict(hz=hz,rows=rows))
        regression,_=run('load-regression-'+str(hz),[reference_exe,providers['normal'],descriptor,hz])
        state=json.loads(next(s for s in regression.splitlines() if s.startswith('{')))
        assert state['timeRollback'] is False and state['replayRamEqual']
    faults=[]
    for variant in providers:
        if variant=='normal':continue
        body,code=run('negative-'+variant,[exe,providers[variant],descriptor,12000000],expected=(1,71))
        assert 'reservation assertion' in body or 'snapshot-time check' in body
        faults.append(dict(variant=variant,returncode=code,detected=True))
    for f,h in inputs.items():assert sha(f)==h,f
    for f,h in generated.items():assert sha(f)==h,f
    for variant in providers:
        for f,h in json.loads((out/(variant+'-closure.json')).read_text()).items():assert sha(f)==h,f
    verify(base)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,
        observations=observations,negativeControls=faults,functionalProcesses=11,normalReservationProcesses=3,
        loadRegressionProcesses=3,negativeProcesses=5,refusalsPerNormalProcess=44,nativeUnitsRebuiltPerVariant=1,
        nativeUnitsReusedPerVariant=len(base['objectHashes'])-1,variants=6,compilerJobs=1,
        productionChanged=False,candidatePromoted=False,continuousReservationImplemented=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=11,negativeControls=len(faults),normalProcesses=3)))


if __name__=='__main__':
    main()
