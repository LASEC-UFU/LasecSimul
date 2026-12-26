"""Verify snapshot-view evidence as data, without loading a provider or SDK.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
from zipfile import ZipFile
STATE_FIELDS=('units','warmup','startCycles','endCycles','ramBytes','ramSnapshots','startClock','clock','startRegs','regs')


def verify(root):
    if not __debug__:raise RuntimeError('Run without -O')
    manifest=json.loads((root/'manifesto.json').read_text(encoding='utf-8'))
    archive=root/manifest['archive'];assert hashlib.sha256(archive.read_bytes()).hexdigest()==manifest['archiveSha256']
    with ZipFile(archive) as bundle:
        names=bundle.namelist();assert len(names)==len(set(names)) and set(names)==set(manifest['entrySha256'])
        payload={name:bundle.read(name) for name in names}
    for name,data in payload.items():
        assert hashlib.sha256(data).hexdigest()==manifest['entrySha256'][name],name
        data.decode('utf-8');assert b'\0' not in data
    reports={name:json.loads(payload[entry]) for name,entry in manifest['reports'].items()}
    assert all(report['passed'] for report in reports.values())
    def content(file):
        item=manifest['files'][file];data=payload[item['entry']]
        if item['kind']=='hex':data=bytes.fromhex(data.decode('ascii'))
        assert hashlib.sha256(data).hexdigest()==item['sha256'],file
        return data
    def log(row):
        data=content(row['log'])
        if row.get('logSha256'):assert hashlib.sha256(data).hexdigest()==row['logSha256']
        return data.decode('utf-8').replace('\r\n','\n')
    for report in reports.values():
        for group in ('inputs','artifacts','generated','closures','reusedObjects'):
            for file,digest in report.get(group,{}).items():
                if file in manifest['files']:assert manifest['files'][file]['sha256']==digest,file
    reference=reports['reference'];baseline={row['name']:row for row in reference['commands']}
    assert reference['functionalProcesses']==232
    def replay(name):
        report=reports[name];assert report['functionalProcesses']==232 and report['publicAbiProcesses']==8
        rows={row['name']:row for row in report['commands']}
        assert len(report['cases'])==232 and len({case['name'] for case in report['cases']})==232
        assert {case['name'] for case in report['cases']}=={case['name'] for case in reference['cases']}
        for case in report['cases']:
            row=rows[case['name']];old=baseline[case['name']];assert not row['returncode']
            actual,expected=log(row),log(old)
            if case['kind']=='checkpoint':
                found=False
                for prefix in ('coreCheckpointState=','prefixState='):
                    parse=lambda value:[json.loads(line[len(prefix):]) for line in value.splitlines() if line.startswith(prefix)]
                    assert parse(actual)==parse(expected)
                    if parse(actual):assert content(row['command'][-1])==content(old['command'][-1]);found=True
                if not found:assert 'Helper-memory barrier/rollback/RCU checks passed' in actual or 'Exception-transition prefix refused without host effects' in actual
            elif case['kind']=='loop':
                a=json.loads(content(row['command'][-2]));b=json.loads(content(old['command'][-2]))
                assert all(a[key]==b[key] for key in STATE_FIELDS)
                assert content(row['command'][-1])==content(old['command'][-1])
            else:
                assert case['kind']=='save-load'
                parse=lambda value:[json.loads(line) for line in value.splitlines() if line.startswith('{')]
                assert parse(actual)==parse(expected) and len(parse(actual))==1
            assert 'RCU callbacks drained and thread joined; pending=0' in actual
        for case in report['abiCases']:
            row=rows[case['name']];assert not row['returncode'] and 'Idle query client:' in log(row)
    for name in ('workspace-fast','workspace-diagnostic','view-fast','view-diagnostic','fuzz-functional','functional'):replay(name)
    def diagnostic(name,marker):
        found=[row for row in reports[name]['commands'] if marker in log(row)]
        assert len(found)==150 and all(log(row).count(marker)==1 for row in found)
        return found
    diagnostic('workspace-diagnostic','irqWorkspaceSynthetic=512 cpuBytes=22080 nvicBytes=4864')
    diagnostic('view-diagnostic','snapshotViewCompared=1')
    diagnostic('fuzz-functional','snapshotViewFuzzCases=138')
    for name,marker in (('workspace-controls','IRQ workspace reference mismatch'),('view-controls','snapshot view reference mismatch')):
        report=reports[name];assert report['negativeControls']==2
        assert len(report['commands'])==2 and all(row['returncode']==1 and marker in log(row) for row in report['commands'])
    def timing(name):
        report=reports[name];assert report['throughputWindows']==84 and report['profileProcesses']==12 and report['fullStateAndRamEqual']
        assert len(report['pairs'])==42 and len(report['profiles'])==12
        for pair in report['pairs']:
            a,b=pair['reference'],pair['candidate'];assert pair['speedup']==a['wallNs']/b['wallNs']
            left,right=json.loads(content(a['state'])),json.loads(content(b['state']))
            assert left['wallNs']==a['wallNs'] and right['wallNs']==b['wallNs']
            assert a['nsPerBlock']==left['wallNs']/left['blocks'] and b['nsPerBlock']==right['wallNs']/right['blocks']
            assert all(left[key]==right[key] for key in STATE_FIELDS)
            assert content(a['ram'])==content(b['ram']) and len(content(a['ram']))==262144
            assert not left['profiled'] and not right['profiled'] and left['closed'] and right['closed']
        for summary in report['summary']:
            rows=[row for row in report['pairs'] if row['mode']==summary['mode'] and row['quantum']==summary['quantum']]
            assert len(rows)==7 and summary['medianSpeedup']==statistics.median(row['speedup'] for row in rows)
            assert summary['minSpeedup']==min(row['speedup'] for row in rows) and summary['maxSpeedup']==max(row['speedup'] for row in rows)
            assert summary['fasterPairs']==sum(row['speedup']>1 for row in rows)
            assert summary['medianCandidateNsPerBlock']==statistics.median(row['candidate']['nsPerBlock'] for row in rows)
    for name in ('workspace-measure','view-measure','rebuilt-measure'):timing(name)
    native=reports['native'];assert native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert native['ownedUpdate']['kind']=='arm-public-checkpoint-shared-view-v9'
    assert native['ownedUpdate']['ownedUpdateSha256']=='8e74626661dec621b6bf207a1b52bd360d6d81b4a6e7483df6f3dc3be6ca64ab'
    for name in ('arm_snapshot_internal.h','arm_snapshot_cpu.c','arm_snapshot_controllers.c','arm_snapshot_state.c'):
        data=payload['source/engine/cpu/tcg/'+name];digest=hashlib.sha256(data).hexdigest()
        assert any(file.replace('\\','/').endswith('/engine/cpu/tcg/'+name) and value==digest for file,value in native['sourceHashes'].items())
    assert len(native['objectHashes'])==722 and native['providerSha256']==reports['acceptance']['providerSha256']
    assert native['configurationGeneratorsReplayed'] and native['decoderGeneratorsReplayed']
    assert reports['verification']['passed'] and reports['main']['productionMain']
    assert reports['ctest']['tests']==4 and reports['ctest']['mainArtifactsUnchanged']
    assert reports['profile-controls']['negativeControls']==reports['parent-controls']['negativeControls']==8
    assert len(reports['bundle-controls']['controls'])==16
    assert reports['acceptance']['ownedProfileVersion']==9 and reports['acceptance']['mainReceiptReused']
    assert reports['acceptance']['sourceUnits']==722 and not reports['acceptance']['globalSettingsChanged']
    for name in ('editor','relocated-editor'):
        report=reports[name];assert report['epochs']==28 and report['baselineHistoriesEqual'] and report['sdkPathRemoved']
        assert report['requestedRates']==['0','1','1.5','2','2.5','3','switch']
        assert report['providerSha256']==native['providerSha256']
    performance=reports['performance'];assert len(performance['performance'])==56 and performance['mmioEqual'] and performance['ramEqual']
    commands={row['name']:row for row in performance['commands']};streams=[];states=[]
    for variant in ('reference','candidate'):
        for backend in ('exclusive','service'):
            row=commands[f'trace-{variant}-{backend}'];assert not row['returncode']
            streams.append([line for line in log(row).splitlines() if line.startswith('irqMmio=')])
            states.append(json.loads(content(row['command'][-1])))
    assert len(streams[0])==20006 and all(stream==streams[0] for stream in streams)
    assert all(state==states[0] for state in states) and states[0]['ramBytes']==131072
    assert len(states[0]['warmRamHex'])==len(states[0]['endRamHex'])==262144
    for backend in ('exclusive','service'):
        ratios=[next(row['achievedFactor'] for row in performance['performance'] if row['pair']==pair and row['backendName']==backend and row['variant']=='candidate')/
                next(row['achievedFactor'] for row in performance['performance'] if row['pair']==pair and row['backendName']==backend and row['variant']=='reference') for pair in range(14)]
        assert performance['statistics'][backend]['medianPairedRatio']==statistics.median(ratios)
    assert not manifest['fullAuditComplete']
    return dict(passed=True,fullReplayProcesses=6*232,publicAbiProcesses=6*8,
        syntheticIrqComparisons=76800,malformedBufferComparisons=20700,nativeSourceUnits=722,
        throughputWindows=3*84,profileProcesses=3*12,editorEpochs=56,fullAuditComplete=False)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('directory',type=Path)
    print(json.dumps(verify(parser.parse_args().directory)))
