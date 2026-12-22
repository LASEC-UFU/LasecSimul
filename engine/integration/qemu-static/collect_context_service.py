"""Audit the private two-context experiment and collect text-only evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,subprocess,zipfile
from pathlib import Path
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def read(p):return json.loads(Path(p).read_text())
def main():
    if not __debug__:raise SystemExit('Context verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('final','initial','output','project'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--diagnostic',type=Path,action='append',default=[]);a=parser.parse_args();root=a.final.resolve();repo=a.project.resolve()
    a.output.mkdir(parents=True,exist_ok=False);files={}
    def add(path,name):
        assert name not in files,name
        assert Path(name).suffix in ('.json','.log','.py','.txt'),name
        files[name]=Path(path).read_bytes()
    def hashes(mapping):
        for path,digest in mapping.items():assert sha(path)==digest,path
    def native(path):
        report=read(path/'report.json');assert report['passed'] and report['sourceUnits']==916 and not report['nativeObjectReuse']
        for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):hashes(report[group])
        assert sha(report['provider'])==report['providerSha256']
        return report
    final=read(root/'report.json');assert final['passed'] and final['teardownProven'] is False and final['serviceRetained']
    n=native(root/'build');assert final['providerSha256']==n['providerSha256'] and final['nativeReportSha256']==sha(root/'build/report.json')
    experiment=read(root/'experiment.json');assert final['experimentSha256']==sha(root/'experiment.json');hashes(experiment['inputs'])
    probe=repo/'engine/integration/qemu-static/arm-context-probe.inc'
    compiled_probe=next(Path(x) for x in n['sourceHashes'] if Path(x).name==probe.name)
    assert sha(compiled_probe)==sha(probe)
    assert len(final['cases'])==4
    for row in final['cases']:
        assert row['passed'] and row['returncode']==row['expected']
        assert sha(root/row['log'])==row['logSha256']
        add(root/row['log'],'final/'+row['log'])
    positive=(root/'control-0.log').read_bytes()
    for marker in (b'instructions=8 r0=8,18 ram=8,18 mmio=1,1 ownCycles=4,4',b'CONTEXT_FOREIGN select=-1 read=-1 outputPreserved=1',b'CONTEXT_CLOSE status=-95 phase=closing peerInstructions=1 peerR0=19 peerCycles=5'):
        assert marker in positive,marker
    lifecycle=0
    for compiler in ('gcc','msvc'):
        d=root/('legacy-'+compiler);r=read(d/'report.json');assert r['passed'] and len(r['runs'])==6
        assert not r['sameProcessReusable'] and not r['sameProcessConcurrent']
        hashes(r['inputs']);hashes({str(d/name):digest for name,digest in r['logHashes'].items()});lifecycle+=6
        assert n['providerSha256'] in r['inputs'].values()
        for file in d.iterdir():add(file,'legacy-'+compiler+'/'+file.name)
    original=repo/'docs/auditoria/execucao/r02-source-rebuild/manifesto.json';reference=read(original)
    hashes(reference['protected'])
    # The accepted provider identity is an independent input, not this private DLL.
    reference_zip=original.parent/'evidence.zip';assert sha(reference_zip)==reference['evidenceSha256']
    with zipfile.ZipFile(reference_zip) as z:direct=json.loads(z.read('direct/report.json'))
    lib=next(Path(x) for x in direct['sourceInputs'] if Path(x).name=='arm-frequency-library.json')
    assert sha(lib)==direct['sourceInputs'][str(lib)]
    lib=read(lib)
    assert sha(lib['dll'])==reference['referenceProviderSha256'];hashes(lib['objectBindings'])
    for name,entry in read(root/'packet/recipe.json')['files'].items():assert sha(root/'packet'/name)==entry['templateSha256']
    for label,epoch in [('final',root),('initial',a.initial.resolve())]:
        for name in ('experiment.json','cases.json','build-driver.log'):add(epoch/name,label+'/'+name)
        for name in ('report.json','prebuild.json'):add(epoch/'build'/name,label+'/build/'+name)
        for file in (epoch/'own-sources').iterdir():add(file,label+'/own-sources/'+file.name)
        for file in (epoch/'build/logs').glob('*.log'):add(file,label+'/build/logs/'+file.name)
        add(epoch/'packet/recipe.json',label+'/recipe.json')
    add(root/'report.json','final/report.json')
    first=read(a.initial/'cases.json');assert len(first)==1 and not first[0]['passed'] and first[0]['returncode']==34
    initial_aliases={}
    for path,digest in read(a.initial/'experiment.json')['inputs'].items():
        snapshot=a.initial/'own-sources'/(Path(path).name+'.txt')
        actual=snapshot if snapshot.is_file() else Path(path)
        assert sha(actual)==digest,path
        if snapshot.is_file():initial_aliases[path]=str(snapshot)
    assert not (a.initial/'report.json').exists();native(a.initial/'build')
    assert sha(a.initial/first[0]['log'])==first[0]['logSha256'];add(a.initial/first[0]['log'],'initial/control-0.log')
    diagnostics=[]
    for i,d in enumerate(a.diagnostic):
        r=read(d/'report.json');assert r['diagnostic'] and r['nativeObjectReuse']
        assert sha(r['baselineReport'])==r['baselineReportSha256'];hashes(r['sourceDependencies'])
        assert sha(r['provider'])==r['providerSha256']
        assert sha(d/'runtime.obj')==r['objectSha256']
        for row in r['cases']:assert sha(d/row['log'])==row['logSha256']
        for file in d.iterdir():
            if file.suffix in ('.json','.log','.txt','.inc','.c'):
                add(file,'diagnostic-%d/'%i+file.name+('.txt' if file.suffix in ('.c','.inc') else ''))
        diagnostics.append(dict(path=str(d),passed=r['passed'],reportSha256=sha(d/'report.json'),nativeObjectReuse=True))
    tools={}
    for name in ('arm-context-probe.inc','test_context_service.py','iterate_context_service.py','collect_context_service.py'):
        file=repo/'engine/integration/qemu-static'/name;tools[str(file)]=sha(file);add(file,'published-tools/'+name+('.txt' if file.suffix=='.inc' else ''))
        if file.suffix=='.py':
            r=subprocess.run(['python','-O',str(file)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
            assert r.returncode!=0 and b'without -O' in r.stdout;files['optimized/'+name+'.log']=r.stdout
    evidence=a.output/'evidence.zip'
    with zipfile.ZipFile(evidence,'w',zipfile.ZIP_DEFLATED) as z:
        for name,raw in sorted(files.items()):z.writestr(name,raw)
    result=dict(passed=True,head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=repo,text=True).strip(),sourceUnits=n['sourceUnits'],nativeObjectReuse=False,providerSha256=n['providerSha256'],nativeReportSha256=sha(root/'build/report.json'),positiveCpusSameProcess=2,initialInstructions=8,peerAfterRefusedCloseInstructions=1,negativeControls=3,foreignThreadRefused=True,teardownProven=False,serviceRetained=True,legacyLifecycleObservations=lifecycle,referenceProviderSha256=reference['referenceProviderSha256'],protected=reference['protected'],tools=tools,initialEpochAliases=initial_aliases,diagnostics=diagnostics,evidenceSha256=sha(evidence),entries={name:hashlib.sha256(raw).hexdigest() for name,raw in files.items()},scope='Private two-context execution/ownership proof. Close refused, resources retained until worker _exit. No reusable sessions, unload, full Core, timing/hardware/performance or completion of R01.')
    (a.output/'manifesto.json').write_bytes((json.dumps(result,indent=2)+'\n').encode());print(json.dumps({k:result[k] for k in ('passed','positiveCpusSameProcess','negativeControls','legacyLifecycleObservations','teardownProven','evidenceSha256')}))
if __name__=='__main__':main()
