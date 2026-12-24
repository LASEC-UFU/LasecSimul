"""Check SDK probe boundaries and reject pre-skip AVR providers in the Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','engine','circuit','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={};protected={};commands=[];boundaries={};library={}
    def load(path):
        path=Path(path).resolve();inputs[str(path)]=sha(path);return json.loads(path.read_text(encoding='utf-8'))
    core=load(a.core);engine=load(a.engine);circuit=load(a.circuit)
    assert core['passed'] and engine['passed'] and circuit['compiled']
    old=load(ROOT/'docs/auditoria/execucao/r07-avr-indirect/manifesto.json')
    for compiler in ('gcc','msvc'):
        for model in ('atmega328p','atmega32u4'):
            for kind in ('library','framework'):
                name=compiler+'-'+kind+'-probe-'+model;command=next(c for c in core['commands'] if c['name']==name)
                log=Path(a.core).resolve().parent/command['log'];assert sha(log)==command['logSha256'];protected[str(log)]=sha(log)
                text=log.read_text(encoding='utf-8')
                match=re.search(r'pc=(\d+) opcode=(0x[0-9a-f]+) status=(-?\d+) cycles=(\d+) ioAddress=(0x[0-9a-f]+) writes=(\d+) results=(\d+),(\d+)',text);assert match,name
                pc,op,status,cycles,address,writes,first,second=[int(x,0) for x in match.groups()]
                assert status<0
                value=dict(pc=pc,opcode=op,cycles=cycles,ioAddress=address,writes=writes,results=[first,second])
                if kind=='library':
                    assert op==0xffff and cycles==391 and address==0x25 and writes==2 and [first,second]==[1,0],(name,value)
                    if model in library:assert library[model]==value
                    library[model]=value
                else:
                    assert cycles<16384 and not writes and [first,second]==[165,165]
                    if model=='atmega328p':assert address==0x81,(name,value)
                    else:assert op==0x9409,(name,value)
                    if model in boundaries:assert boundaries[model]==value
                    boundaries[model]=value
            provider=Path(old['providers'][compiler]['path']);assert sha(provider)==old['providers'][compiler]['sha256'];protected[str(provider)]=sha(provider)
            f=circuit['firmwares'][model];s=f['symbols'];exe=Path(core['builds'][compiler]['path'])/'checked_avr_arduino_digital_test.exe'
            assert sha(exe)==core['artifacts'][str(exe)];protected[str(exe)]=sha(exe)
            descriptor=Path(a.engine).resolve().parent/(model+'-16mhz-cpu.lqchip')
            for file in (descriptor,Path(f['elf'])):protected[str(file)]=sha(file)
            name=compiler+'-'+model+'-legacy-provider';log=out/(name+'.log')
            cmd=list(map(str,[exe,provider,descriptor,f['elf'],'0',0,*[s['avr_digital_'+p] for p in ('input_pin','output_pin','results')]]))
            env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
            with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=120)
            commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=1,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
            assert r.returncode==1 and 'component->firmwareRunning() && component->health()==PluginHealthStatus::Ok' in log.read_text(encoding='utf-8'),name
    compiler=next(Path(f) for f in circuit['inputs'] if Path(f).name.lower()=='avr-gcc.exe')
    assert sha(compiler)==circuit['inputs'][str(compiler)];inputs[str(compiler)]=sha(compiler)
    log=out/'avr-toolchain-version.log';cmd=[str(compiler),'--version']
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=30)
    commands.append(dict(name='avr-toolchain-version',command=cmd,returncode=r.returncode,expected=0,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
    assert r.returncode==0 and '(GCC) 16.1.0' in log.read_text(),compiler
    for file in (Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py'):inputs[str(file)]=sha(file)
    for group in (inputs,protected):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,commands=commands,legacyControls=4,
        library=library,frameworkBoundaries=boundaries,frameworkStartupAccepted=False,fullAuditComplete=False))
    print('Arduino digital boundaries/legacy controls passed: '+str(out))


if __name__=='__main__':main()
