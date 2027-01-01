"""Verify accepted-state composition and preserve failed/superseded attempts.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import sha
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();read=lambda f:json.loads(Path(f).read_text())
    folders=dict(source='source-v4',native='native-v4',client='client-v4',verification='verification-v4',
        invalidationClient='invalidation-client-v3',invalidation='invalidation-v3',regression='regression-v2',campaign='campaign-v2',ablation='ablation-v1')
    paths={name:root/folder/'report.json' for name,folder in folders.items()};reports={name:read(file) for name,file in paths.items()}
    for name,report in reports.items():
        assert report['passed'],name
        for group in ('inputs','protected','artifacts','sourceFiles','generated'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report.get('commands',[]):
            assert row['returncode']==0,(name,row['name'])
            if 'sha256' in row:assert sha(row['log'])==row['sha256']
    for variant in ('fast','corrupt-pc','stale-revision'):verify(read(root/'native-v4'/variant/'report.json'))
    assert set(reports['native']['rebuiltUnitsPerVariant'].values())=={2}
    checks=reports['verification'];assert checks['functionalProcesses']==3 and checks['negativeControlProcesses']==2
    assert all(row['counts']['rejected']==0 for row in checks['functional'])
    assert all(row['detected'] and row['cleanShutdown'] and row['fallbackToOriginalApi'] for row in checks['negativeControls'])
    recovery={}
    for mode,cycles in (('zero',0),('positive',1)):
        body=(root/'verification-v4'/('fast-'+mode+'.log')).read_text()
        rows=[json.loads(line.split('=',1)[1]) for line in body.splitlines() if line.startswith('managedRecovery=')]
        assert len(rows)==1 and rows[0]['cycles']==cycles;recovery[mode]=rows[0]
    invalidation=reports['invalidation'];assert invalidation['completeStateAndMmioEqual'] and invalidation['producerThreadExit']
    assert len(invalidation['negativeControls'])==1 and invalidation['negativeControls'][0]['detected']
    regression=reports['regression'];assert regression['functionalProcesses']==48
    for row in regression['functional']:
        left,right=row['baseline'],row['candidate'];assert left['state']==right['state']
        assert read(left['stateFile'])==read(right['stateFile']) and Path(left['ramFile']).read_bytes()==Path(right['ramFile']).read_bytes()
    for name,count in (('campaign',28),('ablation',12)):
        report=reports[name];assert len(report['measurements'])==count
        for row in report['functional']:
            assert read(row['reference']['command'][-1])==read(row['candidate']['command'][-1])
    initial=read(root/'campaign-v1/report.json');assert initial['passed'] and len(initial['measurements'])==28
    failed=read(root/'verification-v2/commands.json');bad=next(row for row in failed if row['name']=='stale-revision-none')
    assert bad['returncode']==0xC0000409 and sha(bad['log'])==bad['sha256']
    failedProbe=read(root/'invalidation-v1/commands.json');assert len(failedProbe)==1 and failedProbe[0]['returncode']==1
    assert 'checked idle catch-up refused: -11' in Path(failedProbe[0]['log']).read_text()
    evidence=dict(passed=True,privateExperiment=True,productionPromotion=False,fullAuditComplete=False,
        nativeUnitsRebuiltPerVariant=2,nativeUnitsReusedPerVariant=720,privateExtraOrdinal=208,originalExportsPreserved=True,
        sessionUnitsRebuilt=1,componentUnitsRebuilt=2,otherPrivateClientUnitsReused=2,publicCoreSourcesChanged=False,
        cachedObservationsVerified=True,fullExclusiveCpuSnapshotsCompared=True,serviceFullSnapshotSupported=False,
        lateRecovery=recovery,negativeControls=3,liveV1RegressionProcesses=48,
        terminalObservationInvalidationOnly=True,standaloneExitAndResumeCertified=False,earlierExitResumeRefusalPreserved=True,
        selectedStatistics=reports['campaign']['statistics'],ablationStatistics=reports['ablation']['statistics'],
        initialStatistics=initial['statistics'],measurementWindows=68,target3xAchieved=False,
        generalObserverLease=False,multicoreCertified=False)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def blob(z,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    def add(z,name,file):blob(z,name,Path(file).read_bytes())
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for name,file in paths.items():
            report=reports[name];add(z,name+'/report.json',file)
            for row in report.get('commands',[]):add(z,name+'/logs/'+Path(row['log']).name,row['log'])
            for file in report.get('artifacts',{}):
                path=Path(file)
                if path.suffix in ('.cpp','.h','.hpp','.inc','.json'):add(z,name+'/artifacts/'+path.name,path)
        for variant in ('fast','corrupt-pc','stale-revision'):
            add(z,'native/'+variant+'/report.json',root/'native-v4'/variant/'report.json')
            for file in (root/'source-v4'/variant).iterdir():
                if file.suffix in ('.c','.h','.inc'):add(z,'source/'+variant+'/'+file.name,file)
        for name in ('parent-native.json','plan.json'):add(z,'source/'+name,root/'source-v4'/name)
        for name in ('campaign-v2','ablation-v1','invalidation-v3'):
            for file in (root/name).glob('*-state.json'):add(z,name+'/states/'+file.name,file)
        for file in (root/'regression-v2').glob('*.ram'):blob(z,'regression/binary-hex/'+file.name+'.hex',(file.read_bytes().hex()+'\n').encode())
        for name in ('live_accepted_state.h','live_accepted_engine.inc','live_accepted_instance.inc','prepare_live_accepted_state.py',
                     'accepted_state_session.inc','build_live_accepted_state.py','test_live_accepted_state.py',
                     'accepted_invalidation_probe.inc','build_accepted_invalidation.py','test_accepted_invalidation.py','publish_live_accepted_state.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        # Historical iterations retain their own reported identities. They do
        # not assert that superseded tool hashes match today's working tree.
        for name in ('campaign-v1','verification-v1','verification-v2','verification-v3','functional-v1','invalidation-v1','invalidation-v2'):
            for file in (root/name).iterdir():
                if file.suffix in ('.json','.log'):add(z,'earlier/'+name+'/'+file.name,file)
        for name in ('source-v2','source-v3'):
            for file in (root/name/'fast').iterdir():
                if file.name in ('live_accepted_state.h','live_accepted_engine.inc','live_accepted_instance.inc'):add(z,'earlier/'+name+'/'+file.name,file)
        for name in ('client-v2','client-v3','invalidation-client-v1'):
            for file in (root/name).iterdir():
                if file.suffix in ('.cpp','.inc','.h','.json','.log'):add(z,'earlier/'+name+'/'+file.name,file)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive),selectedStatistics=evidence['selectedStatistics'])))


if __name__=='__main__':main()
