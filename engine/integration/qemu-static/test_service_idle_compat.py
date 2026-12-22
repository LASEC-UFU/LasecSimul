"""Check one-core service ABI and native legacy lifecycle on the new provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess,sys
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Service idle verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('provider','descriptor','baseline','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    inputs={str(ROOT/n):sha(ROOT/n) for n in ('engine/tests/cpu_service_dll_client.c','engine/tests/run_checked_lifecycle.py','engine/integration/qemu-static/test_service_idle_compat.py')}
    original=ROOT/'engine/tests/cpu_service_dll_client.c';text=original.read_text();anchor='cores[1].model="cortex-m4f";';assert text.count(anchor)==1
    text=text.replace(anchor,anchor+'info.core_count=1;').replace('api->open(service,2,','api->open(service,1,');source=a.output/'one.c';source.write_bytes(text.encode());runs=[];executables={}
    def execute(label,command,env,marker):
        r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=40);log=a.output/(label+'.log');log.write_bytes(r.stdout)
        row=dict(label=label,command=command,returncode=r.returncode,passed=r.returncode==0 and marker in r.stdout,log=log.name,logSha256=sha(log));runs.append(row);save(a.output/'runs.json',runs);assert row['passed'],label
    for compiler in ('gcc','msvc'):
        directory=a.output/compiler;directory.mkdir();exe=directory/'one.exe';env=vc_environment() if compiler=='msvc' else dict(os.environ)
        if compiler=='gcc':command=['C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe','-std=c11','-O2','-municode','-I'+str(ROOT/'engine/cpu/include'),str(source),'-o',str(exe)]
        else:command=[shutil.which('cl',path=env['PATH']),'/nologo','/std:c11','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/include'),str(source),'/Fe'+str(exe),'/Fo'+str(directory)+'/']
        execute('build-'+compiler,command,env,b'');executables[str(exe)]=sha(exe)
        env=dict(env)
        for clock in ('legacy','rational'):
            env['LASECSIMUL_LQEMU_CLOCK']=clock;execute('one-'+compiler+'-'+clock,[str(exe),str(a.provider.resolve()),str(a.descriptor.resolve())],env,b'SYNC_ABI table=24 lookupRefused=1 unboundRefused=1 busyEpochRefused=1 ownerRefused=1 outputPreserved=1 noInstructionCharge=1')
        previous=json.loads((a.baseline/('legacy-'+compiler)/'report.json').read_text());probe=previous['runs'][0]['command'][0];client=next(r['command'][0] for r in previous['runs'] if r['label']=='isolated-sequential-0')
        executables[probe]=sha(probe);executables[client]=sha(client);env['LASECSIMUL_LQEMU_CLOCK']='legacy'
        execute('legacy-'+compiler,[sys.executable,str(ROOT/'engine/tests/run_checked_lifecycle.py'),'--client',client,'--probe',probe,'--provider',str(a.provider.resolve()),'--descriptor',str(a.descriptor.resolve()),'--output',str(a.output/('legacy-'+compiler))],env,b'"passed": true')
    for path,digest in inputs.items():assert sha(path)==digest,path
    save(a.output/'report.json',dict(passed=True,inputs=inputs,provider=str(a.provider.resolve()),providerSha256=sha(a.provider),descriptor=str(a.descriptor.resolve()),descriptorSha256=sha(a.descriptor),source=str(source),sourceSha256=sha(source),executables=executables,runs=runs,scope='One-core public service ABI in GCC/MSVC and legacy/rational modes, plus 12 unchanged native legacy client/lifecycle observations.'))
    print(json.dumps(dict(passed=True,oneCoreAbiCases=4,legacyLifecycleObservations=12)))
if __name__=='__main__':main()
