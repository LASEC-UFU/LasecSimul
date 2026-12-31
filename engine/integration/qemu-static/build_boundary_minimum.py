"""Amortize checkpoints: retain only forecasts meeting a minimum useful span.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
from test_service_api import sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','template','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--minimum',type=int,required=True);a=p.parse_args();assert 2<=a.minimum<=64
    read=lambda f:json.loads(Path(f).read_text());prior=read(a.build);template=read(a.template)
    assert prior['passed'] and prior['wakeCatchupBoundaryFixed'] and template['passed'];protected={}
    for report in (prior,template):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report[group].items():assert sha(file)==digest,file;protected[file]=digest
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};env=vc_environment()
    inputs={str(x.resolve()):sha(x) for x in (Path(__file__),a.build,a.template)};objects={}
    def run(name,cmd):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log),sha256=sha(log)));save(out/'commands.json',commands)
        assert not r.returncode,(name,log.read_text(errors='replace')[-2500:]);return log.read_text(errors='replace')
    for name in ('planned-component','mmio-trace'):
        body=(a.template.parent/(name+'.cpp')).read_text()
        old='const auto count=state->plan(m_owner.m_scheduler,cpu,maximum);';assert body.count(old)==1
        body=body.replace(old,'auto count=state->plan(m_owner.m_scheduler,cpu,maximum);'+f'if(count>1 && count<{a.minimum}){{state->discard(cpu);count=0;}}')
        old='uint64_t pc=0;unsigned bits=0;';assert body.count(old)==1
        body=body.replace(old,f'if(maximum<{a.minimum})return uint64_t(0);'+old)
        source=out/(name+'.cpp');source.write_bytes(body.encode());obj=out/(name+'.obj')
        cmd=next(x['command'][:] for x in template['commands'] if x['name']=='compile-'+name);cmd[-1]=str(source)
        cmd=['/Fo'+str(obj) if x.startswith('/Fo') else '/Fd'+str(out/(name+'.pdb')) if x.startswith('/Fd') else x for x in cmd]
        cmd.insert(1,'/I'+str(a.template.parent.resolve()))
        for line in run('compile-'+name,cmd).splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:
                file=str(Path(match[1].strip()).resolve());assert file in protected and sha(file)==protected[file],file;inputs[file]=sha(file)
        objects[name]=obj
        for file in (source,obj):artifacts[str(file)]=sha(file)
    binaries={}
    for name,key in (('benchmark','planned-component'),('traced','mmio-trace')):
        exe=out/(name+'.exe');mapfile=out/(name+'.map');cmd=next(x['command'][:] for x in prior['commands'] if x['name']=='link-'+name)
        assert sum(Path(x).name==key+'.obj' for x in cmd)==1
        cmd=[str(objects[key]) if Path(x).name==key+'.obj' else '/out:'+str(exe) if x.lower().startswith('/out:') else '/pdb:'+str(out/(name+'.pdb')) if x.lower().startswith('/pdb:') else '/implib:'+str(out/(name+'.lib')) if x.lower().startswith('/implib:') else '/MAP:'+str(mapfile) if x.startswith('/MAP:') else x for x in cmd]
        run('link-'+name,cmd);binaries[name]=str(exe)
        for file in (exe,mapfile):artifacts[str(file)]=sha(file)
    for file,digest in {**protected,**inputs}.items():assert sha(file)==digest,file
    report={k:v for k,v in prior.items() if k not in ('inputs','protected','artifacts','commands','binaries')}
    report.update(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,binaries=binaries,
        minimumFutureUnits=a.minimum,componentUnitsRebuilt=2,driverAndSessionReused=True,productionPromotion=False)
    save(out/'report.json',report);print(json.dumps(dict(passed=True,binaries=binaries,minimum=a.minimum)))


if __name__=='__main__':main()
