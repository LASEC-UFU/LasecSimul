# SPDX-License-Identifier: GPL-3.0-or-later
"""Challenge coherent counters and exercise real one/two-core service consumers."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','template','native','benchmark','ordering','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();core=json.loads(a.core.read_text());template=json.loads(a.template.read_text());native=json.loads(a.native.read_text());bench=json.loads(a.benchmark.read_text())
    assert core['passed'] and template['passed'] and bench['passed'];verify(native)
    xt_manifest=ROOT/'docs/auditoria/execucao/r06-xtensa-servico-core/manifesto.json';xt_meta=json.loads(xt_manifest.read_text())
    xt_path=Path(xt_meta['campaigns']['core']);xt=json.loads(xt_path.read_text())
    originals=[row['command'] for row in xt['commands'] if row['command'][0].endswith('checked_xtensa_service_mcu_test.exe')];assert len(originals)==24
    index={str(Path(file).resolve()):digest for group in ('inputs','protected','artifacts') for file,digest in xt.get(group,{}).items()}
    index[str(Path(xt['provider']).resolve())]=xt['providerSha256']
    for command in originals:
        for file in command[1:4]:assert sha(file)==index[str(Path(file).resolve())],file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={str(file.resolve()):sha(file) for file in (a.core,a.template,a.native,a.benchmark,a.ordering,Path(__file__))};protected={};commands=[];cases=[]
    for group in ('inputs','protected','artifacts'):
        for file,digest in core[group].items():assert sha(file)==digest,file;protected[file]=digest
    env=vc_environment();env['PATH']=str(Path(native['sdkRoot'])/'bin')+';'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    base=list(next(row['command'] for row in core['commands'] if row['name']=='link-lasecsimul-core'))
    entry=next(v for v in base if v.endswith('.obj') and Path(v).name=='main.obj');base.remove(entry)
    service_obj=next(v for v in base if v.endswith('AdmissionService.obj'))
    def run(name,command,timeout=180,environment=env):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=ROOT,env=environment,stdout=stream,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=command,cwd=str(ROOT),returncode=r.returncode,environment={k:v for k,v in environment.items() if k.startswith('LASECSIMUL_')},log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(errors='replace');assert not r.returncode,(name,body[-3000:]);return body
    def compile_source(name,source,command):
        obj=out/(name+'.obj');command=list(command);command[-1]=str(source)
        command.insert(1,'/I'+str(ROOT/'core/test/core/mcu'))
        command=['/Fo'+str(obj) if v.startswith('/Fo') else '/Fd'+str(out/(name+'.pdb')) if v.startswith('/Fd') else v for v in command]
        body=run('compile-'+name,command)
        for line in body.splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
        return obj
    def link(name,obj,service=None):
        exe=out/(name+'.exe');command=list(base)
        if service:command[command.index(service_obj)]=str(service)
        command.append(str(obj));command=['/OUT:'+str(exe) if v.startswith('/OUT:') else '/PDB:'+str(out/(name+'-link.pdb')) if v.startswith('/PDB:') else '/IMPLIB:'+str(out/(name+'.lib')) if v.startswith('/IMPLIB:') else '/MAP:'+str(out/(name+'.map')) if v.startswith('/MAP:') else v for v in command]
        run('link-'+name,command);return exe
    clients={}
    for name,path in (('fault','engine/tests/core_service_counter_fault.cpp'),('cohort','core/test/core/mcu/CheckedCpuServiceSchedulerTest.cpp'),
                      ('idle','core/test/core/mcu/CheckedCpuServiceIdleTest.cpp'),('xtensa','core/test/core/mcu/CheckedXtensaServiceMcuTest.cpp')):
        original=ROOT/path;source=out/original.name;shutil.copy2(original,source);inputs[str(original)]=sha(original)
        obj=compile_source(name,source,core['testCompileTemplate']);clients[name]=(obj,link(name,obj))
    source=ROOT/'core/src/mcu/lqemu/CheckedCpuService.cpp';raw=source.read_text();inputs[str(source)]=sha(source)
    assert source.read_bytes()==(a.template.parent/source.name).read_bytes()
    previous='    return s.timeApi?s.timeApi->sample(s.service,core,&out):-ENOTSUP;';assert raw.count(previous)==1
    faults={'counter':'++out.session_cycles;','generation':'++out.generation;','bound':'out.bound=0;','size':'out.struct_size=0;',
            'index':'out.core_index^=1;','reserved':'out.reserved=1;','bound-range':'out.bound=2;','clock':'++out.own.now_ps;'}
    mutant={};compile=list(next(row['command'] for row in template['commands'] if row['name']=='compile-CheckedCpuService.cpp'))
    for name,change in faults.items():
        private=out/('service-'+name+'.cpp')
        private.write_text(raw.replace(previous,'    const int status=s.timeApi?s.timeApi->sample(s.service,core,&out):-ENOTSUP;\n'
            +'    if(!status && out.bound && out.session_cycles){'+change+'}\n    return status;'),encoding='utf-8',newline='\n')
        obj=compile_source('service-'+name,private,compile);mutant[name]=link('fault-'+name,clients['fault'][0],obj)
    sample=next(row['command'] for row in bench['commands'] if row['name']=='perf-0-service-candidate');descriptor,firmware=sample[2:4]
    for file in (descriptor,firmware):inputs[str(Path(file).resolve())]=sha(file)
    body=run('valid',[clients['fault'][1],native['provider'],descriptor,firmware,'valid']);assert 'SERVICE COUNTER passed=1 valid=1' in body
    cases.append(dict(name='valid',passed=True))
    for name,exe in mutant.items():
        body=run('reject-'+name,[exe,native['provider'],descriptor,firmware,'clock' if name=='clock' else 'binding'])
        assert 'stoppedAtFirstUnit=1 leases=retired shutdown=clean' in body;cases.append(dict(name=name,caught=True))
    ordering=json.loads(a.ordering.read_text());assert ordering['passed']
    descriptors={16000000:next(Path(file) for file in ordering['inputs'] if Path(file).name=='stm32f405-v3.lqchip'),
                 12000000:next(Path(file) for file in ordering['inputs'] if Path(file).name=='fractional.lqchip')}
    for hz,desc in descriptors.items():
      assert sha(desc)==ordering['inputs'][str(desc)];inputs[str(desc.resolve())]=sha(desc)
      for name in ('cohort','idle'):
       modes=('normal','cancel','read-throw','commit-throw','frontier-cancel') if name=='cohort' else ('systick','peer-systick','external','peer-external','cancel','timer-cancel')
       for mode in modes:
        for planned in ('0','1') if name=='idle' else ('0',):
            current=dict(env);current['LASECSIMUL_TEST_PLANNED_IDLE']=planned
            for rate in ('0','1','1.5','2','2.5','3'):
                label=f'{name}-{hz}-{mode}-p{planned}-r{rate}'
                body=run(label,[clients[name][1],native['provider'],desc,rate,mode],environment=current)
                marker='SERVICE_SCHEDULER cohorts=3 sessions=6' if name=='cohort' else 'SERVICE_IDLE cohorts=3 sessions=6'
                assert marker in body and 'quarantined' not in body and 'shutdown failed' not in body
                cases.append(dict(name=label,passed=True))
    inputs[str(xt_manifest)]=sha(xt_manifest);inputs[str(xt_path)]=sha(xt_path)
    for i,command in enumerate(originals):
        for file in command[1:4]:assert sha(file)==index[str(Path(file).resolve())],file;inputs[str(Path(file).resolve())]=sha(file)
        body=run('xtensa-'+str(i),[clients['xtensa'][1],*command[1:]],timeout=90)
        assert 'XTENSA SERVICE CORE epochs=3' in body;cases.append(dict(name='xtensa-'+str(i),passed=True))
    verify(native)
    for file,digest in {**inputs,**protected}.items():assert sha(file)==digest,file
    artifacts={str(file):sha(file) for file in out.iterdir() if file.suffix in ('.cpp','.obj','.exe')}
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,cases=cases,
        negativeControls=8,positiveControl=1,processes=len(cases),compilerJobs=1,nativeProvidersRebuilt=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,processes=len(cases),negativeControls=8)))


if __name__=='__main__':main()
