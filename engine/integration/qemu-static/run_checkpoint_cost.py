"""Pair unprofiled cost windows; compare full RAM/17 registers/5 clock fields.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import datetime
import hashlib
import json
from pathlib import Path
import random
import statistics
import subprocess
from native_packet_sdk import environment,sha,save

STATE_FIELDS=('units','warmup','startCycles','endCycles','ramBytes','ramSnapshots','startClock','clock','startRegs','regs')
CLOCK_FIELDS={'nowPs','periodNum','denominator','phase','frequencyHz'}


def differences(expected,actual,expected_ram,actual_ram):
    fields=[key for key in STATE_FIELDS if expected[key]!=actual[key]]
    if expected_ram!=actual_ram:fields.append('fullRam')
    return fields


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--repetitions',type=int,default=7);a=p.parse_args();assert a.repetitions>=7
    build=json.loads(a.build.read_text());assert build['passed'] and build['compiledUnits']==2
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(f.resolve()):sha(f) for f in (a.build,a.descriptor,Path(__file__))}
    for group in ('inputs','protected','artifacts','closures','reusedObjects'):
        for file,digest in build[group].items():assert sha(file)==digest,file
    provider=Path(build['nativeProvider']);assert sha(provider)==build['nativeProviderSha256'];inputs[str(provider)]=sha(provider)
    env=environment(Path(build['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    artifacts={};commands=[];records=[];references={};controls=[];pairs=[];profiles=[];functional=[]
    stamp=lambda:datetime.datetime.now(datetime.timezone.utc).isoformat()
    def progress():
        save(out/'progress.json',dict(functional=len(functional),oracleControls=len(controls),pairs=len(pairs),profiles=len(profiles),processes=len(records)))
    def window(label,compiler,mode,quantum,units,hz=168000000,control='none'):
        state=out/(label+'.json');ram=out/(label+'.ram');log=out/(label+'.log')
        cmd=list(map(str,[build['executables'][compiler],provider,a.descriptor.resolve(),hz,mode,quantum,units,1024,4,state,ram,control]))
        start=stamp()
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=label,command=cmd,cwd=str(out),returncode=r.returncode,log=str(log),startUtc=start,endUtc=stamp()))
        save(out/'commands.json',commands);assert not r.returncode,(label,r.returncode,log)
        body=log.read_text(encoding='utf-8');assert 'affinityRestored=1 closed=1' in body and 'quarantined' not in body
        data=json.loads(state.read_text());raw=ram.read_bytes()
        assert data['ramBytes']==131072 and data['ramSnapshots']==2 and len(raw)==262144
        assert data['affinityRestored'] and data['closed'] and data['mmioCalls']==0
        assert data['profiled']==(control=='profile') and data['wallNs']>0
        assert len(data['regs'])==len(data['startRegs'])==17 and set(data['clock'])==set(data['startClock'])==CLOCK_FIELDS
        blocks=(data['units']+quantum-1)//quantum;assert data['blocks']==blocks
        assert data['endCycles']-data['startCycles']==data['units']
        assert data['begins']==(0 if mode in ('single','batch') else blocks)
        assert data['commits']==(blocks if mode in ('commit','prefix','core') else 0)
        assert data['aborts']==(blocks if mode=='replay' else 0)
        assert data['runs']>=(2*blocks if mode=='replay' else blocks)
        for file in (state,ram,log):artifacts[str(file)]=sha(file)
        row=dict(label=label,compiler=compiler,mode=mode,quantum=quantum,units=units,hz=hz,control=control,
                 state=str(state),ram=str(ram),wallNs=data['wallNs'],nsPerUnit=data['wallNs']/data['units'],nsPerBlock=data['wallNs']/blocks,
                 processCpuNs=data['processCpuNs'],profiled=data['profiled'])
        records.append(row);return row,data,raw
    def reference(hz,units,compiler='msvc'):
        key=str(hz)+'-'+str(units)
        if key not in references:
            row,data,ram=window('reference-'+key,compiler,'single',1,units,hz)
            references[key]=dict(row=row,state=data,ram=ram)
        return references[key]
    def checked(label,compiler,mode,quantum,units,hz=168000000,control='none'):
        expected=reference(hz,units,compiler)
        row,data,ram=window(label,compiler,mode,quantum,units,hz,control)
        diff=differences(expected['state'],data,expected['ram'],ram)
        assert not diff,(label,diff)
        return row,data
    # Functional coverage is separate from paired throughput windows.
    for compiler in ('gcc','msvc'):
        for hz in (12000000,16000000,168000000):
            for mode in ('single','batch','commit','prefix','replay','core'):
                for quantum in ((1,) if mode=='single' else (16,1024)):
                    row,_=checked('functional-'+compiler+'-'+str(hz)+'-'+mode+'-'+str(quantum),compiler,mode,quantum,4096,hz)
                    functional.append(row);progress()
    for compiler in ('gcc','msvc'):
        expected=reference(168000000,4096,compiler)
        for control,required in (('ram','fullRam'),('xpsr','regs'),('clock','clock'),('missing','units')):
            row,data,ram=window('control-'+compiler+'-'+control,compiler,'prefix',16,4096,control=control)
            diff=differences(expected['state'],data,expected['ram'],ram);assert required in diff,(control,diff)
            controls.append(dict(compiler=compiler,control=control,detected=True,differences=diff,record=row));progress()
    quanta=(1,4,16,64,128,256,512,1024);modes=('batch','commit','prefix','replay','core')
    order=[(mode,quantum) for mode in modes for quantum in quanta];rng=random.Random(20261226)
    save(out/'plan.json',dict(primaryCompiler='msvc',repetitions=a.repetitions,quanta=quanta,modes=modes,warmup=1024,
        unitsRule='min(32768,max(2048,quantum*512))',ownerCpu=4,seed=20261226,profilingDuringThroughput=False))
    for repeat in range(a.repetitions):
        rng.shuffle(order)
        for index,(mode,quantum) in enumerate(order):
            units=min(32768,max(2048,quantum*512));prefix='pair-'+str(repeat)+'-'+mode+'-'+str(quantum)
            members={}
            for role in (('baseline','candidate') if (repeat+index)%2 else ('candidate','baseline')):
                row,_=checked(prefix+'-'+role,'msvc','single' if role=='baseline' else mode,1 if role=='baseline' else quantum,units)
                assert not row['profiled'];members[role]=row
            pairs.append(dict(repeat=repeat,mode=mode,quantum=quantum,units=units,
                ratio=members['baseline']['wallNs']/members['candidate']['wallNs'],**members));progress()
    # Public-call phase probes run only AFTER all throughput windows.
    for mode in ('commit','prefix','replay','core'):
        for repeat in range(3):
            row,data=checked('profile-'+mode+'-'+str(repeat),'msvc',mode,16,16384,control='profile')
            phases={name:dict(calls=slot['calls'],meanNs=slot['nanoseconds']/slot['calls'] if slot['calls'] else None)
                for name,slot in zip(('beginWrapper','runWrapper','resolveWrapper','coreCommitWrapper'),data['phases'])}
            profiles.append(dict(mode=mode,repeat=repeat,phases=phases,record=row));progress()
    summary=[]
    for mode in modes:
        for quantum in quanta:
            rows=[row for row in pairs if row['mode']==mode and row['quantum']==quantum];ratios=[row['ratio'] for row in rows]
            summary.append(dict(mode=mode,quantum=quantum,pairs=len(rows),medianRatio=statistics.median(ratios),minRatio=min(ratios),maxRatio=max(ratios),
                medianCandidateNsPerUnit=statistics.median(row['candidate']['nsPerUnit'] for row in rows),
                medianCandidateNsPerBlock=statistics.median(row['candidate']['nsPerBlock'] for row in rows)))
    reference_info={}
    for key,value in references.items():
        text=out/('reference-full-'+key+'.json')
        save(text,dict(state={field:value['state'][field] for field in STATE_FIELDS},ramSnapshotsHex=value['ram'].hex()))
        artifacts[str(text)]=sha(text);reference_info[key]=dict(file=str(text),sha256=sha(text),source=value['row'])
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    for group in ('inputs','protected','artifacts','closures','reusedObjects'):
        for file,digest in build[group].items():assert sha(file)==digest,file
    assert len(functional)==66 and len(controls)==8 and len(pairs)==40*a.repetitions and len(profiles)==12
    report=dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,records=records,functional=functional,oracleControls=controls,
        pairs=pairs,profiles=profiles,summary=summary,references=reference_info,functionalProcesses=66,negativeControls=8,
        pairedWindows=2*len(pairs),phaseProcesses=12,syntheticRamLoop=True,ramBytes=131072,registers=17,clockFields=5,
        originalFirmwareUsed=False,productProviderChanged=False,productionGrantsChanged=False,irq100kMeasured=False,fullAuditComplete=False)
    save(out/'report.json',report)
    print(json.dumps(dict(passed=True,functionalProcesses=66,pairedWindows=2*len(pairs),phaseProcesses=12)))

if __name__=='__main__':main()
