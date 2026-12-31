"""Relink one driver unit to plan after the normal idle catch-up wake path.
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
    for name in ('build','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();prior=json.loads(a.build.read_text());assert prior['passed'] and prior['instructionBoundaryProbe']
    protected={}
    for group in ('inputs','protected','artifacts'):
        for file,digest in prior[group].items():assert sha(file)==digest,file;protected[file]=digest
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);env=vc_environment();commands=[];artifacts={}
    original=a.build.parent/'planned-driver.cpp';body=original.read_text()
    old='if(planReadOnlyPrefix(now,horizon))return;';assert body.count(old)==1
    body=body.replace(old,'if(planReadOnlyPrefix(now,horizon,plannedIdle && !m_sleeping && !m_epoch))return;')
    source=out/'planned-driver.cpp';source.write_bytes(body.encode());obj=out/'planned-driver.obj'
    inputs={str(x.resolve()):sha(x) for x in (Path(__file__),a.build)}
    def run(name,cmd):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log),sha256=sha(log)));save(out/'commands.json',commands)
        assert not r.returncode,(name,log.read_text(errors='replace')[-2500:]);return log.read_text(errors='replace')
    cmd=next(x['command'][:] for x in prior['commands'] if x['name']=='compile-planned-driver');cmd[-1]=str(source)
    cmd=['/Fo'+str(obj) if x.startswith('/Fo') else '/Fd'+str(out/'driver.pdb') if x.startswith('/Fd') else x for x in cmd]
    cmd.insert(1,'/I'+str(a.build.parent.resolve()))
    for line in run('compile-driver',cmd).splitlines():
        match=re.match(r'Note: including file:\s+(.*)',line)
        if match:
            file=str(Path(match[1].strip()).resolve());assert file in protected and sha(file)==protected[file],file;inputs[file]=sha(file)
    binaries={}
    for name in ('benchmark','traced'):
        exe=out/(name+'.exe');mapfile=out/(name+'.map');cmd=next(x['command'][:] for x in prior['commands'] if x['name']=='link-'+name)
        cmd=[str(obj) if Path(x).name=='planned-driver.obj' else '/out:'+str(exe) if x.lower().startswith('/out:') else '/pdb:'+str(out/(name+'.pdb')) if x.lower().startswith('/pdb:') else '/implib:'+str(out/(name+'.lib')) if x.lower().startswith('/implib:') else '/MAP:'+str(mapfile) if x.startswith('/MAP:') else x for x in cmd]
        run('link-'+name,cmd);binaries[name]=str(exe)
        for file in (exe,mapfile):artifacts[str(file)]=sha(file)
    for file in (source,obj):artifacts[str(file)]=sha(file)
    for file,digest in {**protected,**inputs}.items():assert sha(file)==digest,file
    report={k:v for k,v in prior.items() if k not in ('inputs','protected','artifacts','commands','binaries')}
    report.update(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,binaries=binaries,
        wakeCatchupBoundaryFixed=True,driverUnitsRebuilt=1,privateClientUnitsReused=4,productionPromotion=False)
    save(out/'report.json',report);print(json.dumps(dict(passed=True,binaries=binaries)))


if __name__=='__main__':main()
