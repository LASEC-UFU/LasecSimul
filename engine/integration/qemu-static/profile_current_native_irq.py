"""Sample current native slice phases in private DLLs without product changes.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shlex
import statistics
import subprocess
from native_packet_sdk import environment,sha,save
from profile_native_irq import HEADER,instrument,replace
from prepare_provider_resources import dependencies
from test_context_retirement import verify


def slice_profile(text):
    text=replace(text,'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "native-phase.h"')
    text=replace(text,'    if (!runner || !runner->io || !execute || !output || bql_locked())',
        '    LqNativeScope empty=lq_native_begin(17);lq_native_end(empty);\n'
        '    LqNativeScope total=lq_native_begin(15),preflight=lq_native_begin(16);\n'
        '    if (!runner || !runner->io || !execute || !output || bql_locked())')
    text=replace(text,'    if (!cpu_work_list_empty(cpu)) {','    lq_native_end(preflight);LqNativeScope work=lq_native_begin(12);\n    if (!cpu_work_list_empty(cpu)) {')
    text=replace(text,'    LqTcgArmRunResult result;','    lq_native_end(work);\n    LqTcgArmRunResult result;')
    text=replace(text,'    icount_prepare_for_run(cpu, INT64_MAX);','    LqNativeScope preparation=lq_native_begin(13);icount_prepare_for_run(cpu, INT64_MAX);lq_native_end(preparation);')
    text=replace(text,'    icount_process_data(cpu);','    LqNativeScope finish=lq_native_begin(14);icount_process_data(cpu);lq_native_end(finish);')
    return replace(text,'    return status;','    lq_native_end(total);return status;')


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','core-build','fixture','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    core=json.loads(a.core_build.read_text());fixture=json.loads(a.fixture.read_text());assert core['passed'] and fixture['passed']
    for group in ('inputs','protected','artifacts'):
        for file,digest in core[group].items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.native,a.core_build,a.fixture,Path(__file__),Path(__file__).with_name('profile_native_irq.py'))}
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    commands=[];generated={};artifacts={};results=[];candidates={}
    def write(file,text):file.write_bytes(text.encode('utf-8'));generated[str(file)]=sha(file)
    def run(name,cmd,cwd=out):
        log=out/(name+'.log');cmd=list(map(str,cmd))
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);raw=log.read_bytes();assert not r.returncode,(name,raw[-3000:]);artifacts[str(log)]=sha(log);return raw
    header=HEADER.replace('[12]','[18]').replace('i<12','i<18').replace('"tcgExecute"};','"tcgExecute","queuedWork","icountPrepare","icountFinish","sliceTotal","slicePreflight","emptyPair"};')
    for stride in (67,61):
        folder=out/str(stride);folder.mkdir();h=folder/'native-phase.h';write(h,'#define LQ_NATIVE_STRIDE '+str(stride)+'\n'+header)
        service=next(Path(f) for f in native['sourceHashes'] if Path(f).name=='arm_service_cpu.inc');inputs[str(service)]=sha(service)
        body=replace(service.read_text(encoding='utf-8'),'lq_tcg_arm_service_unbind(cpu->service,cpu->index);g_free(cpu);',
            'lq_tcg_arm_service_unbind(cpu->service,cpu->index);lq_native_dump(sizeof(Call));g_free(cpu);')
        write(folder/service.name,body);replacements={}
        for row in native['commands']:
            cmd=list(row['command'])
            if '-c' not in cmd:continue
            file=Path(cmd[cmd.index('-c')+1]);file=file if file.is_absolute() else (Path(row['cwd'])/file).resolve()
            if file.name not in ('arm_engine.c','arm_instance.c','arm_run.c','arm_slice.c'):continue
            assert sha(file)==native['sourceHashes'][str(file)];inputs[str(file)]=sha(file)
            original=file.read_text(encoding='utf-8');body=slice_profile(original) if file.name=='arm_slice.c' else instrument(file.name,original).replace('lq_native_slots[12]','lq_native_slots[18]')
            dest=folder/file.name;write(dest,body)
            scan=list(row['dependencies']);index=next(i for i,value in enumerate(scan) if Path(value).name==file.name);scan[index]=str(dest)
            scan[1:1]=['-I'+str(folder),'-I'+str(file.parent)]
            closure=dependencies(run(str(stride)+'-deps-'+file.stem,scan,row['cwd']),Path(row['cwd']))
            allowed={Path(f).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for f,digest in native[group].items()}
            allowed.update({Path(f).resolve():digest for f,digest in generated.items()})
            assert all(f in allowed and sha(f)==allowed[f] for f in closure)
            receipt=folder/(file.stem+'-closure.json');save(receipt,{str(f):sha(f) for f in closure});generated[str(receipt)]=sha(receipt)
            obj=folder/(file.name+'.obj');cmd[cmd.index('-c')+1]=str(dest);cmd[1:1]=['-I'+str(folder),'-I'+str(file.parent)]
            for flag,value in (('-o',obj),('-MF',folder/(file.stem+'.d')),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
            run(str(stride)+'-compile-'+file.stem,cmd,row['cwd']);artifacts[str(obj)]=sha(obj);replacements[row['output']]=str(obj)
        assert len(replacements)==4
        link=list(native['linkCommand']);index=next(i for i,value in enumerate(link) if value.startswith('@'));old=shlex.split(Path(link[index][1:]).read_text())
        assert all(old.count(file)==1 for file in replacements)
        rsp=folder/'objects.rsp';write(rsp,'\n'.join(shlex.quote(replacements.get(file,file)) for file in old)+'\n')
        link[index]='@'+str(rsp);dll=folder/'profile.dll';link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(folder/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link]
        run(str(stride)+'-link',link,native['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);candidates[stride]=dll
    template=list(next(row['command'] for row in fixture['commands'] if row['name']=='0-exclusive-reference'))
    for file in template[2:4]:assert sha(file)==fixture['protected'][file];inputs[file]=sha(file)
    template[0]=core['binaries']['benchmark']
    for stride,dll in candidates.items():
        for repeat in range(3):
            for backend in ('exclusive','service'):
                cmd=list(template[:10]);cmd[1]=str(dll);body=run(str(stride)+'-profile-'+str(repeat)+'-'+backend,[*cmd,backend]).decode('utf-8')
                bench=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('checkedIrqBench=')))
                profiles=[json.loads(line.split('=',1)[1]) for line in body.splitlines() if line.startswith('nativeIrqProfile=')]
                assert bench['passed'] and bench['interrupts']==10000 and bench['affinityRestored'] and bench['shutdownCompleted'] and len(profiles)==1
                profile=profiles[0];assert profile['stride']==stride and profile['frequency']>0
                phases=profile['phases'];assert phases['sliceTotal']['calls']>10000 and phases['emptyPair']['samples']>100
                mean=lambda value:value['sampleTicks']*1e9/profile['frequency']/value['samples'] if value['samples'] else 0
                floor=mean(phases['emptyPair'])
                normalized={key:dict(**value,meanSampleNs=mean(value),calibratedMeanNs=max(0,mean(value)-floor)) for key,value in phases.items()}
                results.append(dict(stride=stride,repeat=repeat,backend=backend,emptyPairNs=floor,phases=normalized))
    for group in (inputs,generated,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    summary={backend:{key:statistics.median(row['phases'][key]['calibratedMeanNs'] for row in results if row['backend']==backend) for key in ('sliceTotal','icountPrepare','icountFinish','hostRun','tcgExecute','completion','timers')} for backend in ('exclusive','service')}
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,results=results,summary=summary,
        functionalProcesses=12,privateNativeUnitsPerStride=4,strides=[67,61],latencyEstimatesOnly=True,throughputAcceptance=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,summary=summary)))


if __name__=='__main__':main()
