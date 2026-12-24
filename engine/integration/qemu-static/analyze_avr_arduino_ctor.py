"""Check constructor/ICALL witnesses, immutable firmware gates and old providers.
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
    inputs={};protected={};commands=[];library={};boundaries={};original={}
    def load(path):
        path=Path(path).resolve();inputs[str(path)]=sha(path);return json.loads(path.read_text(encoding='utf-8'))
    core=load(a.core);engine=load(a.engine);circuit=load(a.circuit)
    assert core['passed'] and core['constructor'] and not core['coreRecompiled'] and not core['clockClientRebuilt']
    assert engine['passed'] and circuit['compiled']
    old=load(ROOT/'docs/auditoria/execucao/r07-avr-arduino-digital/manifesto.json')
    before=load(old['reports']['analysis']['path']);assert sha(old['reports']['analysis']['path'])==old['reports']['analysis']['sha256']
    sdk=load(old['reports']['framework']['path']);assert sha(old['reports']['framework']['path'])==old['reports']['framework']['sha256']
    def parse(text):
        match=re.search(r'pc=(\d+) opcode=(0x[0-9a-f]+) status=(-?\d+) cycles=(\d+) ioAddress=(0x[0-9a-f]+) writes=(\d+) results=(\d+),(\d+)',text);assert match,text
        pc,op,status,cycles,address,writes,first,second=[int(x,0) for x in match.groups()];assert status<0
        return dict(pc=pc,opcode=op,cycles=cycles,ioAddress=address,writes=writes,results=[first,second])
    def run(name,cmd,expected):
        log=out/(name+'.log');cmd=list(map(str,cmd));env=dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=120)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==expected,name;return log.read_text(encoding='utf-8')
    for compiler in ('gcc','msvc'):
        for model in ('atmega328p','atmega32u4'):
            for kind in ('library','framework'):
                name=compiler+'-'+kind+'-probe-'+model;command=next(c for c in core['commands'] if c['name']==name)
                log=Path(a.core).resolve().parent/command['log'];assert sha(log)==command['logSha256'];protected[str(log)]=sha(log)
                value=parse(log.read_text(encoding='utf-8'))
                if kind=='library':
                    assert value['opcode']==0xffff and value['cycles']==479 and value['writes']==2 and value['results']==[1,0]
                    if model in library:assert library[model]==value
                    library[model]=value
                else:
                    assert value['ioAddress']==0x81 and value['cycles']<16384 and not value['writes'] and value['results']==[165,165]
                    if model in boundaries:assert boundaries[model]==value
                    boundaries[model]=value
            exe=Path(core['builds'][compiler]['path'])/'checked_avr_arduino_digital_test.exe'
            probe=Path(a.core).resolve().parent/compiler/'probe.exe'
            for file in (exe,probe):assert sha(file)==core['artifacts'][str(file)];protected[str(file)]=sha(file)
            f=sdk['firmwares'][model];binary=Path(f['binary']);assert sha(binary)==sdk['artifacts'][str(binary)];protected[str(binary)]=sha(binary)
            s=f['symbols'];body=run(compiler+'-'+model+'-original-framework',[probe,binary,model,*[s['avr_digital_'+p] for p in ('input_pin','output_pin','results')]],1)
            value=parse(body);assert value['ioAddress']==0x81 and value['opcode']==0x9210 and value['cycles']==(93 if model=='atmega328p' else 1117)
            if model=='atmega328p':assert value==before['frameworkBoundaries'][model]
            else:assert before['frameworkBoundaries'][model]['opcode']==0x9409 and before['frameworkBoundaries'][model]['cycles']==1060
            if model in original:assert original[model]==value
            original[model]=value
            provider=Path(old['providers'][compiler]['path']);assert sha(provider)==old['providers'][compiler]['sha256'];protected[str(provider)]=sha(provider)
            f=circuit['firmwares'][model];s=f['symbols'];descriptor=Path(a.engine).resolve().parent/(model+'-16mhz-cpu.lqchip')
            for file in (Path(f['elf']),descriptor):protected[str(file)]=sha(file)
            body=run(compiler+'-'+model+'-legacy-provider',[exe,provider,descriptor,f['elf'],'0',0,
                *[s['avr_digital_'+p] for p in ('input_pin','output_pin','results')],s['avr_ctor_cookie'],s['avr_ctor_calls']],1)
            assert 'component->firmwareRunning() && component->health()==PluginHealthStatus::Ok' in body
    for file in (Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py'):inputs[str(file)]=sha(file)
    for group in (inputs,protected):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,commands=commands,legacyControls=4,
        library=library,frameworkBoundaries=boundaries,originalFrameworkBefore=before['frameworkBoundaries'],originalFrameworkAfter=original,
        originalFirmwareUnchanged=True,constructor=True,frameworkStartupAccepted=False,fullAuditComplete=False))
    print('Arduino constructor/boundaries passed: '+str(out))


if __name__=='__main__':main()
