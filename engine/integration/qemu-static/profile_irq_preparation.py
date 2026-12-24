"""Separate native slice preparation/accounting costs in private diagnostic DLLs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shlex
import statistics
import subprocess
from profile_native_irq import HEADER,instrument,replace
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def slice_profile(text):
    text=replace(text,'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "native-phase.h"')
    text=replace(text,'    if (!runner || !runner->io || !execute || !output || bql_locked())',
        '    LqNativeScope slice=lq_native_begin(15),preflight=lq_native_begin(16);\n    if (!runner || !runner->io || !execute || !output || bql_locked())')
    text=replace(text,'    bql_lock();\n    process_queued_cpu_work(cpu);\n    bql_unlock();',
        '    lq_native_end(preflight);LqNativeScope work=lq_native_begin(12);\n    bql_lock();\n    process_queued_cpu_work(cpu);\n    bql_unlock();lq_native_end(work);')
    text=replace(text,'    icount_prepare_for_run(cpu, INT64_MAX);',
        '    LqNativeScope preparation=lq_native_begin(13);\n    icount_prepare_for_run(cpu, INT64_MAX);lq_native_end(preparation);')
    text=replace(text,'    icount_process_data(cpu);',
        '    LqNativeScope finish=lq_native_begin(14);icount_process_data(cpu);lq_native_end(finish);')
    return replace(text,'    return status;','    lq_native_end(slice);return status;')


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('benchmark','output'):p.add_argument('--'+key,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    bench=json.loads((a.benchmark/'report.json').read_text());base=json.loads((a.benchmark/'native-reference.json').read_text())
    assert bench['passed'] and bench['nativeProviderSha256']==base['providerSha256'];verify(base)
    inputs={str(f.resolve()):sha(f) for f in (a.benchmark/'report.json',a.benchmark/'native-reference.json',Path(__file__),
        ROOT/'engine/integration/qemu-static/profile_native_irq.py',ROOT/'engine/integration/qemu-static/prepare_provider_resources.py')}
    for group in ('inputs','protected','artifacts'):
        for path,digest in bench[group].items():assert sha(path)==digest,path;inputs[path]=digest
    template=next(c['command'] for c in bench['commands'] if c['name']=='pair-0-msvc');assert template[4:7]==['100','100','100000']
    env=dict(os.environ)
    for k in list(env):
        if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(k)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    commands=[];generated={};artifacts={};results=[]
    header=HEADER.replace('[12]','[17]').replace('i<12','i<17').replace('"tcgExecute"};',
        '"tcgExecute","queuedWork","icountPrepare","icountFinish","sliceTotal","slicePreflight"};')
    def run(name,cmd,cwd=ROOT):
        cmd=list(map(str,cmd))
        with (out/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,env=env,cwd=cwd,stdout=log,stderr=subprocess.STDOUT,timeout=180)
        log=out/(name+'.log');commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,log.read_text(errors='replace')[-6000:])
        return log.read_bytes()
    for stride in (67,61):
        folder=out/str(stride);folder.mkdir();h=folder/'native-phase.h';h.write_bytes(('#define LQ_NATIVE_STRIDE '+str(stride)+'\n'+header).encode());generated[str(h)]=sha(h)
        replacements={}
        for row in base['commands']:
            if '-c' not in row['command']:continue
            source=Path(row['command'][row['command'].index('-c')+1])
            if source.name not in ('arm_engine.c','arm_instance.c','arm_run.c','arm_slice.c'):continue
            if not source.is_absolute():source=Path(row['cwd'])/source
            assert sha(source)==base['sourceHashes'][str(source.resolve())]
            own=ROOT/'engine/cpu/tcg'/source.name;assert own.read_text()==source.read_text();inputs[str(own)]=sha(own)
            original=source.read_text();text=slice_profile(original) if source.name=='arm_slice.c' else instrument(source.name,original).replace('lq_native_slots[12]','lq_native_slots[17]')
            dest=folder/source.name;dest.write_bytes(text.encode());generated[str(dest)]=sha(dest)
            # Each generated translation unit binds its complete include closure.
            scan=list(row['dependencies']);index=next(i for i,v in enumerate(scan) if Path(v).name==source.name);scan[index]=str(dest);scan.insert(1,'-I'+str(folder))
            closure=dependencies(run(str(stride)+'-deps-'+source.stem,scan,row['cwd']),Path(row['cwd']))
            allowed={Path(f).resolve():d for g in ('sourceHashes','externalHashes') for f,d in base[g].items()};allowed.update({dest:sha(dest),h:sha(h)})
            assert all(f in allowed and sha(f)==allowed[f] for f in closure)
            cp=folder/(source.stem+'-closure.json');save(cp,{str(f):sha(f) for f in closure});generated[str(cp)]=sha(cp)
            obj=folder/(source.stem+'.obj');cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(dest);cmd.insert(1,'-I'+str(folder))
            for flag,value in (('-o',obj),('-MF',folder/(source.stem+'.d')),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
            run(str(stride)+'-compile-'+source.stem,cmd,row['cwd']);replacements[row['output']]=str(obj);artifacts[str(obj)]=sha(obj)
        assert len(replacements)==4
        link=list(base['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'));objects=shlex.split(Path(link[index][1:]).read_text())
        assert all(objects.count(path)==1 for path in replacements)
        rsp=folder/'objects.rsp';rsp.write_bytes(('\n'.join(shlex.quote(replacements.get(v,v)) for v in objects)+'\n').encode());generated[str(rsp)]=sha(rsp)
        link[index]='@'+str(rsp);dll=folder/'profile.dll';link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(folder/'profile.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        run(str(stride)+'-link',link,base['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll)
        for repeat in range(3):
            cmd=list(template);cmd[1]=str(dll);text=run(str(stride)+'-run-'+str(repeat),cmd).decode(errors='replace')
            record=json.loads(next(s.split('=',1)[1] for s in text.splitlines() if s.startswith('checkedIrqBench=')))
            profile=json.loads(next(s.split('=',1)[1] for s in text.splitlines() if s.startswith('nativeIrqProfile=')))
            assert record['passed'] and record['interrupts']==10000 and record['affinityRestored'] and not record['profileEnabled']
            assert profile['stride']==stride and len(profile['phases'])==17
            for value in profile['phases'].values():
                assert 0<value['samples']<=value['calls'];value['estimatedNs']=value['sampleTicks']*1e9/profile['frequency']*value['calls']/value['samples']
            results.append(dict(stride=stride,repeat=repeat,profile=profile,benchmark=record));save(out/'runs.json',results)
    verify(base)
    for group in (inputs,generated,artifacts):
        for f,digest in group.items():assert sha(f)==digest,f
    summary={str(s):{name:statistics.median(r['profile']['phases'][name]['estimatedNs'] for r in results if r['stride']==s)
        for name in results[0]['profile']['phases']} for s in (67,61)}
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,results=results,summary=summary,
        nativeUnitsRebuilt=4,nativeUnitsReused=912,acceptedProviderUnchanged=True,diagnosticOnly=True,grantsChanged=False,
        inclusiveOwnerLifetime=True,notThroughputMeasurement=True,compilerJobs=1,testsSequential=True,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,summary=summary)))


if __name__=='__main__':main()
