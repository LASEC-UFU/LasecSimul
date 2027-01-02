# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the typed per-instance admission overlay against a frozen ARM provider."""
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
from test_service_api import ROOT, sha, save
from pin_io_admission_exports import definition, exports

FILES=('engine/cpu/tcg/host_io.c','engine/cpu/tcg/arm_instance.c','engine/cpu/tcg/arm_engine.c',
       'engine/cpu/tcg/arm_service_cpu.inc','engine/cpu/tcg/io_admission.h','engine/cpu/tcg/io_admission.inc',
       'engine/cpu/tcg/arm_io_admission.h','engine/cpu/include/lqemu/cpu_io_admission.h')


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','before','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();base=json.loads(args.native.read_text());verify(base)
    assert base['passed'] and len(base['objectHashes'])==722
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);source=out/'overlay'
    inputs={str(Path(file).resolve()):sha(file) for file in (args.native,Path(__file__),Path(__file__).with_name('prepare_provider_resources.py'),Path(__file__).with_name('test_context_retirement.py'),Path(__file__).with_name('pin_io_admission_exports.py'))}
    for name in FILES:
        original=ROOT/name;target=source/name;target.parent.mkdir(parents=True,exist_ok=True)
        inputs[str(original)]=sha(original);shutil.copy2(original,target)
    env=dict(os.environ);env['PATH']=str(Path(base['commands'][0]['command'][0]).parent)+';'+env['PATH']
    commands=[]

    def run(name,command,cwd):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);raw=log.read_bytes();assert not result.returncode,(name,raw[-3000:]);return raw

    native=copy.deepcopy(base);replacements={};new_rows=[];closures={}
    allowed={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in base[group].items()}
    allowed.update({(source/name).resolve():sha(source/name) for name in FILES})
    for filename in ('host_io.c','arm_instance.c','arm_engine.c'):
        row=next(row for row in base['commands'] if '-c' in row['command'] and Path(row['command'][row['command'].index('-c')+1]).name==filename)
        original=Path(row['command'][row['command'].index('-c')+1]);before=args.before/'engine/cpu/tcg'/filename
        assert before.read_bytes().replace(b'\r\n',b'\n')==original.read_bytes().replace(b'\r\n',b'\n')
        inputs[str(before.resolve())]=sha(before);target=source/'engine/cpu/tcg'/filename;obj=out/(filename+'.obj')
        command=list(row['command']);command[command.index('-c')+1]=str(target)
        command[1:1]=['-I'+str(source/'engine/cpu/tcg'),'-I'+str(source/'engine/cpu/include'),'-I'+str(original.parent)]
        for flag,value in (('-o',obj),('-MF',out/(filename+'.d')),('-MQ',obj)):command[command.index(flag)+1]=str(value)
        scan=[];skip=False
        for value in command:
            if skip:skip=False;continue
            if value in ('-o','-MF','-MQ','-MT'):skip=True;continue
            if value in ('-MD','-MMD'):continue
            if value=='-c':scan.extend(('-M','-MT','admission-deps'));continue
            scan.append(value)
        closure=dependencies(run('dependencies-'+filename,scan,row['cwd']),Path(row['cwd']))
        assert all(file in allowed and sha(file)==allowed[file] for file in closure)
        closures[filename]={str(file):sha(file) for file in closure};run('compile-'+filename,command,row['cwd'])
        replacements[row['output']]=str(obj);new_rows.append(dict(row,command=command,dependencies=scan,output=str(obj)))
        native['sourceHashes'].pop(str(original));native['dependencyHashes'].pop(str(original),None)
        native['objectHashes'].pop(row['output']);native['linkInputHashes'].pop(row['output'],None)
        native['objectHashes'][str(obj)]=sha(obj);native['linkInputHashes'][str(obj)]=sha(obj)
        native['dependencyHashes'].update(closures[filename])
    for name in FILES:native['sourceHashes'][str(source/name)]=sha(source/name)
    link=list(base['linkCommand']);index=next(i for i,value in enumerate(link) if value.startswith('@'))
    tool=Path(base['sdkRoot'])/'bin/objdump.exe';inputs[str(tool)]=sha(tool)
    parent_exports=run('reference-exports',[tool,'-p',base['provider']],out)
    export_file=out/'checked-arm.def';export_file.write_text(definition(parent_exports),encoding='utf-8',newline='\n')
    old_def=next(value for value in link if value.endswith('.def'));link[link.index(old_def)]=str(export_file)
    native['linkInputHashes'].pop(str(Path(old_def).resolve()));native['linkInputHashes'][str(export_file)]=sha(export_file)
    native['sourceHashes'][str(export_file)]=sha(export_file)
    old_rsp=Path(link[index][1:]);objects=shlex.split(old_rsp.read_text())
    assert all(objects.count(old)==1 for old in replacements)
    rsp=out/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(replacements.get(file,file)) for file in objects)+'\n',encoding='utf-8',newline='\n')
    dll=out/'lqemu-cpu-arm.dll';link[index]='@'+str(rsp);link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link]
    run('link',link,base['commands'][0]['cwd'])
    new_exports=exports(run('rebuilt-exports',[tool,'-p',dll],out))
    old_exports=exports(parent_exports)
    assert [row for row in new_exports if row[2]!='lq_cpu_io_admission_api']==[row for row in old_exports if row[2]!='lq_cpu_io_admission_api']
    assert len(new_exports)==len(old_exports) if any(row[2]=='lq_cpu_io_admission_api' for row in old_exports) else len(new_exports)==len(old_exports)+1
    legacy_link=list(link);legacy=out/'legacy-definition.dll'
    legacy_link[legacy_link.index(str(export_file))]=old_def
    legacy_link[legacy_link.index('-o')+1]=str(legacy)
    legacy_link=[('-Wl,-Map,'+str(out/'legacy.map')) if value.startswith('-Wl,-Map,') else value for value in legacy_link]
    run('link-legacy-definition',legacy_link,base['commands'][0]['cwd'])
    assert exports(run('legacy-exports',[tool,'-p',legacy],out))==exports(parent_exports)
    native['linkInputHashes'].pop(str(old_rsp),None);native['linkInputHashes'][str(rsp)]=sha(rsp)
    save(out/'closure.json',closures);save(out/'recipe.json',dict(kind='per-instance-io-admission-v1',parentNativeReportSha256=sha(args.native),sourceHashes={name:sha(source/name) for name in FILES}))
    native.update(provider=str(dll),providerSha256=sha(dll),nativeObjectReuse=True,reusedObjects=719,recompiledUnits=3,
        fullNativeRebuild=False,parentNativeReportSha256=sha(args.native),recipeSha256=sha(out/'recipe.json'),
        executions=commands,commands=new_rows,linkCommand=link,diagnosticHooks=False,defaultAdmissionEnabled=False,
        legacyDefinitionProvider=str(legacy),legacyDefinitionProviderSha256=sha(legacy),exportOrdinalsPreserved=True)
    verify(base);verify(native)
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'native-report.json',native)
    save(out/'report.json',dict(passed=True,inputs=inputs,nativeReport=str(out/'native-report.json'),nativeReportSha256=sha(out/'native-report.json'),
        commands=commands,compilerJobs=1,reusedObjects=719,recompiledUnits=3,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,provider=str(dll),sha256=sha(dll))))


if __name__=='__main__':main()
