# SPDX-License-Identifier: GPL-3.0-or-later
"""Build and test a private pre-MMIO restart probe without changing production grants."""
import argparse
import copy
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,sha,save

def candidate(raw):
    text=raw.decode('utf-8').replace('\r\n','\n')
    anchor='#include "host_io.h"';assert text.count(anchor)==1
    text=text.replace(anchor,anchor+'\n#include "mmio_rendezvous_probe.inc"')
    anchor='    icount_update(io->cpu);';assert text.count(anchor)==1
    return text.replace(anchor,'    lq_probe_defer_io(region,offset,size,access);\n'+anchor).encode()



def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--reuse-native',type=Path)
    a=p.parse_args();base=json.loads(a.native.read_text())
    assert base['passed'];verify(base)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.native,a.descriptor,Path(__file__))}
    for name in ('test_service_api.py','test_context_retirement.py','prepare_provider_resources.py','compare_irq_mmio_trace.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    protected={}
    row=next(row for row in base['commands'] if '-c' in row['command'] and Path(row['command'][row['command'].index('-c')+1]).name=='host_io.c')
    original=Path(row['command'][row['command'].index('-c')+1]);own=ROOT/'engine/cpu/tcg/host_io.c'
    assert own.read_bytes().replace(b'\r\n',b'\n')==original.read_bytes().replace(b'\r\n',b'\n')
    inputs[str(own)]=sha(own);inputs[str(original)]=sha(original)
    source=out/'source';source.mkdir();shutil.copy2(own,source/'before-host_io.c');shutil.copy2(__file__,source/Path(__file__).name)
    target=source/'host_io.c';target.write_bytes(candidate(original.read_bytes()))
    probe=Path(__file__).with_name('mmio_rendezvous_probe.inc').resolve();inputs[str(probe)]=sha(probe)
    shutil.copy2(probe,source/probe.name)

    env=dict(os.environ);env['PATH']=str(Path(row['command'][0]).parent)+';'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    commands=[];artifacts={};measurements=[]
    def run(name,command,cwd=ROOT,expected=0):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);raw=log.read_bytes();assert r.returncode==expected,(name,raw[-2000:]);return raw
    if a.reuse_native:
        inputs[str(a.reuse_native.resolve())]=sha(a.reuse_native)
        native=json.loads(a.reuse_native.read_text());verify(native)
        assert native['parentNativeReportSha256']==sha(a.native) and native['diagnosticHooks']
        compiled=next(Path(c['command'][c['command'].index('-c')+1]) for c in native['commands'] if '-c' in c['command'] and Path(c['command'][c['command'].index('-c')+1]).name=='host_io.c')
        assert compiled.read_bytes()==target.read_bytes() and (compiled.parent/probe.name).read_bytes()==probe.read_bytes()
        dll=Path(native['provider']);save(out/'native-report.json',native)
        for file in (target,dll,out/'native-report.json'):artifacts[str(file)]=sha(file)
    else:
        obj=out/'host_io.obj';command=list(row['command']);command[command.index('-c')+1]=str(target);command.insert(1,'-I'+str(original.parent))
        for flag,value in (('-o',obj),('-MF',out/'host_io.d'),('-MQ',obj)):command[command.index(flag)+1]=str(value)
        scan=[];skip=False
        for value in command:
            if skip:skip=False;continue
            if value in ('-o','-MF','-MQ','-MT'):skip=True;continue
            if value in ('-MD','-MMD'):continue
            if value=='-c':scan.extend(('-M','-MT','rendezvous-deps'));continue
            scan.append(value)
        closure=dependencies(run('dependencies',scan,row['cwd']),Path(row['cwd']))
        allowed={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in base[group].items()};allowed[target]=sha(target);allowed[source/probe.name]=sha(source/probe.name)
        assert all(file in allowed and sha(file)==allowed[file] for file in closure)
        save(out/'closure.json',{str(file):sha(file) for file in closure});run('compile',command,row['cwd'])
        link=list(base['linkCommand']);i=next(i for i,value in enumerate(link) if value.startswith('@'));old_rsp=Path(link[i][1:]);objects=shlex.split(old_rsp.read_text());assert objects.count(row['output'])==1
        rsp=out/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(str(obj) if value==row['output'] else value) for value in objects)+'\n',encoding='utf-8',newline='\n')
        link[i]='@'+str(rsp);dll=out/'provider.dll';link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(out/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link];run('link',link,row['cwd'])
        native=copy.deepcopy(base);native['sourceHashes'].pop(str(original));native['sourceHashes'][str(target)]=sha(target)
        native['dependencyHashes'].pop(str(original),None);native['dependencyHashes'].update({str(file):sha(file) for file in closure})
        native['objectHashes'].pop(row['output']);native['objectHashes'][str(obj)]=sha(obj)
        native['linkInputHashes'].pop(row['output'],None);native['linkInputHashes'][str(obj)]=sha(obj)
        native['linkInputHashes'].pop(str(old_rsp),None);native['linkInputHashes'][str(rsp)]=sha(rsp)
        save(out/'build-recipe.json',dict(kind='mmio-rendezvous-probe-v1',parentNativeReportSha256=sha(a.native),sourceSha256=sha(target)))
        native.update(provider=str(dll),providerSha256=sha(dll),nativeObjectReuse=True,reusedObjects=721,recompiledUnits=1,fullNativeRebuild=False,
            parentNativeReportSha256=sha(a.native),recipeSha256=sha(out/'build-recipe.json'),executions=list(commands),
            commands=[dict(row,command=command,dependencies=scan,output=str(obj))],linkCommand=link,diagnosticHooks=True)
        verify(native);save(out/'native-report.json',native)
        for file in (target,obj,dll,rsp,out/'native-report.json',out/'closure.json',out/'build-recipe.json'):artifacts[str(file)]=sha(file)

    client_source=ROOT/'engine/tests/cpu_mmio_rendezvous.c';firmware_source=ROOT/'engine/tests/fixtures/arm_mmio_rendezvous.S'
    for file in (client_source,firmware_source):
        inputs[str(file.resolve())]=sha(file);shutil.copy2(file,source/file.name)
    client_compiler=Path('C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe');inputs[str(client_compiler)]=sha(client_compiler)
    env['PATH']=str(client_compiler.parent)+';'+env['PATH']
    client=out/'client.exe';c_command=[client_compiler,'-std=c11','-O2','-municode','-I'+str(ROOT/'engine/cpu/include'),
        '-MD','-MT','client-deps','-MF',str(out/'client.d'),str(source/client_source.name),'-o',str(client)]
    run('compile-client',c_command)
    for file in dependencies((out/'client.d').read_bytes(),ROOT):inputs[str(file)]=sha(file)
    arm=Path('C:/SourceCode/tools/msys64/ucrt64/bin/arm-none-eabi-gcc.exe')
    objcopy=arm.with_name('arm-none-eabi-objcopy.exe')
    for file in (arm,objcopy):inputs[str(file)]=sha(file)
    env['PATH']=str(arm.parent)+';'+env['PATH']

    firmware={}
    for variant in range(8):
        elf=out/f'firmware-{variant}.elf';rom=out/f'firmware-{variant}.bin'
        run('compile-firmware-'+str(variant),[arm,'-mcpu=cortex-m4','-mthumb','-nostdlib',f'-DVARIANT={variant}',
            '-Wl,--build-id=none,-Ttext=0,-e,reset',source/firmware_source.name,'-o',elf])
        run('firmware-binary-'+str(variant),[objcopy,'-O','binary',elf,rom]);firmware[variant]=rom
        for file in (elf,rom):artifacts[str(file)]=sha(file)
    runs=[]
    for hz in (16000000,12000000):
      for variant in range(8):
        instructions=49 if variant>=6 else 45 if variant==3 else 41 if variant==4 else 43
        cycles=[38,40,42,43] if variant==3 else [36,36,38,38] if variant==4 else [36,38,40,41]
        widths=[4]*4 if variant==4 else [4,4,1,2]
        writes=[True,True,False,False] if variant==4 else [False,True,False,True] if variant==5 else [True,False,True,False]
        values=[41,1,0x12340001,0x12340002] if variant==4 else [0x12340001,0x12340004,0x12340002,2] if variant==5 else [41,0x12340001,2,0xab02]
        expected=[dict(cycle=cycles[i],address=0x40000000+4*i,value=values[i],size=widths[i],write=writes[i]) for i in range(4)]
        if variant>=6:
            expected=[dict(cycle=21 if variant==7 else 40,address=0x40000010,value=1,size=4,write=True),
                *[dict(cycle=c,address=0x40000000+4*i,value=values[i],size=widths[i],write=writes[i]) for i,c in enumerate((42,44,46,47))]]

        for backend in ('exclusive','service'):
          cases=[('reference',base['provider'],0),('disabled',dll,0),('deferred',dll,1),('no-restore',dll,2),('no-admission',dll,3)]
          if variant==7:cases.append(('past-input-deadline',dll,4))
          group=[]
          for kind,provider,mode in cases:
            name=f'{hz}-v{variant}-{backend}-{kind}';raw=run(name,[client,provider,a.descriptor,firmware[variant],backend,mode,variant,hz],expected=0 if mode<2 else 1)
            lines=raw.decode('utf-8',errors='replace').splitlines()
            events=[json.loads(line.split('=',1)[1]) for line in lines if line.startswith('io=')]
            states=[json.loads(line.split('=',1)[1]) for line in lines if line.startswith('state=')]
            result=json.loads(next(line.split('=',1)[1] for line in lines if line.startswith('rendezvousResult=')))
            runs.append(dict(name=name,variant=variant,kind=kind,hz=hz,backend=backend,events=events,states=states,result=result));group.append(runs[-1]);save(out/'runs.json',runs)
            if mode<2:
                assert result['passed'] and result['handlesCleared'] and result['instructions']==instructions and result['callbacks']==len(expected) and result['reads']==2
                assert events==expected,(name,events,expected)
                final=states[-1]['registers'];assert final[0]==(0x12340005 if variant==5 else 44) and final[1]==1
                assert final[2]==(0x40000010 if variant in (1,4) else 0x4000000c if variant==2 else 0x40000000)
                assert final[3]==(2 if variant==5 else 0x12340002) and final[4]==(0 if variant==5 else 0x12340002 if variant==4 else 0xab02)
            elif mode==2:assert not result['passed'] and result['handlesCleared'] and 'cycles==stats[1]' in raw.decode()
            elif mode==3:assert not result['passed'] and result['handlesCleared'] and result['violation'] and '!violation' in raw.decode()
            else:assert not result['passed'] and result['handlesCleared'] and not result['irqInjected'] and 'cycles<=input_cycle' in raw.decode()
          reference,disabled,deferred=group[:3]
          assert reference['events']==disabled['events']==deferred['events']
          position=0
          for state in deferred['states']:
              while position<len(reference['states']) and reference['states'][position]!=state:position+=1
              assert position<len(reference['states']),(deferred['name'],state)
          assert reference['result']['ramHex']==disabled['result']['ramHex']==deferred['result']['ramHex']
          assert disabled['states']==reference['states'] and deferred['result']['repeatedDenials']==(5 if variant==7 else 6 if variant==6 else 2 if variant==4 else 4)
    for file in (client,out/'runs.json',source/probe.name):artifacts[str(file)]=sha(file)
    verify(base);verify(native)
    for file,digest in {**inputs,**protected,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,
        nativeReport=str(out/'native-report.json'),compilerJobs=1,productionGrantsChanged=False,diagnosticOnly=True,
        publicAbiChanged=False,privateProbeExports=1,coreIntegration=False,positiveProcesses=96,negativeProcesses=68,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,cases=len(runs),output=str(out))))


if __name__=='__main__':main()
