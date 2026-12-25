# SPDX-License-Identifier: GPL-3.0-or-later
"""Challenge the Scheduler oracle with three intentionally broken private builds."""
import argparse
import json
from pathlib import Path
import re
import subprocess
from test_service_api import ROOT,sha,save,vc_environment
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('product','tests','positive','native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();product=json.loads(a.product.read_text());tests=json.loads(a.tests.read_text());positive=json.loads(a.positive.read_text())
    native=json.loads(a.native.read_text());verify(native)
    assert product['passed'] and tests['passed'] and positive['passed']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];cases=[];protected={};bindings=[]
    inputs={str(file.resolve()):sha(file) for file in (a.product,a.tests,a.positive,a.native,Path(__file__))};env=vc_environment()
    env['PATH']=str(Path(native['sdkRoot'])/'bin')+';'+env['PATH']
    for path,report in ((a.product,product),(a.tests,tests),(a.positive,positive)):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():
                current=Path(file).resolve()
                if sha(current)!=digest:
                    snapshot=path.parent/'core_scheduler_io_admission.cpp'
                    assert current==ROOT/'engine/tests/core_scheduler_io_admission.cpp' and sha(snapshot)==digest,file
                    protected[str(snapshot.resolve())]=digest;bindings.append(dict(recordedPath=file,snapshot=str(snapshot.resolve()),sha256=digest))
                else:protected[str(current)]=digest
    source=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp';raw=source.read_text();inputs[str(source)]=sha(source)
    changes={
        'allow-future':('const uint64_t allowed=m_result.cycles+accepted-1;','const uint64_t allowed=UINT64_MAX;'),
        'rounded-event':('(horizon-(m_discreteAdmission?1:0))*1000','horizon*1000'),
        'ignore-quiet':('m_discreteAdmission?m_scheduler.nextEventSnapshotNs():m_scheduler.nextLoudEventSnapshotNs()','m_scheduler.nextLoudEventSnapshotNs()')}
    def run(name,command,expected=0,cwd=out,environment=env):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=cwd,env=environment,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(errors='replace')
        assert (r.returncode==0 if expected==0 else r.returncode!=0),(name,body[-2500:]);return body
    for kind,(old,new) in changes.items():
        assert raw.count(old)==1,kind;private=out/(kind+'.cpp');private.write_text(raw.replace(old,new),encoding='utf-8',newline='\n')
        obj=out/(kind+'.obj');compile=list(next(row['command'] for row in product['commands'] if row['name']=='compile-CheckedCpuScheduler.cpp'))
        compile[-1]=str(private);compile=['/Fo'+str(obj) if v.startswith('/Fo') else '/Fd'+str(out/(kind+'.pdb')) if v.startswith('/Fd') else v for v in compile]
        body=run('compile-'+kind,compile)
        for line in body.splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
        link=list(next(row['command'] for row in tests['commands'] if row['name']=='link-scheduler-io-admission'))
        previous=next(v for v in link if v.endswith('CheckedCpuScheduler.cpp.obj'));link[link.index(previous)]=str(obj);exe=out/(kind+'.exe')
        link=['/OUT:'+str(exe) if v.startswith('/OUT:') else '/PDB:'+str(out/(kind+'-link.pdb')) if v.startswith('/PDB:') else '/IMPLIB:'+str(out/(kind+'.lib')) if v.startswith('/IMPLIB:') else '/MAP:'+str(out/(kind+'.map')) if v.startswith('/MAP:') else v for v in link]
        run('link-'+kind,link)
        for hz in (16000000,12000000):
            reference=next(row for row in positive['runs'] if row['name']==f'{hz}-v0-o0-r0-reference')
            original=next(row for row in positive['commands'] if row['name']==f'{hz}-v0-o0-r0-admitted')
            command=list(original['command']);command[0]=str(exe);current=dict(env);current.update(original['environment'])
            assert command[1]==native['provider']
            name=kind+'-'+str(hz);body=run(name,command,expected=1 if kind=='allow-future' else 0,environment=current,cwd=ROOT)
            if kind=='allow-future':assert 'unsettled checked MMIO' in body
            else:
                result=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('schedulerAdmission=')))
                assert result['observers']!=reference['observers'],name
            cases.append(dict(name=name,caught=True,reason='future callback rejected' if kind=='allow-future' else 'quiet register/RAM/counter oracle differs'))
    verify(native)
    for file,digest in {**inputs,**protected}.items():assert sha(file)==digest,file
    artifacts={str(file):sha(file) for file in out.iterdir() if file.suffix in ('.cpp','.obj','.exe')}
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,cases=cases,
        historicalSourceBindings=bindings,negativeProcesses=6,brokenSchedulerVariants=3,productionSourceChanged=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeProcesses=6)))


if __name__=='__main__':main()
