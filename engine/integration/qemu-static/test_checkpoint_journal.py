"""Check first-write coverage and compare isolated journal costs against v10.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
from run_checkpoint_cost import differences
from test_context_retirement import verify
from test_service_api import sha,save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('clients','native','base','descriptor','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--functional-only',action='store_true')
    parser.add_argument('--smoke-only',action='store_true')
    args=parser.parse_args();clients=json.loads(args.clients.read_text());native=json.loads(args.native.read_text());base=json.loads(args.base.read_text())
    assert clients['passed'] and clients['checkpointClients'] and 'journal' in clients['binaries'] and native['passed'];verify(base)
    for group in ('protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    for name in native['providers']:verify(json.loads((args.native.parent/name/'report.json').read_text()))
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (args.clients,args.native,args.base,args.descriptor,Path(__file__),Path(__file__).with_name('run_checkpoint_cost.py'))}
    providers={'reference':base['provider'],**native['providers']}
    for file in providers.values():inputs[file]=sha(file)
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_'))};env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[];artifacts={};functional=[];negative=[];pairs=[]
    def run(name,client,provider,extra,expected=0):
        command=list(map(str,[clients['binaries'][client],providers[provider],args.descriptor.resolve(),*extra]));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        commands.append(dict(name=name,command=command,returncode=r.returncode,expected=expected,log=str(log),sha256=sha(log)))
        artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert r.returncode==expected,(name,body[-3000:])
        if not expected:assert 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
        return body
    def record(name,client,provider,extra,marker):
        ram=out/(name+'.ram');body=run(name,client,provider,[*extra,ram])
        data=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith(marker)))
        artifacts[str(ram)]=sha(ram);functional.append(dict(name=name,client=client,provider=provider,state=data,ramSha256=sha(ram)))
        return data,ram.read_bytes()
    def cost(name,provider,mode,quantum,units=4096,hz=16000000):
        file=out/(name+'.json');ram=out/(name+'.ram')
        run(name,'cost',provider,[hz,mode,quantum,units,1024,4,file,ram,'none'])
        data=json.loads(file.read_text());raw=ram.read_bytes()
        assert data['affinityRestored'] and data['closed'] and not data['profiled'] and not data['mmioCalls']
        assert data['ramBytes']==128*1024 and data['ramSnapshots']==2 and len(raw)==256*1024
        assert data['units']==units and data['endCycles']-data['startCycles']==units
        for path in (file,ram):artifacts[str(path)]=sha(path)
        return dict(provider=provider,stateFile=str(file),ramFile=str(ram),wallNs=data['wallNs'],blocks=data['blocks'],nsPerBlock=data['wallNs']/data['blocks']),data,raw
    for hz in ((16000000,) if args.smoke_only else (12000000,16000000,168000000)):
        for kind in ('warm','cold','overlap','cross','unaligned-host','victim','helper-tail'):
            prefix='journal-'+str(hz)+'-'+kind
            expected=record(prefix+'-reference','journal','reference',[hz,kind,'baseline'],'journalState=')
            for provider in ('fast','diagnostic'):
                name=prefix+'-'+provider;actual=record(name,'journal',provider,[hz,kind,'candidate'],'journalState=')
                assert actual==expected,name
                if provider=='diagnostic':assert 'checkpointJournal=' in (out/(name+'.log')).read_text()
        if args.smoke_only:continue
        for offset in (1024,1022):
            prefix='code-'+str(hz)+'-'+str(offset);expected=None
            for provider in ('reference','fast','diagnostic'):
                name=prefix+'-'+provider;ram=out/(name+'.ram');body=run(name,'code',provider,[hz,ram,offset])
                state=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('codeCheckpointState=')))
                actual=(state,ram.read_bytes());artifacts[str(ram)]=sha(ram)
                if expected is None:expected=actual
                else:assert actual==expected,name
                functional.append(dict(name=name,client='code',provider=provider,state=state,ramSha256=sha(ram)))
        prefix='api-'+str(hz)
        expected=record(prefix+'-baseline','api','reference',[hz,'baseline'],'coreCheckpointState=')
        for provider in ('reference','fast','diagnostic'):
            for kind in ('abort','commit'):
                name=prefix+'-'+provider+'-'+kind
                assert record(name,'api',provider,[hz,kind],'coreCheckpointState=')==expected,name
        for kind in ('plain','it-true','it-false','sp','system','multi','mixed','wide','writable','alias'):
            prefix='prefix-'+str(hz)+'-'+kind
            expected=record(prefix+'-baseline','prefix','reference',[hz,kind,'baseline'],'prefixState=')
            for provider in ('fast','diagnostic'):
                name=prefix+'-'+provider
                assert record(name,'prefix',provider,[hz,kind,'candidate'],'prefixState=')==expected,name
        for kind in ('stack-host','stack-mixed','vector-host','exception-transition','legacy-stack-host','legacy-stack-mixed','legacy-vector-host'):
            marker='Exception-transition prefix refused without host effects' if kind=='exception-transition' else 'Helper-memory barrier/rollback/RCU checks passed'
            for provider in ('reference','fast','diagnostic'):
                name='helper-'+str(hz)+'-'+kind+'-'+provider;ram=out/(name+'.ram')
                body=run(name,'prefix',provider,[hz,kind,'candidate',ram]);assert marker in body
                functional.append(dict(name=name,client='helper',provider=provider))
        _,expected,ram=cost('loop-'+str(hz)+'-baseline','reference','single',1,hz=hz)
        for provider in ('reference','fast','diagnostic'):
            for mode in ('batch','commit','prefix','replay','core'):
                for quantum in (16,64):
                    name='loop-'+str(hz)+'-'+provider+'-'+mode+'-'+str(quantum)
                    row,data,raw=cost(name,provider,mode,quantum,hz=hz);assert not differences(expected,data,ram,raw),name
                    functional.append(dict(name=name,client='loop',provider=provider,record=row))
        save(out/'functional.json',functional)
    for provider,client,kind in (('skip-store','journal','warm'),('skip-fill','journal','cold'),('skip-arm','journal','warm'),('skip-helper','prefix','stack-mixed')):
        name='negative-'+provider;ram=out/(name+'.ram')
        body=run(name,client,provider,[16000000,kind,'candidate',ram],1)
        assert '*ram==original' in body,(name,body[-1500:])
        negative.append(dict(name=name,detected=True,marker='*ram==original'))
    # No compilation, diagnostics or profiler runs during paired timing.
    if not args.functional_only and not args.smoke_only:
        for mode in ('commit','prefix','replay','core'):
            for quantum in (16,64,256):
                for pair in range(7):
                    members={};states={};rams={}
                    for provider in (('reference','fast') if pair%2==0 else ('fast','reference')):
                        name='measured-'+mode+'-'+str(quantum)+'-'+str(pair)+'-'+provider
                        members[provider],states[provider],rams[provider]=cost(name,provider,mode,quantum,8192)
                    assert not differences(states['reference'],states['fast'],rams['reference'],rams['fast'])
                    pairs.append(dict(mode=mode,quantum=quantum,pair=pair,ratio=members['reference']['wallNs']/members['fast']['wallNs'],**members))
                    save(out/'pairs.json',pairs)
    summary=[]
    for mode in ('commit','prefix','replay','core'):
        for quantum in (16,64,256):
            rows=[row for row in pairs if row['mode']==mode and row['quantum']==quantum]
            if rows:summary.append(dict(mode=mode,quantum=quantum,pairs=len(rows),medianRatio=statistics.median(row['ratio'] for row in rows),
                medianCandidateNsPerBlock=statistics.median(row['fast']['nsPerBlock'] for row in rows)))
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    report=dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,functional=functional,negativeControls=negative,pairs=pairs,summary=summary,
        functionalProcesses=sum(row['expected']==0 for row in commands)-2*len(pairs),timedWindows=2*len(pairs),privateFirstWriteJournal=True,
        fullRamRegistersClockCompared=True,diagnosticFullRamOracle=True,irqThroughputMeasured=False,productionPromotion=False,fullAuditComplete=False)
    save(out/'report.json',report);print(json.dumps({key:report[key] for key in ('passed','functionalProcesses','timedWindows','summary')}))


if __name__=='__main__':main()
