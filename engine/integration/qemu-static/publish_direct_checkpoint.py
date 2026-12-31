"""Verify and archive direct checkpoint evidence without SDKs or binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
from zipfile import ZipFile,ZIP_DEFLATED
from run_checkpoint_cost import differences
from test_context_retirement import verify

ROOT=Path(__file__).resolve().parents[3]


def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def read(path):return json.loads(Path(path).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();root=args.experiment.resolve();payload={}
    def add(name,path):
        data=Path(path).read_bytes();data.decode('utf-8')
        assert b'\0' not in data and name not in payload,name
        payload[name]=data
    def checked(folder,groups=('artifacts',)):
        report=read(folder/'report.json');assert report['passed']
        for group in groups:
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        add(folder.name+'/report.json',folder/'report.json');return report
    def campaign(folder,timed):
        report=checked(folder)
        assert report['allRamRegistersClockCompared'] and not report['irqThroughputMeasured'] and not report['fullAuditComplete']
        assert report['functionalProcesses']==285 and report['timedWindows']==timed
        assert len(report['negativeControls'])==2 and all(row['detected'] for row in report['negativeControls'])
        for row in report['commands']:
            assert row['returncode']==row['expected'] and sha(row['log'])==row['sha256']
            add(folder.name+'/logs/'+Path(row['log']).name,row['log'])
        # Independently replay the equivalence assertions from saved states,
        # not merely the campaign's boolean success field.
        def state(name,marker):
            body=(folder/(name+'.log')).read_text(encoding='utf-8')
            return json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith(marker)))
        for hz in (12000000,16000000,168000000):
            expected=state('api-'+str(hz)+'-baseline','coreCheckpointState=')
            ram=(folder/('api-'+str(hz)+'-baseline.ram')).read_bytes()
            for provider in ('reference','fast','diagnostic'):
                for kind in ('abort','commit'):
                    name='api-'+str(hz)+'-'+provider+'-'+kind
                    assert state(name,'coreCheckpointState=')==expected and (folder/(name+'.ram')).read_bytes()==ram
            for kind in ('plain','it-true','it-false','sp','system','multi','mixed','wide','writable','alias'):
                prefix='prefix-'+str(hz)+'-'+kind
                expected=state(prefix+'-baseline','prefixState=');ram=(folder/(prefix+'-baseline.ram')).read_bytes()
                for provider in ('fast','diagnostic'):
                    name=prefix+'-'+provider
                    assert state(name,'prefixState=')==expected and (folder/(name+'.ram')).read_bytes()==ram
            for offset in (1024,1022):
                prefix='code-'+str(hz)+'-'+str(offset)
                expected=state(prefix+'-reference','codeCheckpointState=');ram=(folder/(prefix+'-reference.ram')).read_bytes()
                for provider in ('fast','diagnostic'):
                    name=prefix+'-'+provider
                    assert state(name,'codeCheckpointState=')==expected and (folder/(name+'.ram')).read_bytes()==ram
            baseline='loop-'+str(hz)+'-baseline';expected=read(folder/(baseline+'.json'));ram=(folder/(baseline+'.ram')).read_bytes()
            for provider in ('reference','fast','diagnostic'):
                for mode in ('batch','commit','prefix','replay','core'):
                    for quantum in (16,64):
                        name='loop-'+str(hz)+'-'+provider+'-'+mode+'-'+str(quantum)
                        assert not differences(expected,read(folder/(name+'.json')),ram,(folder/(name+'.ram')).read_bytes())
        # Runtime snapshots are text-encoded; binaries and compiler output
        # never enter the publication. Hash the original RAM before encoding.
        for file,digest in report['artifacts'].items():
            path=Path(file)
            if path.suffix=='.ram':
                assert sha(path)==digest
                payload[folder.name+'/ram/'+path.name+'.hex']=(path.read_bytes().hex()+'\n').encode()
            elif path.suffix=='.json':add(folder.name+'/state/'+path.name,path)
        for row in report['pairs']:
            states={key:read(row[key]['stateFile']) for key in ('reference','fast')}
            rams={key:Path(row[key]['ramFile']).read_bytes() for key in ('reference','fast')}
            assert not differences(states['reference'],states['fast'],rams['reference'],rams['fast'])
            for key in ('reference','fast'):
                value=row[key];state=states[key]
                assert value['wallNs']==state['wallNs'] and value['blocks']==state['blocks']
                assert value['nsPerBlock']==state['wallNs']/state['blocks']
                assert not state['profiled'] and state['affinityRestored'] and state['closed'] and not state['mmioCalls']
                assert state['units']==8192 and state['endCycles']-state['startCycles']==8192
            assert row['ratio']==row['reference']['wallNs']/row['fast']['wallNs']
        expected=[]
        for mode in ('commit','prefix','replay','core'):
            for quantum in (16,64,256):
                rows=[row for row in report['pairs'] if row['mode']==mode and row['quantum']==quantum]
                if rows:
                    assert len(rows)==7 and sorted(row['pair'] for row in rows)==list(range(7))
                    expected.append(dict(mode=mode,quantum=quantum,pairs=7,
                        medianRatio=statistics.median(row['ratio'] for row in rows),
                        medianCandidateNsPerBlock=statistics.median(row['fast']['nsPerBlock'] for row in rows)))
        assert report['summary']==expected
        return report
    measured=campaign(root/'campaign-v4',168)
    replay=campaign(root/'campaign-rebuilt-v1',0)
    integrated=read(root/'product-integration-v1.json');assert integrated['passed']
    for row in integrated['files']:
        assert sha(row['file'])==row['after']
        if 'testedSource' in row:assert sha(row['testedSource'])==row['testedSha256']==row['after']
        add('product/'+Path(row['file']).name,row['file'])
    add('product/integration.json',root/'product-integration-v1.json')
    for name in ('native-v3','bitmap-native-v1'):
        report=checked(root/name,('generated','artifacts'))
        assert report['metadata']['reference']==report['metadata']['fast']
        assert len(report['metadata']['fast']['exports'])==205
        for variant in report['providers']:
            verify(read(root/name/variant/'report.json'))
            add(name+'/'+variant+'/report.json',root/name/variant/'report.json')
    for name in ('main-integrated-v1','clients-integrated-v1'):
        checked(root/name,('inputs','protected','artifacts'))
    controls=checked(root/'profile-controls-v1',('inputs',))
    assert controls['negativeControls']==5 and controls['acceptedProfileUnchanged'] and not controls['compilerInvoked']
    full=root/'native rebuilt v10 with spaces';native=checked(full,())
    verify(native);assert native['sourceUnits']==722 and native['passed']
    execution=read(root/'native rebuilt v10 with spaces-bundle-execution.json')
    assert execution['passed'] and not execution['bundleChanged'] and execution['ownedSourceUpdates']==47
    assert execution['reportSha256']==sha(full/'report.json')
    add('full-rebuild/bundle-execution.json',root/'native rebuilt v10 with spaces-bundle-execution.json')
    acceptance=read(root/'rebuilt-acceptance-v1.json');assert acceptance['passed'] and acceptance['originalExportsPreserved']==205
    assert acceptance['checkpointPayloadsMatchProduct']==12 and acceptance['fullRebuiltUnits']==722
    assert acceptance['functionalReportSha256']==sha(root/'campaign-rebuilt-v1/report.json')
    add('full-rebuild/acceptance.json',root/'rebuilt-acceptance-v1.json')
    bundle=root/'direct-checkpoint-v10-bundle-v2';descriptor=read(bundle/'bundle.json')
    assert sha(bundle/'bundle.json')==(bundle/'bundle.sha256').read_text().strip()==execution['bundleManifestSha256']
    for file,digest in descriptor['files'].items():assert sha(bundle/file)==digest,file
    add('bundle/bundle.json',bundle/'bundle.json')
    add('bundle/bundle.sha256',bundle/'bundle.sha256')
    for file in (bundle/'update').rglob('*'):
        if file.is_file():add('bundle/update/'+file.relative_to(bundle/'update').as_posix(),file)
    # Include the exact builders shipped with this bundle, not upstream SDK.
    for file in (bundle/'tools').iterdir():
        if file.suffix=='.py':add('bundle/tools/'+file.name,file)
    add('bundle/rebuild.py',bundle/'rebuild.py')
    add('bundle/recipe.json',bundle/'packet/recipe.json')
    for name in ('build_current_checkpoint_clients.py','prepare_direct_checkpoint.py','prepare_selective_invalidation_control.py',
                 'test_direct_checkpoint.py','native_direct_checkpoint_update.py','test_native_direct_checkpoint_update.py',
                 'publish_direct_checkpoint.py','accept_rebuilt_direct_checkpoint.py','run_checkpoint_cost.py'):
        add('tools-current/'+name,Path(__file__).with_name(name))
    for name in ('core_checked_checkpoint_api.cpp','core_checked_checkpoint_prefix.cpp','core_checked_checkpoint_cost.cpp','core_checked_checkpoint_code.cpp'):
        add('clients/'+name,ROOT/'engine/tests'/name)
    for name in ('CheckedMemoryStorage.hpp','AcceptedAccess.hpp'):
        path=ROOT/'core/src'/('mcu' if name.startswith('Checked') else 'simulation')/name
        add('pending-core-inputs/'+name,path)
    evidence=dict(passed=True,isolatedSummary=measured['summary'],functionalProcesses=285,rebuiltFunctionalProcesses=replay['functionalProcesses'],
        timedWindows=168,runtimeNegativeControls=2,profileNegativeControls=5,fullRebuiltUnits=722,
        ownedSourceUpdates=47,originalExportsPreserved=205,checkpointPayloadsMatchProduct=12,
        ramCopyUnchanged=True,irqThroughputMeasured=False,target3xAchieved=False,fullAuditComplete=False,
        productionCheckpointSourcesIntegrated=True,largeGrantsEnabled=False,coreGraphIncludesPendingSharedMemory=True,
        fullSdkSourcesIncluded=False,distributionApproved=False,
        sourceProvenance='Root payloads equal measured generated sources; full v10 rebuilt separately and functionally replayed; historical receipts retain original tool hashes')
    payload['verification.json']=(json.dumps(evidence,indent=2)+'\n').encode()
    args.output.mkdir(parents=True,exist_ok=False);archive=args.output/'evidencias.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as stream:
        for name,data in sorted(payload.items()):stream.writestr(name,data)
    manifest=dict(**evidence,archive=archive.name,archiveSha256=sha(archive),
        entries={name:dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest()) for name,data in sorted(payload.items())})
    (args.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=manifest['archiveSha256'])))


if __name__=='__main__':main()
