"""Compare direct checkpoint plans, rollback/prefix and paired isolated costs.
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
    parser.add_argument('--selective-mutant',type=Path,help='One-unit provider omitting all checkpoint TB invalidations')
    parser.add_argument('--fast-native',type=Path,help='One-unit code-dirty bitmap provider over the same checked parent')
    parser.add_argument('--pairs',type=int,default=7)
    args=parser.parse_args();assert 7<=args.pairs<=21
    clients=json.loads(args.clients.read_text());native=json.loads(args.native.read_text());base=json.loads(args.base.read_text())
    assert clients['passed'] and clients['checkpointClients'] and native['passed'];verify(base)
    for file,digest in clients['protected'].items():assert sha(file)==digest,file
    for file,digest in clients['artifacts'].items():assert sha(file)==digest,file
    for variant in ('fast','diagnostic','corrupt'):verify(json.loads((args.native.parent/variant/'report.json').read_text()))
    if 'drop-alias' in native['providers']:verify(json.loads((args.native.parent/'drop-alias'/'report.json').read_text()))
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (args.clients,args.native,args.base,args.descriptor,Path(__file__),Path(__file__).with_name('run_checkpoint_cost.py'))}
    providers={'reference':base['provider'],**native['providers']}
    if args.fast_native:
        overlay=json.loads(args.fast_native.read_text());assert overlay['passed']
        providers['fast']=overlay['providers']['fast'];verify(json.loads((args.fast_native.parent/'fast'/'report.json').read_text()))
        inputs[str(args.fast_native.resolve())]=sha(args.fast_native)
    if args.selective_mutant:
        mutant=json.loads(args.selective_mutant.read_text());assert mutant['passed']
        providers['drop-selective']=mutant['providers']['drop-selective']
        verify(json.loads((args.selective_mutant.parent/'drop-selective'/'report.json').read_text()))
        inputs[str(args.selective_mutant.resolve())]=sha(args.selective_mutant)
    for file in providers.values():inputs[file]=sha(file)
    env={key:value for key,value in os.environ.items() if not key.startswith(('LQEMU','LASECSIMUL_'))}
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[];artifacts={};functional=[];pairs=[];negative=[]
    def run(name,command,expected=0):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(command,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        row=dict(name=name,command=command,returncode=result.returncode,expected=expected,log=str(log),sha256=sha(log))
        commands.append(row);artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert result.returncode==expected,(name,body[-2500:])
        if not expected:assert 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
        return body
    def capture(name,client,provider,hz,kind,execution=None):
        ram=out/(name+'.ram')
        command=[clients['binaries'][client],providers[provider],args.descriptor.resolve(),hz,kind]
        if execution:command.append(execution)
        command.append(ram);body=run(name,command)
        states=[json.loads(line.split('=',1)[1]) for line in body.splitlines() if line.startswith(('coreCheckpointState=','prefixState='))]
        if states:assert len(states)==1 and ram.stat().st_size==128*1024;artifacts[str(ram)]=sha(ram)
        if provider=='diagnostic' and (client=='api' and kind!='baseline' or client=='prefix' and (execution=='candidate' or kind.startswith('legacy-'))):
            assert 'directCheckpoint=equal' in body,(name,body[-1500:])
        return states,ram,body
    for hz in (12000000,16000000,168000000):
        code_reference=None
        if 'code' in clients['binaries']:
            for offset in (0x400,0x3fe):
                code_reference=None
                for provider in ('reference','fast','diagnostic'):
                    name='code-'+str(hz)+'-'+str(offset)+'-'+provider;ram=out/(name+'.ram')
                    body=run(name,[clients['binaries']['code'],providers[provider],args.descriptor.resolve(),hz,ram,str(offset)])
                    state=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('codeCheckpointState=')))
                    if code_reference is None:code_reference=(state,ram.read_bytes())
                    else:assert (state,ram.read_bytes())==code_reference,name
                    artifacts[str(ram)]=sha(ram);functional.append(dict(name=name,kind='code-alias',provider=provider,state=state,ramSha256=sha(ram)))
                    if provider=='diagnostic':assert 'directCheckpointSynthetic=32-positive,16-refusals,live-blob-unchanged' in body
        expected,ram,_=capture('api-'+str(hz)+'-baseline','api','reference',hz,'baseline')
        for provider in ('reference','fast','diagnostic'):
            for kind in ('abort','commit'):
                name='api-'+str(hz)+'-'+provider+'-'+kind
                state,candidate,_=capture(name,'api',provider,hz,kind)
                assert expected==state and ram.read_bytes()==candidate.read_bytes(),name
                functional.append(dict(name=name,kind='api',provider=provider,state=state,ramSha256=sha(candidate)))
        for kind in ('plain','it-true','it-false','sp','system','multi','mixed','wide','writable','alias'):
            prefix='prefix-'+str(hz)+'-'+kind
            expected,ram,_=capture(prefix+'-baseline','prefix','reference',hz,kind,'baseline')
            for provider in ('fast','diagnostic'):
                name=prefix+'-'+provider;state,candidate,_=capture(name,'prefix',provider,hz,kind,'candidate')
                assert expected==state and ram.read_bytes()==candidate.read_bytes(),name
                functional.append(dict(name=name,kind='prefix',provider=provider,state=state,ramSha256=sha(candidate)))
        for kind in ('stack-host','stack-mixed','vector-host','exception-transition',
                     'legacy-stack-host','legacy-stack-mixed','legacy-vector-host'):
            marker='Exception-transition prefix refused without host effects' if kind=='exception-transition' else 'Helper-memory barrier/rollback/RCU checks passed'
            for provider in ('reference','fast','diagnostic'):
                name='helper-'+str(hz)+'-'+kind+'-'+provider
                state,_,body=capture(name,'prefix',provider,hz,kind,'candidate')
                assert not state and marker in body
                functional.append(dict(name=name,kind='helper',provider=provider))
        save(out/'functional.json',functional)
    def cost(name,provider,mode,quantum,units=4096,hz=16000000):
        state=out/(name+'.json');ram=out/(name+'.ram')
        body=run(name,[clients['binaries']['cost'],providers[provider],args.descriptor.resolve(),hz,mode,quantum,units,1024,4,state,ram,'none'])
        data=json.loads(state.read_text());raw=ram.read_bytes()
        assert data['affinityRestored'] and data['closed'] and not data['profiled'] and not data['mmioCalls']
        assert data['ramBytes']==128*1024 and data['ramSnapshots']==2 and len(raw)==256*1024
        assert data['units']==units and data['endCycles']-data['startCycles']==units
        if provider=='diagnostic' and mode not in ('single','batch'):assert 'directCheckpoint=equal' in body
        for file in (state,ram):artifacts[str(file)]=sha(file)
        return dict(provider=provider,stateFile=str(state),ramFile=str(ram),wallNs=data['wallNs'],
                    blocks=data['blocks'],nsPerBlock=data['wallNs']/data['blocks']),data,raw
    for hz in (12000000,16000000,168000000):
        _,expected,ram=cost('loop-'+str(hz)+'-baseline','reference','single',1,hz=hz)
        for provider in ('reference','fast','diagnostic'):
            for mode in ('batch','commit','prefix','replay','core'):
                for quantum in (16,64):
                    name='loop-'+str(hz)+'-'+provider+'-'+mode+'-'+str(quantum)
                    row,data,raw=cost(name,provider,mode,quantum,hz=hz)
                    assert not differences(expected,data,ram,raw),name
                    functional.append(dict(name=name,kind='loop',provider=provider,record=row))
        save(out/'functional.json',functional)
    name='corrupt-plan';state=out/(name+'.json');ram=out/(name+'.ram')
    body=run(name,[clients['binaries']['cost'],providers['corrupt'],args.descriptor.resolve(),16000000,'prefix',16,1024,1024,4,state,ram,'none'],1)
    assert 'Direct checkpoint plan differs from serialized reference' in body
    negative.append(dict(name=name,detected=True,diagnostic='Direct checkpoint plan differs from serialized reference'))
    if 'code' in clients['binaries'] and 'drop-selective' in providers:
        name='drop-selective-invalidation';ram=out/(name+'.ram')
        body=run(name,[clients['binaries']['code'],providers['drop-selective'],args.descriptor.resolve(),16000000,ram],1)
        assert 'reg(s,5)==5 && *ram==originalRam' in body
        negative.append(dict(name=name,detected=True,diagnostic='restored immutable alias executed stale code'))
    # All functional and corruption cases finish before timing. No diagnostic
    # provider or compilation runs concurrently with these paired windows.
    if not args.functional_only:
        for mode in ('commit','prefix','replay','core'):
            for quantum in (16,64,256):
                units=8192
                for pair in range(args.pairs):
                    members={};states={};rams={}
                    for provider in (('reference','fast') if pair%2==0 else ('fast','reference')):
                        name='measured-'+mode+'-'+str(quantum)+'-'+str(pair)+'-'+provider
                        members[provider],states[provider],rams[provider]=cost(name,provider,mode,quantum,units)
                    assert not differences(states['reference'],states['fast'],rams['reference'],rams['fast'])
                    pairs.append(dict(mode=mode,quantum=quantum,pair=pair,ratio=members['reference']['wallNs']/members['fast']['wallNs'],**members))
                    save(out/'pairs.json',pairs)
    summary=[]
    for mode in ('commit','prefix','replay','core'):
        for quantum in (16,64,256):
            selected=[row for row in pairs if row['mode']==mode and row['quantum']==quantum]
            if selected:summary.append(dict(mode=mode,quantum=quantum,pairs=len(selected),
                medianRatio=statistics.median(row['ratio'] for row in selected),
                medianCandidateNsPerBlock=statistics.median(row['fast']['nsPerBlock'] for row in selected)))
    for file,digest in inputs.items():assert sha(file)==digest,file
    for file,digest in artifacts.items():assert sha(file)==digest,file
    report=dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,functional=functional,negativeControls=negative,
        pairs=pairs,summary=summary,functionalProcesses=sum(row['expected']==0 for row in commands)-2*len(pairs),
        timedWindows=2*len(pairs),allRamRegistersClockCompared=True,privateDirectCapture=True,ramCopyUnchanged=True,
        irqThroughputMeasured=False,productionPromotion=False,fullAuditComplete=False)
    save(out/'report.json',report);print(json.dumps(dict(passed=True,functionalProcesses=report['functionalProcesses'],timedWindows=report['timedWindows'],summary=summary)))


if __name__=='__main__':main()
