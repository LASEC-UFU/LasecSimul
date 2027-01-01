"""Validate owned callbacks, IRQ deassert and new-deadline retraction on real models.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','native','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());build=read(a.build);native=read(a.native);reference=read(a.reference);protected={}
    for report in (build,reference):
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    for variant in ('fast','no-irq','no-limit'):verify(read(a.native.parent/variant/'report.json'))
    baseline=next(row['candidate'] for row in reference['functional'] if row['backend']=='exclusive')
    core=read(next(Path(f) for f in reference['protected'] if Path(f).parent.name=='minimum-4-v1' and Path(f).name=='report.json'))
    a.output.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};states={};traces={};functional=[];controls=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(reference['environment'])
    def run(name,variant,spin,quantum=64,coreRun=False,expect=0):
        settings=env.copy();state=a.output/(name+'-state.json');log=a.output/(name+'.log');duration='1' if spin else '100'
        firmware=build['spinFirmware'] if spin else baseline['command'][3]
        if coreRun:cmd=[core['binaries']['traced'],native['providers'][variant],baseline['command'][2],firmware,duration,duration,'100000','0','0','4','exclusive',str(state)]
        else:
            settings['LQEMU_TEST_REQUIRE_OWNED_MMIO']='1'
            cmd=[build['binaries']['domain'],native['providers'][variant],baseline['command'][2],firmware,duration,duration,str(quantum),'4',str(int(not expect)),str(state)]
        with log.open('wb') as stream:r=subprocess.run(cmd,env=settings,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expect,log=str(log.resolve()),sha256=sha(log)));save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert r.returncode==expect,(name,r.returncode,body[-2500:])
        assert 'TCG contexts released' in body,name
        if expect:
            assert ('before==warm/10000-1' in body or 'next(m_modelNow)>at' in body or ': budget' in body),body[-1500:]
            controls.append(dict(name=name,detected=True,cleanShutdown=True,returncode=r.returncode));return
        states[name]=read(state);traces[name]=[x for x in body.splitlines() if x.startswith('irqMmio=')];artifacts[str(state.resolve())]=sha(state)
        if not coreRun:
            counts=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('ownerDomain=')))
            assert counts['ownedMmioEnabled'] and counts['ownedCallbacksLifetime']>0 and counts['ownedLimitsLifetime']>0
            functional.append(dict(name=name,metrics=counts))
    run('spin-core','fast',True,coreRun=True)
    run('spin-unit','fast',True,1);run('spin-bulk','fast',True,1024)
    assert states['spin-core']==states['spin-unit']==states['spin-bulk'],'spin full state differed'
    assert traces['spin-core'] and traces['spin-core']==traces['spin-unit']==traces['spin-bulk'],'spin trace differed'
    run('no-irq','no-irq',False,64,expect=1)
    run('no-limit','no-limit',True,1024,expect=1)
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.native,a.reference)},
        protected=protected,artifacts=artifacts,commands=commands,functional=functional,negativeControls=controls,
        spinCompleteStateAndMmioEqual=True,invalidContextRefusalsChecked=True,productionPromotion=False,closedWorldExperiment=True,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=2,spinFullStateEqual=True)))


if __name__=='__main__':main()
