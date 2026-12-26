"""Check changed GPIO contracts and Core fallback to historical step-v1 DLLs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import ROOT, sha, save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();report=json.loads(a.campaign.read_text(encoding='utf-8'));prior=json.loads(a.reference.read_text(encoding='utf-8'))
    assert report['passed'] and prior['passed'];out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    protected={str(a.campaign.resolve()):sha(a.campaign),str(a.reference.resolve()):sha(a.reference)}
    for group in ('inputs','protected','artifacts'):
        for file,digest in report[group].items():assert sha(file)==digest,file;protected[file]=digest
    inputs={str(Path(__file__).resolve()):sha(__file__)};artifacts={};commands=[]
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for compiler in ('gcc','msvc'):
        core=Path(report['builds'][compiler]['core']);new=Path(report['builds'][compiler]['engine'])/'lqemu-cpu-avr.dll'
        old=Path(prior['builds'][compiler]['engine'])/'lqemu-cpu-avr.dll'
        expected=prior['artifacts'].get(str(old),prior['protected'].get(str(old)));assert expected and sha(old)==expected;protected[str(old)]=expected
        for kind,model in [('gpio-contract','atmega328p'),('gpio-contract','atmega32u4'),('historical-step-v1','atmega32u4')]:
            target='checked_avr_gpio_test.exe' if kind=='gpio-contract' else 'checked_avr_arduino_digital_test.exe'
            row=next(r for r in prior['commands'] if Path(r['command'][0]).name.lower()==target and len(r['command'])>=4 and
                model in str(r['command'][2]) and Path(r['command'][1]).resolve()==old.resolve())
            cmd=row['command'].copy();cmd[0]=str(core/target);cmd[1]=str(new if kind=='gpio-contract' else old)
            cmd[2]=str(a.campaign.parent/(model+'.lqchip'))
            for file in (cmd[3],):
                digest=prior['artifacts'].get(file,prior['protected'].get(file));assert digest and sha(file)==digest,file;protected[file]=digest
            name=compiler+'-'+kind+'-'+model;log=out/(name+'.log')
            with log.open('wb') as stream:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
            artifacts[str(log)]=sha(log);commands.append(dict(name=name,kind=kind,command=cmd,returncode=r.returncode,expected=0,log=log.name,logSha256=sha(log)))
            save(out/'commands.json',commands);assert r.returncode==0 and 'epochs=2' in log.read_text(encoding='utf-8'),log
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,processes=6,compilerJobs=0,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,processes=6,historicalStepV1=2,gpioContracts=4)))


if __name__=='__main__':main()
