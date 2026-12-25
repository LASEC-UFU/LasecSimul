# SPDX-License-Identifier: GPL-3.0-or-later
"""Force cache recycling with unique guest blocks; private diagnostic counter only."""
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


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    args=p.parse_args();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    build=json.loads((args.build/'report.json').read_text());base=json.loads(Path(build['nativeReport']).read_text());assert build['passed'];verify(base)
    inputs={str(args.build/'report.json'):sha(args.build/'report.json'),str(Path(build['nativeReport'])):sha(build['nativeReport']),str(args.descriptor.resolve()):sha(args.descriptor),str(Path(__file__).resolve()):sha(__file__)}
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[];artifacts={};results=[]
    def run(name,command,cwd=ROOT,expected=0):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        raw=log.read_bytes();assert r.returncode==expected,(name,raw[-2000:]);return raw
    probe='\n#include "accel/tcg/tb-context.h"\n__declspec(dllexport) uint64_t lq_test_cache_flush_count(void) { return qatomic_read(&tb_ctx.tb_flush_count); }\n'
    row=base['commands'][0];provider={64:Path(base['provider'])}
    for mib in (1,64):
        directory=out/('probe-'+str(mib));directory.mkdir();sources={}
        for name in ('arm_runtime.c','arm_service.inc'):
            original=next(Path(file) for file in base['sourceHashes'] if Path(file).name==name)
            text=original.read_text();assert text.count('tcg,thread=single,tb-size=64')==1
            text=text.replace('tcg,thread=single,tb-size=64','tcg,thread=single,tb-size='+str(mib))
            if name=='arm_runtime.c':text+=probe
            target=directory/name;target.write_text(text,encoding='utf-8',newline='\n');sources[target]=sha(target);inputs[str(original)]=sha(original)
        obj=directory/'runtime.obj';command=list(row['command']);command[command.index('-c')+1]=str(directory/'arm_runtime.c');command.insert(1,'-I'+str(directory))
        for flag,value in (('-o',obj),('-MF',directory/'runtime.d'),('-MQ',obj)):command[command.index(flag)+1]=str(value)
        scan=[];skip=False
        for value in command:
            if skip:skip=False;continue
            if value in ('-o','-MF','-MQ','-MT'):skip=True;continue
            if value in ('-MD','-MMD'):continue
            if value=='-c':scan.extend(('-M','-MT','pressure-deps'));continue
            scan.append(value)
        closure=dependencies(run(str(mib)+'-deps',scan,row['cwd']),Path(row['cwd']))
        allowed={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in base[group].items()};allowed.update(sources)
        assert all(file in allowed and sha(file)==allowed[file] for file in closure)
        save(directory/'closure.json',{str(file):sha(file) for file in closure});run(str(mib)+'-compile',command,row['cwd'])
        link=list(base['linkCommand']);index=next(i for i,value in enumerate(link) if value.startswith('@'));objects=shlex.split(Path(link[index][1:]).read_text());assert objects.count(row['output'])==1
        rsp=directory/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(str(obj) if value==row['output'] else value) for value in objects)+'\n',encoding='utf-8',newline='\n')
        link[index]='@'+str(rsp);dll=directory/'probe.dll';link[link.index('-o')+1]=str(dll);link=[('-Wl,-Map,'+str(directory/'probe.map')) if value.startswith('-Wl,-Map,') else value for value in link]
        run(str(mib)+'-link',link,row['cwd']);provider[-mib]=dll
        for file in (*sources,obj,dll,rsp,directory/'closure.json'):artifacts[str(file)]=sha(file)
    compiler=Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe');inputs[str(compiler)]=sha(compiler)
    source_files=[ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',ROOT/'core/src/mcu/lqemu/CheckedCpuService.cpp',ROOT/'engine/tests/native_cache_pressure.cpp'];objects=[]
    for source in source_files:
        inputs[str(source)]=sha(source);obj=out/(source.stem+'.obj');dep=out/(source.stem+'.d')
        run('client-compile-'+source.stem,[compiler,'-std=c++20','-O2','-MD','-MF',dep,'-MT','client-deps','-I'+str(ROOT/'core/src'),'-I'+str(ROOT/'core/include'),'-I'+str(ROOT/'engine/cpu/include'),'-c',source,'-o',obj])
        for file in dependencies(dep.read_bytes(),ROOT):inputs[str(file)]=sha(file)
        objects.append(obj);artifacts[str(obj)]=sha(obj)
    exe=out/'pressure.exe';run('client-link',[compiler,'-static','-municode',*objects,'-o',exe]);artifacts[str(exe)]=sha(exe)
    for key in (64,-1,-64):
        label=('actual-' if key>0 else 'diagnostic-')+str(abs(key));raw=run('test-'+label,[exe,provider[key],args.descriptor])
        record=json.loads(next(line.split(b'=',1)[1] for line in raw.splitlines() if line.startswith(b'CACHE_PRESSURE=')))
        assert record['passed'] and record['blocks']==32760 and record['passes']==2 and record['cycles']==262080 and record['closed']
        if key<0:assert record['counterAvailable']
        if key==-1:assert record['firstPassFlushes']>0 and record['secondPassFlushes']>0
        results.append(dict(variant=label,**record))
        assert b'value==seed+i+1' in run('negative-'+label,[exe,provider[key],args.descriptor,'broken'],expected=1)
    assert len({row['checksum'] for row in results})==1
    verify(base)
    for file,digest in {**inputs,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,rows=results,negativeControls=3,
        diagnosticHooksPrivate=True,productionCounterAdded=False,grantsChangedInProduct=False,compilerJobs=1,testsSequential=True))
    print(json.dumps(dict(passed=True,rows=results)))


if __name__=='__main__':main()
