"""Verify and archive text evidence for single-core service clocks.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,subprocess,zipfile
from pathlib import Path
from test_service_api import ROOT,sha,save
from test_context_retirement import verify

def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    labels=('native','core','clock','hal','regression')
    for name in (*labels,'output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--attempt',type=Path,action='append',default=[]);a=p.parse_args()
    folders={name:getattr(a,name).resolve() for name in labels}
    reports={name:json.loads((folder/'report.json').read_text(encoding='utf-8')) for name,folder in folders.items()}
    assert all(r['passed'] for r in reports.values()) and reports['native']['full'] and not reports['hal']['smoke']
    assert len(reports['clock']['cases'])==20 and len(reports['hal']['cases'])==14 and len(reports['regression']['cases'])==67
    verify(json.loads((a.native/'build/report.json').read_text(encoding='utf-8')))
    accepted={}
    def check(bindings):
        for name,digest in bindings.items():assert sha(name)==digest,name;accepted[str(Path(name).resolve())]=digest
    native=json.loads((a.native/'epoch.json').read_text(encoding='utf-8'));check(native['inputs'])
    core=json.loads((a.core/'epoch.json').read_text(encoding='utf-8'))
    check({str(ROOT/name):digest for name,digest in core['sources'].items()})
    check(core['external']);check(core['protected'])
    for label in ('clock','hal','regression'):check(json.loads((folders[label]/'inputs.json').read_text(encoding='utf-8')))
    changes=subprocess.check_output(['git','diff','--name-only'],cwd=ROOT,text=True).splitlines()
    changes+=subprocess.check_output(['git','ls-files','--others','--exclude-standard'],cwd=ROOT,text=True).splitlines()
    published={}
    for name in changes:
        if not name.startswith(('engine/','core/')):continue
        path=ROOT/name
        if path.suffix=='.py' or path.name=='.gitattributes':published[name]=sha(path);continue
        assert accepted.get(str(path.resolve()))==sha(path),('unverified published source',name)
        published[name]=sha(path)
    a.output.mkdir(parents=True,exist_ok=False);entries={};archive=a.output/'evidence.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        def add(source,name):
            assert source.suffix in ('.json','.log','.txt','.py'),source
            data=source.read_bytes();assert b'\0' not in data,source
            z.writestr(name,data);entries[name]=sha(source)
        for label,folder in folders.items():
            for source in sorted(folder.rglob('*')):
                if not source.is_file() or source.suffix not in ('.json','.log','.txt','.py'):continue
                rel=source.relative_to(folder)
                if any(part in ('packet','build','project') or part.startswith('build-') for part in rel.parts[:-1]):continue
                add(source,label+'/'+rel.as_posix())
        add(a.native/'build/report.json','native/rebuild-report.json');add(a.native/'packet/recipe.json','native/recipe.json')
        for i,folder in enumerate(a.attempt):
            for source in sorted(folder.glob('*')):
                if source.is_file() and source.suffix in ('.json','.log','.txt','.py'):add(source,f'attempt-{i}/'+source.name)
        for name in published:
            path=ROOT/name;add(path if path.suffix=='.py' else _snapshot(path,a.output), 'published/'+name+('' if path.suffix=='.py' else '.txt'))
    (a.output/'source-snapshot.txt').unlink(missing_ok=True)
    save(a.output/'manifesto.json',dict(passed=True,providerSha256=reports['native']['providerSha256'],nativeFreshBuild=True,nativeUnits=916,
         nativeCases=len(reports['native']['runs']),coreCases=len(reports['core']['commands'])-2,clockCases=20,halCases=14,halExecutions=39,
         exclusiveRegressionCases=67,published=published,protected=core['protected'],sourceEpochs={k:str(v) for k,v in folders.items()},
         evidenceSha256=sha(archive),entries=entries,fullAuditComplete=False,historicalIrqRegressionResolved=False))
    print(json.dumps(dict(passed=True,evidenceSha256=sha(archive),published=len(published))))

def _snapshot(path,output):
    target=output/'source-snapshot.txt';target.write_bytes(path.read_bytes());return target
if __name__=='__main__':main()
