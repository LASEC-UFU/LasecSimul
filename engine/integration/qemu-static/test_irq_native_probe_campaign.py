"""Run verified IRQ probes, corrupted-frontier controls, then paired throughput.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import datetime
import json
import os
from pathlib import Path
import subprocess
import sys
from test_context_retirement import verify
from test_service_api import sha,save


def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','base','journal','reference','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();root=args.experiment.resolve();base=read(args.base);journal=read(args.journal)
    verify(base);assert base['passed'] and journal['passed'];verify(read(args.journal.parent/'fast/report.json'))
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (args.base,args.journal,args.reference,Path(__file__),Path(__file__).with_name('test_irq_native_probe_experiment.py'))}
    candidate=root/'probe-v3/report.json';baseline=root/'baseline-v2/report.json';corrupt=root/'probe-corrupt-v2/report.json'
    for file in (candidate,baseline,corrupt):inputs[str(file)]=sha(file)
    providers={'v10':base['provider'],'journal':journal['providers']['fast']}
    for file in providers.values():inputs[file]=sha(file)
    commands=[];negative=[];accepted={};runner=Path(__file__).with_name('test_irq_native_probe_experiment.py')
    stamp=lambda:datetime.datetime.now(datetime.timezone.utc).isoformat()
    def run(name,command,expected=0,env=None):
        log=out/(name+'.log');command=list(map(str,command));start=stamp()
        with log.open('wb') as stream:result=subprocess.run(command,stdout=stream,stderr=subprocess.STDOUT,env=env,timeout=600)
        commands.append(dict(name=name,command=command,returncode=result.returncode,expected=expected,log=str(log),sha256=sha(log),startUtc=start,endUtc=stamp()))
        save(out/'commands.json',commands);assert result.returncode==expected,(name,log.read_text(errors='replace')[-3000:])
        return log.read_text(encoding='utf-8',errors='replace')
    def campaign(name,provider,diagnostic):
        command=[sys.executable,'-B',runner,'--build',candidate,'--baseline',baseline,'--reference',args.reference.resolve(),
            '--provider',provider,'--output',out/name]
        if diagnostic:command+=['--functional-only','--verify-probe']
        run(name,command);report=read(out/name/'report.json');assert report['passed'] and report['registerSnapshotCompared']
        assert report['nativeProbesRestoredAndVerified']==diagnostic
        if not diagnostic:assert len(report['measurements'])==28
        accepted[name]=dict(report=str(out/name/'report.json'),sha256=sha(out/name/'report.json'))
        save(out/'progress.json',dict(accepted=accepted,negativeControls=negative))
    for label,provider in providers.items():campaign('verified-'+label,provider,True)
    template=next(row['command'] for row in read(args.reference)['commands'] if row['name']=='0-exclusive-reference')
    mutant=read(corrupt);assert mutant['nativeProbeCorruptCount']
    env={key:value for key,value in os.environ.items() if not key.startswith(('LQEMU','LASECSIMUL_LQEMU'))}
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    for label,provider in providers.items():
        name='negative-'+label;command=[mutant['binaries']['benchmark'],provider,*template[2:10],'exclusive']
        body=run(name,command,1,env)
        marker='checked MCU requires settled 32-bit module writes'
        assert marker in body,(name,body[-2500:])
        negative.append(dict(provider=label,detected=True,marker=marker,log=str(out/(name+'.log')),sha256=sha(out/(name+'.log'))))
    # Diagnostic clients and compiler jobs have ended before timing begins.
    for label,provider in providers.items():campaign('paired-'+label,provider,False)
    for file,digest in inputs.items():assert sha(file)==digest,file
    report=dict(passed=True,inputs=inputs,commands=commands,accepted=accepted,negativeControls=negative,
        measuredWindows=56,registerSnapshotsCompared=True,fullRamMmioCompared=True,
        productionPromotion=False,asynchronousInputsCertified=False,futureAcceptanceEnabled=False,fullAuditComplete=False)
    save(out/'report.json',report)
    print(json.dumps(dict(passed=True,measuredWindows=56,statistics={name:read(row['report'])['statistics'] for name,row in accepted.items() if name.startswith('paired-')})))


if __name__=='__main__':main()
