# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise pending and cross-thread CPU work with private slice hooks."""
import argparse
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def scan_command(command):
    scan=[];skip=False
    for value in command:
        if skip:skip=False;continue
        if value in ('-o','-MF','-MQ','-MT'):skip=True;continue
        if value in ('-MD','-MMD'):continue
        if value=='-c':scan.extend(('-M','-MT','work-probe-deps'));continue
        scan.append(value)
    return scan


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();experiment=json.loads((a.experiment/'report.json').read_text());assert experiment['passed']
    report=Path(experiment['nativeReport']);base=json.loads(report.read_text());verify(base)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.experiment/'report.json',report,a.descriptor,Path(__file__))}
    descriptor_index={Path(file).resolve():digest for file,digest in experiment['protected'].items()};assert sha(a.descriptor)==descriptor_index[a.descriptor.resolve()]
    for name in ('prepare_provider_resources.py','test_context_retirement.py','test_service_api.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    row=base['commands'][0];original=Path(row['command'][row['command'].index('-c')+1]);inputs[str(original)]=sha(original)
    hook=Path(__file__).with_name('arm-work-queue-probe.inc').resolve();inputs[str(hook)]=sha(hook);shutil.copy2(hook,out/hook.name)
    text=original.read_text();anchor='#include "arm_slice.h"';assert text.count(anchor)==1
    text=text.replace(anchor,anchor+'\n#include "arm-work-queue-probe.inc"')
    anchor='    /* Native address-space commits';assert text.count(anchor)==1;text=text.replace(anchor,'    work_probe_enter(cpu);\n'+anchor)
    assert text.count('cpu_work_list_empty(cpu)')==1 and text.count('process_queued_cpu_work(cpu)')==1
    text=text.replace('cpu_work_list_empty(cpu)','work_probe_empty(cpu)').replace('process_queued_cpu_work(cpu)','work_probe_drain(cpu)')
    source=out/'arm_slice.c';source.write_text(text,encoding='utf-8',newline='\n')
    env=dict(os.environ);env['PATH']=str(Path(row['command'][0]).parent)+';'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational';commands=[];artifacts={};cases=[]
    def run(name,command,cwd=ROOT,expected=0):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=r.returncode,expected=expected,clock=env.get('LASECSIMUL_LQEMU_CLOCK'),log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);raw=log.read_bytes();assert r.returncode==expected,(name,raw[-2500:]);return raw
    obj=out/'slice.obj';command=list(row['command']);command[command.index('-c')+1]=str(source);command.insert(1,'-I'+str(out))
    for flag,value in (('-o',obj),('-MF',out/'slice.d'),('-MQ',obj)):command[command.index(flag)+1]=str(value)
    closure=dependencies(run('probe-dependencies',scan_command(command),row['cwd']),Path(row['cwd']))
    allowed={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in base[group].items()}
    allowed.update({source:sha(source),out/hook.name:sha(hook)})
    assert all(file in allowed and sha(file)==allowed[file] for file in closure)
    save(out/'closure.json',{str(file):sha(file) for file in closure});run('probe-compile',command,row['cwd'])
    link=list(base['linkCommand']);i=next(i for i,value in enumerate(link) if value.startswith('@'));objects=shlex.split(Path(link[i][1:]).read_text());assert objects.count(row['output'])==1
    rsp=out/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(str(obj) if value==row['output'] else value) for value in objects)+'\n',encoding='utf-8',newline='\n')
    link[i]='@'+str(rsp);dll=out/'probe.dll';link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'probe.map')) if value.startswith('-Wl,-Map,') else value for value in link];run('probe-link',link,row['cwd'])
    compiler=Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe');inputs[str(compiler)]=sha(compiler)
    objects=[]
    for source in (ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',ROOT/'core/src/mcu/lqemu/CheckedCpuService.cpp',ROOT/'engine/tests/native_cpu_work_queue.cpp'):
        inputs[str(source)]=sha(source);obj=out/(source.stem+'.obj');dep=out/(source.stem+'.d')
        run('client-compile-'+source.stem,[compiler,'-std=c++20','-O2','-MD','-MF',dep,'-MT','client','-I'+str(ROOT/'core/src'),'-I'+str(ROOT/'core/include'),'-I'+str(ROOT/'engine/cpu/include'),'-c',source,'-o',obj])
        for file in dependencies(dep.read_bytes(),ROOT):inputs[str(file)]=sha(file)
        objects.append(obj);artifacts[str(obj)]=sha(obj)
    exe=out/'queue.exe';run('client-link',[compiler,'-static','-municode',*objects,'-o',exe])
    for clock in ('legacy','rational'):
        env['LASECSIMUL_LQEMU_CLOCK']=clock
        for backend in ('exclusive','service'):
            for mode in range(4):
                for grant in (0,1):
                    raw=run(f'case-{clock}-{backend}-{mode}-grant{grant}',[exe,dll,a.descriptor,str(mode),backend,str(grant)],expected=65 if mode==3 else 0)
                    result=json.loads(next(line.split(b'=',1)[1] for line in raw.splitlines() if line.startswith(b'WORK_QUEUE=')))
                    assert result['passed'] and result['closed'] and result['cycles']==1 and result['negativeRejected']==(mode==3) and result['firstGrant']==grant
                    cases.append(dict(clock=clock,backend=backend,**result));save(out/'cases.json',cases)
    for file in (exe,dll,rsp,out/'arm_slice.c',out/hook.name,out/'slice.obj',out/'closure.json'):artifacts[str(file)]=sha(file)
    verify(base)
    for file,digest in {**inputs,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,diagnosticHooksPrivate=True,
        producerAfterEmptyCheckProcesses=8,negativeControls=8,compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,cases=len(cases),negativeControls=8)))


if __name__=='__main__':main()
