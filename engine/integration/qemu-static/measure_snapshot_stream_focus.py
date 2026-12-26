"""Longer paired windows for the private output-stream experiment.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import random
import statistics
import subprocess
from zipfile import ZipFile,ZIP_DEFLATED
from native_packet_sdk import environment,sha,save
from run_checkpoint_cost import differences
from test_context_retirement import verify


def verify_archive(path):
    meta=json.loads(path.read_text());archive=path.parent/meta['archive']
    assert sha(archive)==meta['archiveSha256']
    with ZipFile(archive) as z:
        assert z.testzip() is None and len(z.namelist())==len(set(z.namelist()))==len(meta['entries'])
        assert set(z.namelist())==set(meta['entries']);data={n:z.read(n) for n in z.namelist()}
    for name,raw in data.items():assert hashlib.sha256(raw).hexdigest()==meta['entries'][name]
    report=json.loads(data['report.json']);expected=json.loads(data['reference.json']);ram=bytes.fromhex(data['ram.hex'].decode('ascii'))
    assert report['passed'] and report['measuredWindows']==90 and len(report['records'])==91
    assert hashlib.sha256(ram).hexdigest()==report['referenceRamSha256'] and len(ram)==262144
    for row in report['records']:
        state=json.loads(data['states/'+row['name']+'.json'])
        assert hashlib.sha256(data['states/'+row['name']+'.json']).hexdigest()==report['artifacts'][row['state']]
        assert hashlib.sha256(data['logs/'+row['name']+'.log']).hexdigest()==report['artifacts'][row['log']]
        assert row['ramSha256']==hashlib.sha256(ram).hexdigest()==report['artifacts'][row['ram']]
        assert not differences(expected,state,ram,ram),row['name']
        assert state['profiled'] is False and state['closed'] and state['affinityRestored']
        assert state['wallNs']==row['wallNs'] and row['units']==262144
    for row in report['triples']:
        assert row['captureSpeedup']==row['reference']['wallNs']/row['candidate']['wallNs']
        assert row['againstUnit']==row['unit']['wallNs']/row['candidate']['wallNs']
    return dict(passed=True,measuredWindows=90,fullStateComparisons=91,requiresNativeDll=False,requiresOriginalTemporaryPaths=False)


def measure(a):
    paths={n:getattr(a,n).resolve() for n in ('build','functional','client')}
    reports={n:json.loads(f.read_text()) for n,f in paths.items()}
    build,functional,client=(reports[n] for n in ('build','functional','client'))
    assert all(r['passed'] for r in reports.values()) and functional['functionalProcesses']==470
    native_path=Path(build['nativeReport']);native=json.loads(native_path.read_text());verify(native)
    for report in reports.values():
        for group in ('inputs','artifacts','generated','closures','protected','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    source_report=next(Path(f) for f in functional['inputs'] if Path(f).parent.name=='functional-v2')
    original=json.loads(source_report.read_text());descriptor=next(Path(f) for f in original['inputs'] if f.endswith('.lqchip'))
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(f):sha(f) for f in (*paths.values(),native_path,descriptor,Path(__file__).resolve())}
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[];artifacts={};records=[];triples=[];expected=None;reference_ram=None
    def window(name,role,quantum):
        nonlocal expected,reference_ram
        state=out/(name+'.json');ram=out/(name+'.ram');log=out/(name+'.log')
        provider=build['providers']['fast'] if role=='candidate' else native['provider']
        cmd=list(map(str,[client['executables']['msvc'],provider,descriptor,168000000,'single' if role=='unit' else 'core',
                          1 if role=='unit' else quantum,262144,1024,4,state,ram,'none']))
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,log)
        current=json.loads(state.read_text());raw=ram.read_bytes();assert len(raw)==262144
        assert current['profiled'] is False and current['closed'] and current['affinityRestored'] and current['mmioCalls']==0
        assert all(not slot['calls'] and not slot['nanoseconds'] for slot in current['phases'])
        text=log.read_text();assert 'affinityRestored=1 closed=1' in text and 'quarantined' not in text
        if expected is None:expected=current;reference_ram=raw
        assert not differences(expected,current,reference_ram,raw),name
        for f in (state,ram,log):artifacts[str(f)]=sha(f)
        row=dict(name=name,role=role,quantum=quantum,units=262144,state=str(state),ram=str(ram),log=str(log),ramSha256=sha(ram),
                 wallNs=current['wallNs'],nsPerBlock=current['wallNs']/current['blocks'])
        records.append(row);return row
    window('reference-unit','unit',1)
    rng=random.Random(20261229)
    for repeat in range(15):
        quanta=[16,256];rng.shuffle(quanta)
        for quantum in quanta:
            roles=['unit','reference','candidate'];turn=repeat%3;roles=roles[turn:]+roles[:turn]
            if repeat%2:roles.reverse()
            rows={role:window('window-'+str(repeat)+'-'+str(quantum)+'-'+role,role,quantum) for role in roles}
            triples.append(dict(repeat=repeat,quantum=quantum,order=roles,
                captureSpeedup=rows['reference']['wallNs']/rows['candidate']['wallNs'],againstUnit=rows['unit']['wallNs']/rows['candidate']['wallNs'],**rows))
            save(out/'progress.json',dict(windows=len(records)-1,triples=len(triples)))
    summary=[]
    for quantum in (16,256):
        rows=[r for r in triples if r['quantum']==quantum];ratios=[r['captureSpeedup'] for r in rows]
        summary.append(dict(quantum=quantum,medianSpeedup=statistics.median(ratios),minSpeedup=min(ratios),maxSpeedup=max(ratios),
            medianCandidateNsPerBlock=statistics.median(r['candidate']['nsPerBlock'] for r in rows),
            medianAgainstUnit=statistics.median(r['againstUnit'] for r in rows)))
    verify(native)
    for report in reports.values():
        for group in ('inputs','artifacts','generated','closures','protected','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    report=dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,records=records,triples=triples,summary=summary,
        measuredWindows=90,matchedTriples=30,referenceProcesses=1,referenceRamSha256=hashlib.sha256(reference_ram).hexdigest(),
        warmup=1024,unitsPerWindow=262144,profiled=False,compileDuringThroughput=False,productSourceChanged=False,providerPromoted=False,irq100kMeasured=False)
    save(out/'report.json',report)
    publish=a.publish.resolve();publish.mkdir(parents=True,exist_ok=True)
    data={'report.json':(out/'report.json').read_bytes(),'reference.json':json.dumps(expected).encode('utf-8'),
          'ram.hex':(reference_ram.hex()+'\n').encode('ascii'),'source.py':Path(__file__).read_bytes()}
    for row in records:
        data['states/'+row['name']+'.json']=Path(row['state']).read_bytes();data['logs/'+row['name']+'.log']=Path(row['log']).read_bytes()
    archive=publish/'foco-evidencia.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,raw in sorted(data.items()):z.writestr(name,raw)
    manifest=publish/'foco-manifesto.json'
    assert not manifest.exists()
    save(manifest,dict(passed=True,archive=archive.name,archiveSha256=sha(archive),entries={n:hashlib.sha256(v).hexdigest() for n,v in sorted(data.items())},
        measuredWindows=90,matchedTriples=30,unitsPerWindow=262144,productSourceChanged=False,providerPromoted=False,fullAuditComplete=False))
    result=verify_archive(manifest);print(json.dumps(dict(**result,summary=summary,archiveSha256=sha(archive))))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='mode',required=True)
    run=sub.add_parser('measure')
    for name in ('build','functional','client','output','publish'):run.add_argument('--'+name,type=Path,required=True)
    check=sub.add_parser('verify');check.add_argument('--manifest',type=Path,required=True)
    a=p.parse_args()
    if a.mode=='verify':print(json.dumps(verify_archive(a.manifest)))
    else:measure(a)


if __name__=='__main__':main()
