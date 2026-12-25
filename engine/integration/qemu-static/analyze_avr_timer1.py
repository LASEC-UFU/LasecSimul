"""Replay old GPIO/Timer0 oracles against the new adapter and check SDK gates.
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
    for name in ('core','engine','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={};protected={};commands=[];runs=[];gates={}
    def load(path):
        path=Path(path).resolve();inputs[str(path)]=sha(path);return json.loads(path.read_text(encoding='utf-8'))
    core=load(a.core);engine=load(a.engine);assert core['passed'] and engine['passed'] and core['oldAdapterExcluded']
    baseline=load(ROOT/'docs/auditoria/execucao/r07-avr-relogio-c-core/manifesto.json');assert baseline['passed']
    old=load(ROOT/'docs/auditoria/execucao/r07-avr-construtores-cpp/manifesto.json')
    before=load(old['reports']['analysis']['path']);assert sha(old['reports']['analysis']['path'])==old['reports']['analysis']['sha256']
    for compiler in ('gcc','msvc'):
        for model in ('atmega328p','atmega32u4'):
            command=next(c for c in core['commands'] if c['name']==compiler+'-'+model+'-framework-probe')
            log=Path(a.core).resolve().parent/command['log'];assert sha(log)==command['logSha256'];protected[str(log)]=sha(log)
            text=log.read_text();match=re.search(r'pc=(\d+) opcode=(0x[0-9a-f]+) status=(-?\d+) cycles=(\d+) ioAddress=(0x[0-9a-f]+) writes=(\d+) results=(\d+),(\d+)',text);assert match
            pc,opcode,status,cycles,address,writes,first,second=[int(x,0) for x in match.groups()]
            assert status<0 and opcode==0x9180 and not writes and [first,second]==[165,165]
            assert address==(0xb1 if model=='atmega328p' else 0x91) and cycles==(110 if model=='atmega328p' else 1134)
            previous=before['originalFrameworkAfter'][model];assert previous['ioAddress']==0x81 and previous['cycles']==(93 if model=='atmega328p' else 1117)
            row=dict(pc=pc,opcode=opcode,cycles=cycles,ioAddress=address)
            if model in gates:assert gates[model]==row
            gates[model]=row
        provider=Path(engine['builds'][compiler]['path'])/'engine/lqemu-cpu-avr.dll';assert sha(provider)==engine['artifacts'][str(provider)];protected[str(provider)]=sha(provider)
        for case in baseline['commands']:
            cmd=case['command'];kind=Path(cmd[0]).name
            if kind=='checked_avr_gpio_test.exe' and cmd[4:6]==['0','0']:group='gpio'
            elif kind=='checked_avr_timer_test.exe' and cmd[4:6]==['0','0'] and cmd[-1]=='normal':group='timer0'
            else:continue
            for index in (2,3):
                file=Path(cmd[index]);h=baseline['artifacts'].get(str(file)) or baseline['protected'].get(str(file)) or baseline['external'].get(str(file));assert h and sha(file)==h,file;protected[str(file)]=h
            exe=Path(core['executables'][compiler][group]);assert sha(exe)==core['artifacts'][str(exe)];protected[str(exe)]=sha(exe)
            name=compiler+'-'+group+'-'+case['name'];command=[str(exe),str(provider),*cmd[2:]];log=out/(name+'.log');env=dict(os.environ)
            env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
            with log.open('wb') as file:r=subprocess.run(command,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=120)
            commands.append(dict(name=name,command=command,returncode=r.returncode,expected=0,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands);assert not r.returncode,name
            text=log.read_text(encoding='utf-8');assert 'epochs=2' in text;runs.append(dict(name=name,kind=group,epochs=2,passed=True))
    counts={k:sum(r['kind']==k for r in runs) for k in ('gpio','timer0')};assert counts==dict(gpio=4,timer0=16),counts
    driver_key=next(f for f in engine['tools'] if Path(f).name.lower()=='avr-gcc.exe')
    driver=Path(driver_key)
    assert sha(driver)==engine['tools'][driver_key];inputs[driver_key]=sha(driver)
    for name in ('io.h','iom328p.h','iom32u4.h','sfr_defs.h','common.h','portpins.h'):
        header=driver.parent.parent/'avr/include/avr'/name;assert header.is_file();inputs[str(header)]=sha(header)
    for file in (Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py'):inputs[str(file)]=sha(file)
    for group in (inputs,protected):
        for file,h in group.items():assert sha(file)==h,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,commands=commands,runs=runs,counts=counts,
        frameworkBefore=before['originalFrameworkAfter'],frameworkAfter=gates,originalFirmwareUnchanged=True,frameworkStartupAccepted=False,fullAuditComplete=False))
    print('AVR Timer1 regression/gates passed: '+str(out))


if __name__=='__main__':main()
