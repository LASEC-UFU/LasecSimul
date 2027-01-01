"""Verify two-plane live native state and accepted-page publication.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_context_retirement import verify
from test_service_api import sha,save


def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();native=read(root/'native-v2/report.json');clients=read(root/'clients-v1/report.json')
    assert native['passed'] and clients['passed']
    for name in native['providers']:verify(read(root/'native-v2'/name/'report.json'))
    for group in ('inputs','protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.descriptor,Path(__file__),root/'native-v2/report.json',root/'clients-v1/report.json')}
    commands=[];artifacts={};functional=[];negative=[];env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_'))};env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,provider,hz,mode,variant,expected=0):
        state=out/(name+'.json');ram=out/(name+'.ram');log=out/(name+'.log')
        client=clients['binaries'].get('live') or clients['binaries'].get('normal')
        assert client
        command=list(map(str,[client,native['providers'][provider],a.descriptor.resolve(),hz,mode,variant,state,ram]))
        with log.open('wb') as stream:process=subprocess.run(command,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        commands.append(dict(name=name,command=command,returncode=process.returncode,expected=expected,log=str(log),sha256=sha(log)));artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert process.returncode==expected,(name,body[-2500:])
        if expected:return body
        assert 'Live block passed:' in body and 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
        if variant=='candidate':assert 'private-separated,pool-released' in body
        for file in (state,ram):artifacts[str(file)]=sha(file)
        value=read(state);raw=ram.read_bytes();assert len(raw)==128*1024+value['snapshotBytes'] and raw[128*1024:128*1024+7]==b'LQARMSS'
        return dict(state=value,ramSha256=sha(ram),stateFile=str(state),ramFile=str(ram))
    for hz in (12000000,16000000,168000000):
        for mode in ('alu','fpu','mmio','sleep','smc','discard','revision','exit'):
            rows={variant:run(str(hz)+'-'+mode+'-'+variant,'fast',hz,mode,variant) for variant in ('baseline','candidate')}
            assert rows['baseline']['state']==rows['candidate']['state'],(hz,mode,rows)
            assert Path(rows['baseline']['ramFile']).read_bytes()==Path(rows['candidate']['ramFile']).read_bytes(),(hz,mode)
            functional.append(dict(hz=hz,mode=mode,**rows))
    for provider,marker in [('skip-publish','accepted==futureRam'),('skip-guard','api->get_reg(cpu,0,&value,&bits)==-EBUSY')]:
        body=run('negative-'+provider,provider,16000000,'alu','candidate',1)
        assert marker in body,(provider,body[-2000:]);negative.append(dict(name=provider,detected=True,marker=marker))
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,functional=functional,negativeControls=negative,
        functionalProcesses=48,fullRamRegistersClockCompared=True,publicNativeSnapshotsCompared=True,liveCommitHasNoGuestReplay=True,
        acceptedRamNeverMapsPrivateFuture=True,normalCommitHasNoRollback=True,coreSchedulerIntegration=False,
        productionPromotion=False,irqThroughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=48,negativeControls=2,liveCpuAndRam=True)))


if __name__=='__main__':main()
