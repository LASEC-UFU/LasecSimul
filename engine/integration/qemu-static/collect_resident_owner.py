"""Publish text-only resident-owner lifecycle evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,subprocess,zipfile
from pathlib import Path
from test_service_api import ROOT,sha,save

def main():
    if not __debug__:raise SystemExit('Evidence verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('accepted','basic','soak','controls','f411','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--attempt',type=Path,action='append',default=[]);a=p.parse_args()
    reports={name:json.loads((folder/'report.json').read_text(encoding='utf-8')) for name,folder in
             [('accepted',a.accepted),('basic',a.basic),('soak',a.soak),('controls',a.controls),('f411',a.f411)]}
    assert all(report['passed'] for report in reports.values())
    assert reports['soak']['executions']==12000
    epoch=json.loads((a.accepted/'epoch.json').read_text(encoding='utf-8'))
    for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
    for group in ('external','protected'):
        for name,digest in epoch[group].items():assert sha(name)==digest,name
    for name,digest in json.loads((a.basic/'inputs.json').read_text(encoding='utf-8')).items():assert sha(name)==digest,name
    soak_inputs=json.loads((a.soak/'inputs.json').read_text(encoding='utf-8'))
    assert sha(Path(__file__).with_name('test_resident_owner_soak.py'))==soak_inputs['runnerSha256']
    for name,digest in json.loads((a.controls/'inputs.json').read_text(encoding='utf-8')).items():assert sha(name)==digest,name
    for file in ('inputs.json','core-objects.json'):
        for name,digest in json.loads((a.f411/file).read_text(encoding='utf-8')).items():assert sha(name)==digest,name
    for hz in (16000000,12000000):
        for factor in ('1','1.5','2','2.5','3','0'):
            text=(a.accepted/f'resident-{hz}-{factor}.log').read_text(encoding='utf-8')
            assert 'worker=stable identities=fresh localOrigin=zero' in text and 'terminalOwner=joined' in text
            assert 'quarantined' not in text and 'shutdown failed' not in text
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidence.zip';entries={}
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        def add(source,name):
            assert source.suffix in ('.json','.log','.txt','.py'),source
            data=source.read_bytes();assert b'\x00' not in data,source
            z.writestr(name,data);entries[name]=sha(source)
        for label,folder in [('accepted',a.accepted),('basic',a.basic),('soak',a.soak),('controls',a.controls),('f411',a.f411)]:
            for source in sorted(folder.rglob('*')):
                rel=source.relative_to(folder)
                if source.is_file() and rel.parts[0]!='build' and source.suffix in ('.json','.log','.txt','.py'):
                    add(source,label+'/'+rel.as_posix())
        for i,folder in enumerate(a.attempt):
            for source in sorted(folder.glob('*')):
                if source.is_file() and source.suffix in ('.json','.log','.txt','.py'):add(source,f'attempt-{i}/'+source.name)
        for name in ('test_resident_owner_scheduler.py','test_resident_owner_session.py','test_resident_owner_soak.py','test_resident_owner_controls.py','test_resident_owner_f411.py','collect_resident_owner.py'):
            add(Path(__file__).with_name(name),'tools/'+name)
    changes=subprocess.check_output(['git','diff','--name-only'],cwd=ROOT,text=True).splitlines()
    changes+=subprocess.check_output(['git','ls-files','--others','--exclude-standard'],cwd=ROOT,text=True).splitlines()
    published={name:sha(ROOT/name) for name in changes if name in epoch['sources']}
    published['engine/tests/core_resident_owner.cpp']=sha(ROOT/'engine/tests/core_resident_owner.cpp')
    # The cloned smoke runner retains its original baseline-only rollback
    # counter. Count both groups here, directly from the actual command matrix.
    group_commands=[r for r in reports['accepted']['commands'] if r['name'].startswith(('group-','resident-'))]
    rollback_bindings=2*len(group_commands)
    manifest=dict(passed=True,head=epoch['head'],providerSha256=reports['accepted']['providerSha256'],nativeRebuilt=False,
         coreFreshBuild=True,coreSmoke=reports['accepted'],residentRepetitions=reports['soak'],supplementalControls=reports['controls'],halRegression=reports['f411'],
         totalSmokeRollbackBindings=rollback_bindings,smokeRollbackCounterScope='coreSmoke.rollbackBindings counts baseline group cases only',
         schedulerCompilers=reports['basic']['results'],published=published,protected=epoch['protected'],
         accepted=str(a.accepted.resolve()),basic=str(a.basic.resolve()),soak=str(a.soak.resolve()),
         supersededAttempts=[str(path.resolve()) for path in a.attempt],entries=entries,evidenceSha256=sha(archive),
         binaries={path.name:sha(path) for path in (a.accepted/'build').glob('*.exe')})
    assert manifest['binaries']['checked_mcu_group_test.exe']==reports['soak']['binarySha256']
    save(a.output/'manifesto.json',manifest)
    print(json.dumps(dict(passed=True,evidenceSha256=manifest['evidenceSha256'],published=len(published))))
if __name__=='__main__':main()
