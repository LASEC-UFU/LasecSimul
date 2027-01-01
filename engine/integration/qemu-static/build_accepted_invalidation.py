"""Same owner-task mutation probe on old/new sessions, plus an omitted epoch.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
from prepare_compact_frame import replace
from test_service_api import sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','baseline','template','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());reports={name:read(getattr(a,name)) for name in ('build','baseline','template')};protected={}
    for report in reports.values():
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);env=vc_environment();commands=[];artifacts={}
    inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.baseline,a.template,Path(__file__).with_name('accepted_invalidation_probe.inc'))}
    header=out/'irq_native_probe_state.inc';body=(a.template.parent/header.name).read_text();needle='    if(!cpu)throw std::runtime_error("native frontier fixture has no observed CPU");'
    body=replace(body,needle,needle+'\n'+Path(__file__).with_name('accepted_invalidation_probe.inc').read_text());header.write_bytes(body.encode());artifacts[str(header)]=sha(header)
    source=out/'benchmark.cpp';source.write_bytes(('#include <thread>\n'+(a.template.parent/source.name).read_text()).encode());artifacts[str(source)]=sha(source)
    header=out/'live_accepted_state.h';header.write_bytes((a.build.parent/header.name).read_bytes());artifacts[str(header)]=sha(header)
    def run(name,cmd):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log),sha256=sha(log)));save(out/'commands.json',commands)
        assert not r.returncode,(name,log.read_text(errors='replace')[-2500:]);return log.read_text(errors='replace')
    def compile_(name,source,report,command):
        obj=out/(name+'.obj');cmd=next(x['command'][:] for x in report['commands'] if x['name']==command);cmd[-1]=str(source)
        cmd=['/Fo'+str(obj) if x.startswith('/Fo') else '/Fd'+str(out/(name+'.pdb')) if x.startswith('/Fd') else x for x in cmd];cmd.insert(1,'/I'+str(a.template.parent.resolve()))
        for line in run('compile-'+name,cmd).splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:
                file=str(Path(match[1].strip()).resolve());expected={**protected,**artifacts};assert file in expected and sha(file)==expected[file],file;inputs[file]=sha(file)
        artifacts[str(obj)]=sha(obj);return obj
    entry=compile_('entry',source,reports['template'],'compile-benchmark')
    source=out/'no-exit-epoch.cpp';body=(a.build.parent/'live-session.cpp').read_text();source.write_bytes(replace(body,'state->acceptedExitEpoch.fetch_add(1,std::memory_order_acq_rel);','/* negative control: omitted exit epoch */').encode());artifacts[str(source)]=sha(source)
    negative=compile_('no-exit-epoch',source,reports['build'],'compile-live-session');binaries={}
    for name,which in (('baseline','baseline'),('candidate','build'),('no-exit-epoch','build')):
        exe=out/(name+'.exe');mapfile=out/(name+'.map');cmd=next(x['command'][:] for x in reports[which]['commands'] if x['name']=='link-traced')
        cmd=[str(entry) if Path(x).name=='benchmark.obj' else str(negative) if name=='no-exit-epoch' and Path(x).name=='live-session.obj' else '/out:'+str(exe) if x.lower().startswith('/out:') else '/pdb:'+str(out/(name+'.pdb')) if x.lower().startswith('/pdb:') else '/implib:'+str(out/(name+'.lib')) if x.lower().startswith('/implib:') else '/MAP:'+str(mapfile) if x.startswith('/MAP:') else x for x in cmd]
        run('link-'+name,cmd);binaries[name]=str(exe)
        for file in (exe,mapfile):artifacts[str(file)]=sha(file)
    for file,digest in {**protected,**inputs}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,binaries=binaries,
        compilerJobs=1,privateProbe=True,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,binaries=binaries)))


if __name__=='__main__':main()
