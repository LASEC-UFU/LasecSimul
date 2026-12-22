"""Publish text-only native idle planning, circuit causality and paired timings.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,subprocess,zipfile
from pathlib import Path
from test_service_api import ROOT,sha,save
from test_context_retirement import verify

def main():
    if not __debug__:raise SystemExit('Evidence verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    labels=('native','core','hal','query','inputs','systick','service','basic','smoke','pairs')
    for name in (*labels,'output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--attempt',type=Path,action='append',default=[]);a=p.parse_args()
    folders={name:getattr(a,name) for name in labels}
    reports={name:json.loads((folder/'report.json').read_text(encoding='utf-8')) for name,folder in folders.items()}
    assert all(report['passed'] for report in reports.values())
    assert reports['native']['full'] and reports['pairs']['measurements']==42 and reports['inputs']['negativeControls']==1
    verify(json.loads((a.native/'build/report.json').read_text(encoding='utf-8')))
    core_epoch=json.loads((a.core/'epoch.json').read_text(encoding='utf-8'))
    for name,digest in core_epoch['sources'].items():assert sha(ROOT/name)==digest,name
    for group in ('external','protected'):
        for name,digest in core_epoch[group].items():assert sha(name)==digest,name
    for name,digest in json.loads((a.native/'epoch.json').read_text(encoding='utf-8'))['inputs'].items():assert sha(name)==digest,name
    for label in ('hal','query','inputs','systick','smoke','pairs','basic'):
        for name,digest in json.loads((folders[label]/'inputs.json').read_text(encoding='utf-8')).items():assert sha(name)==digest,name
    service_epoch=json.loads((a.service/'epoch.json').read_text(encoding='utf-8'))
    for group in ('inputs','external'):
        for name,digest in service_epoch[group].items():assert sha(name)==digest,name
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidence.zip';entries={}
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        def add(source,name):
            assert source.suffix in ('.json','.log','.txt','.py'),source
            data=source.read_bytes();assert b'\x00' not in data,source
            z.writestr(name,data);entries[name]=sha(source)
        for label,folder in folders.items():
            for source in sorted(folder.rglob('*')):
                if not source.is_file() or source.suffix not in ('.json','.log','.txt','.py'):continue
                rel=source.relative_to(folder)
                if any(part=='packet' or part=='build' or part.startswith('build-') or part=='project' for part in rel.parts[:-1]):continue
                add(source,label+'/'+rel.as_posix())
        add(a.native/'build/report.json','native/rebuild-report.json')
        add(a.native/'packet/recipe.json','native/recipe.json')
        # Keep failed/corrected epochs separate. Never copy their vendor tree,
        # native recipe payload, objects, DLLs or guest binaries.
        for i,folder in enumerate(a.attempt):
            for source in sorted(folder.glob('*')):
                if source.is_file() and source.suffix in ('.json','.log','.txt','.py'):add(source,f'attempt-{i}/'+source.name)
            for directory in ('sources','own-sources'):
                if not (folder/directory).is_dir():continue
                for source in sorted((folder/directory).rglob('*.txt')):add(source,f'attempt-{i}/'+source.relative_to(folder).as_posix())
        for name in ('benchmark_checked_idle.py','test_idle_horizon_hal.py','test_idle_inputs.py','test_idle_query_client.py','test_native_idle_planning.py','collect_idle_planning.py'):
            add(Path(__file__).with_name(name),'tools/'+name)
    changes=subprocess.check_output(['git','diff','--name-only'],cwd=ROOT,text=True).splitlines()
    changes+=subprocess.check_output(['git','ls-files','--others','--exclude-standard'],cwd=ROOT,text=True).splitlines()
    published={name:sha(ROOT/name) for name in changes if name in core_epoch['sources']}
    native_epoch=json.loads((a.native/'epoch.json').read_text(encoding='utf-8'))
    for name in changes:
        absolute=str((ROOT/name).resolve())
        if absolute in native_epoch['inputs']:published[name]=sha(ROOT/name)
    for name in ('engine/tests/core_idle_inputs.cpp','engine/tests/core_idle_systick.cpp','engine/tests/cpu_idle_query_client.cpp',
                 'engine/tests/fixtures/st_idle_systick.S','engine/integration/qemu-static/benchmark_checked_idle.py',
                 'engine/integration/qemu-static/test_idle_horizon_hal.py','engine/integration/qemu-static/test_idle_inputs.py',
                 'engine/integration/qemu-static/test_idle_query_client.py','engine/integration/qemu-static/test_native_idle_planning.py'):
        published[name]=sha(ROOT/name)
    binaries={label:{str(path.relative_to(folder)):sha(path) for path in folder.rglob('*.exe')
              if 'packet' not in path.relative_to(folder).parts and 'source' not in path.relative_to(folder).parts and 'CMakeFiles' not in path.relative_to(folder).parts}
              for label,folder in folders.items()}
    manifest=dict(passed=True,providerSha256=reports['native']['providerSha256'],nativeFreshBuild=True,nativeUnits=916,binaries=binaries,
         coreFreshBuild=True,statistics=reports['pairs']['statistics'],diagnostics=reports['pairs']['diagnostics'],
         nativeCases=len(reports['native']['runs']),coreCases=len(reports['core']['commands'])-2,halCases=len(reports['hal']['cases']),
         queryCases=len(reports['query']['cases']),adaptiveInputCases=len(reports['inputs']['cases']),negativeInputControls=1,
         nativeSysTickCases=len(reports['systick']['cases']),serviceIdleCases=len(reports['service']['runs']),schedulerCompilers=reports['basic']['results'],
         sourceEpochs={label:str(folder.resolve()) for label,folder in folders.items()},published=published,protected=core_epoch['protected'],
         supersededAttempts=[str(folder.resolve()) for folder in a.attempt],historicalRegressionResolved=False,globalSpeedAcceptance=False,
         evidenceSha256=sha(archive),entries=entries)
    save(a.output/'manifesto.json',manifest);print(json.dumps(dict(passed=True,evidenceSha256=sha(archive),published=len(published))))
if __name__=='__main__':main()
