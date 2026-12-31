"""Relink one diagnostic driver unit to identify a refused recovery precisely.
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
    p.add_argument('--build',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();report=json.loads(a.build.read_text());assert report['passed'] and report['managedLiveFixture']
    protected={}
    for group in ('inputs','protected','artifacts'):
        for file,digest in report[group].items():assert sha(file)==digest,file;protected[file]=digest
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);env=vc_environment();commands=[]
    original=a.build.parent/'planned-driver.cpp';body=original.read_text()
    old='if(elapsed!=expected)throw std::logic_error("managed recovery omitted accepted prefix");'
    assert body.count(old)==1
    body=body.replace(old,'''if(elapsed!=expected){std::fprintf(stderr,"managedPrefixMismatch={\\"actual\\":%llu,\\"expected\\":%llu}\\n",(unsigned long long)elapsed,(unsigned long long)expected);std::fflush(stderr);throw std::logic_error("managed recovery omitted accepted prefix");}''')
    source=out/'planned-driver.cpp';source.write_bytes(body.encode());obj=out/'planned-driver.obj'
    inputs={str(Path(__file__).resolve()):sha(__file__),str(a.build.resolve()):sha(a.build)}
    def run(name,cmd):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log),sha256=sha(log)));save(out/'commands.json',commands)
        assert not r.returncode,(name,log.read_text(errors='replace')[-2500:]);return log.read_text(errors='replace')
    cmd=next(x['command'][:] for x in report['commands'] if x['name']=='compile-planned-driver')
    cmd[-1]=str(source);cmd=['/Fo'+str(obj) if x.startswith('/Fo') else '/Fd'+str(out/'driver.pdb') if x.startswith('/Fd') else x for x in cmd]
    cmd.insert(1,'/I'+str(a.build.parent.resolve()))
    for line in run('compile-driver',cmd).splitlines():
        match=re.match(r'Note: including file:\s+(.*)',line)
        if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
    exe=out/'traced.exe';mapfile=out/'traced.map'
    cmd=next(x['command'][:] for x in report['commands'] if x['name']=='link-traced')
    cmd=[str(obj) if Path(x).name=='planned-driver.obj' else '/out:'+str(exe) if x.lower().startswith('/out:') else '/pdb:'+str(out/'traced.pdb') if x.lower().startswith('/pdb:') else '/implib:'+str(out/'traced.lib') if x.lower().startswith('/implib:') else '/MAP:'+str(mapfile) if x.startswith('/MAP:') else x for x in cmd]
    run('link-traced',cmd)
    for file,digest in {**protected,**inputs}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,commands=commands,inputs=inputs,protected=protected,
        artifacts={str(x):sha(x) for x in (source,obj,exe,mapfile)},binary=str(exe),driverUnitsRebuilt=1,
        diagnosticOnly=True,recoveryBehaviorUnchanged=True,productionPromotion=False))
    print(json.dumps(dict(passed=True,binary=str(exe))))


if __name__=='__main__':main()
