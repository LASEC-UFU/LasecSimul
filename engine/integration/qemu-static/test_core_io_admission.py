# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise Core wrappers, old fallback, pending close and malformed ABI refusal."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
from prepare_provider_resources import dependencies
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('core','native','reference','prototype','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--historical-bindings',type=Path,help='Accepted Scheduler build with exact snapshots for its earlier source/header')
    args=parser.parse_args();core=json.loads(args.core.read_text());native=json.loads(args.native.read_text());base=json.loads(args.reference.read_text());proto=json.loads(args.prototype.read_text())
    assert core['passed'] and native['passed'] and base['passed'] and proto['passed']
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={str(file.resolve()):sha(file) for file in (args.core,args.native,args.reference,args.prototype,Path(__file__))}
    protected={};old_test=ROOT/'engine/tests/core_io_admission.cpp';old_copy=args.core.parent/'core_io_admission.cpp'
    bindings=[];scheduler_history=[]
    if args.historical_bindings:
        history=json.loads(args.historical_bindings.read_text());assert history['passed']
        scheduler_history=history['historicalSourceBindings'];inputs[str(args.historical_bindings.resolve())]=sha(args.historical_bindings)
    for group in ('inputs','protected','artifacts'):
        for file,digest in core[group].items():
            path=Path(file).resolve()
            if sha(path)!=digest:
                if path==old_test:
                    assert sha(old_copy)==digest,file;snapshot=old_copy
                else:
                    assert path in {ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp',ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.hpp'},file
                    row=next(row for row in scheduler_history if Path(row['recordedPath']).resolve()==path and row['sha256']==digest)
                    snapshot=Path(row['snapshot']);assert sha(snapshot)==digest,file
                protected[str(snapshot.resolve())]=digest;bindings.append(dict(recordedPath=file,snapshot=str(snapshot.resolve()),sha256=digest))
            else:protected[str(path)]=digest
    env=vc_environment();commands=[]

    def run(name,argv,cwd=out):
        argv=list(map(str,argv));log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(argv,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=argv,cwd=str(cwd),returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(encoding='utf-8',errors='replace');assert not result.returncode,(name,body[-2000:]);return body

    source=out/old_test.name;shutil.copy2(old_test,source);inputs[str(old_test)]=sha(old_test)
    compile_command=list(next(row['command'] for row in core['commands'] if row['name']=='compile-core_io_admission.cpp'))
    compile_command[-1]=str(source);obj=out/'AdmissionTest.obj'
    compile_command=['/Fo'+str(obj) if value.startswith('/Fo') else '/Fd'+str(out/'test.pdb') if value.startswith('/Fd') else value for value in compile_command]
    body=run('compile-test',compile_command)
    for line in body.splitlines():
        match=re.match(r'Note: including file:\s+(.*)',line)
        if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
    link=list(next(row['command'] for row in core['commands'] if row['name']=='link-core-io-admission'))
    old_obj=next(value for value in link if value.endswith('AdmissionTest.obj'));link[link.index(old_obj)]=str(obj)
    exe=out/'core-io-admission.exe'
    link=['/OUT:'+str(exe) if value.startswith('/OUT:') else '/PDB:'+str(out/'test-link.pdb') if value.startswith('/PDB:') else '/IMPLIB:'+str(out/'test.lib') if value.startswith('/IMPLIB:') else '/MAP:'+str(out/'test.map') if value.startswith('/MAP:') else value for value in link]
    run('link-test',link)
    compiler=Path('C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe');inputs[str(compiler)]=sha(compiler)
    fake_source=ROOT/'engine/tests/io_admission_bad_abi.c';inputs[str(fake_source)]=sha(fake_source);shutil.copy2(fake_source,out/fake_source.name)
    env['PATH']=str(compiler.parent)+';'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    fakes=[]
    for field in range(6):
        dll=out/f'bad-abi-{field}.dll';dep=out/f'bad-abi-{field}.d'
        run('compile-bad-'+str(field),[compiler,'-std=c11','-O2','-shared','-DBAD_FIELD='+str(field),'-I'+str(ROOT/'engine/cpu/include'),'-MD','-MT','bad-abi','-MF',dep,out/fake_source.name,'-o',dll])
        for file in dependencies(dep.read_bytes(),out):inputs[str(file)]=sha(file)
        fakes.append(dll)
    descriptor=next(row['command'][2] for row in proto['commands'] if row['name']=='16000000-v0-exclusive-reference')
    firmware=next(row['command'][3] for row in proto['commands'] if row['name']=='16000000-v0-exclusive-reference')
    for file in (descriptor,firmware,native['provider'],base['provider']):inputs[str(Path(file).resolve())]=sha(file)
    legacy=Path(native['legacyDefinitionProvider']).resolve()
    assert sha(legacy)==native['legacyDefinitionProviderSha256']
    inputs[str(legacy)]=sha(legacy)
    cases=[]
    for kind,provider,expected in [('new',native['provider'],1),('old',base['provider'],0),('legacy-definition',native['legacyDefinitionProvider'],0)]:
        modes=['exclusive','service','two']+(['pending-exclusive','pending-service'] if expected else [])
        for mode in modes:
            name=kind+'-'+mode;body=run(name,[exe,provider,descriptor,firmware,mode,expected]);assert 'CORE IO ADMISSION passed=1' in body and 'shutdown=clean' in body
            assert 'quarantined' not in body and 'shutdown failed' not in body;cases.append(dict(name=name,passed=True))
    for field,dll in enumerate(fakes):
        for mode in ('bad-exclusive','bad-service'):
            name=str(field)+'-'+mode;body=run(name,[exe,dll,descriptor,firmware,mode,1])
            assert 'abiRejected=1 creates=0' in body and 'quarantined' not in body;cases.append(dict(name=name,passed=True))
    for file,digest in {**inputs,**protected}.items():assert sha(file)==digest,file
    artifacts={str(file):sha(file) for file in (exe,obj,source,*fakes,out/fake_source.name)}
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,cases=cases,
        coreExecutable=core['core'],coreSourceRecompiled=False,sessionUnitsReused=2,testUnitsCompiled=1,normalProcesses=11,badAbiProcesses=12,
        historicalSourceBindings=bindings,coreSchedulerIntegrated=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,processes=len(cases),output=str(out))))


if __name__=='__main__':main()
