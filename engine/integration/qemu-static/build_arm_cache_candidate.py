# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a private ARM provider with an explicit TCG cache budget."""
import argparse
import copy
import json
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
    p.add_argument('--native',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--mib',type=int,choices=(1,64,128),default=64)
    args=p.parse_args();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    base=json.loads(args.native.read_text());assert base['passed'] and not base['diagnosticHooks'];verify(base)
    inputs={str(args.native.resolve()):sha(args.native),str(Path(__file__).resolve()):sha(__file__)}
    source=out/'source';source.mkdir();changed={}
    for name in ('arm_runtime.c','arm_service.inc'):
        old=next(Path(file) for file in base['sourceHashes'] if Path(file).name==name)
        own=ROOT/'engine/cpu/tcg'/name;assert own.read_bytes()==old.read_bytes()
        inputs[str(own)]=sha(own);shutil.copy2(own,source/('before-'+name))
        text=own.read_text(encoding='utf-8');assert text.count('"tcg,thread=single"')==1
        target=source/name;target.write_text(text.replace('"tcg,thread=single"',f'"tcg,thread=single,tb-size={args.mib}"'),encoding='utf-8',newline='\n')
        changed[old]=target
    shutil.copy2(__file__,source/Path(__file__).name)
    row=next(row for row in base['commands'] if '-c' in row['command'] and Path(row['command'][row['command'].index('-c')+1]).name=='arm_runtime.c')
    env=__import__('os').environ.copy();env['PATH']=str(Path(row['command'][0]).parent)+';'+env['PATH']
    commands=[]
    def run(name,command):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=row['cwd'],env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=command,cwd=row['cwd'],returncode=r.returncode,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==0,(name,log.read_text(errors='replace')[-2000:]);return log.read_bytes()
    obj=out/'arm_runtime.obj';cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(source/'arm_runtime.c');cmd.insert(1,'-I'+str(source))
    for flag,value in (('-o',obj),('-MF',out/'arm_runtime.d'),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
    scan=[];skip=False
    for value in cmd:
        if skip:skip=False;continue
        if value in ('-o','-MF','-MQ','-MT'):skip=True;continue
        if value in ('-MD','-MMD'):continue
        if value=='-c':scan.extend(('-M','-MT','cache-deps'));continue
        scan.append(value)
    closure=dependencies(run('dependencies',scan),Path(row['cwd']))
    allowed={Path(file).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for file,h in base[group].items()}
    allowed.update({target:sha(target) for target in changed.values()})
    assert all(file in allowed and sha(file)==allowed[file] for file in closure)
    save(out/'closure.json',{str(file):sha(file) for file in closure})
    run('compile',cmd)
    link=list(base['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'));old_rsp=Path(link[index][1:]);objects=shlex.split(old_rsp.read_text())
    assert objects.count(row['output'])==1
    rsp=out/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(str(obj) if value==row['output'] else value) for value in objects)+'\n',encoding='utf-8',newline='\n')
    link[index]='@'+str(rsp);dll=out/'provider.dll';link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link];run('link',link)
    candidate=copy.deepcopy(base)
    for old,target in changed.items():
        del candidate['sourceHashes'][str(old)];candidate['sourceHashes'][str(target)]=sha(target)
    del candidate['objectHashes'][row['output']];candidate['objectHashes'][str(obj)]=sha(obj)
    candidate['linkInputHashes'].pop(str(old_rsp),None);candidate['linkInputHashes'][str(rsp)]=sha(rsp)
    candidate.update(provider=str(dll),providerSha256=sha(dll),nativeObjectReuse=True,reusedObjects=base['sourceUnits']-1,recompiledUnits=1,
                     fullNativeRebuild=False,commands=[dict(row,command=cmd,dependencies=scan,output=str(obj))],linkCommand=link,tcgCacheMiB=args.mib)
    verify(candidate);verify(base);save(out/'native-report.json',candidate)
    artifacts={str(file):sha(file) for file in (dll,obj,rsp,out/'native-report.json',out/'closure.json',*changed.values())}
    for file,digest in {**inputs,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,provider=str(dll),providerSha256=sha(dll),
                               nativeReport=str(out/'native-report.json'),tcgCacheMiB=args.mib,rebuiltUnits=1,reusedUnits=base['sourceUnits']-1,
                               promoted=False,compilerJobs=1,grantsChanged=False))
    print(json.dumps(dict(passed=True,provider=str(dll),cacheMiB=args.mib)))


if __name__=='__main__':main()
