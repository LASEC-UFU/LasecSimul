"""Collect verified text evidence of terminal two-context group retirement.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,subprocess,zipfile
from pathlib import Path
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def read(p):return json.loads(Path(p).read_text())
def hashes(mapping):
    for path,digest in mapping.items():assert sha(path)==digest,path
def main():
    if not __debug__:raise SystemExit('Context verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('final','project','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--diagnostic',type=Path,action='append',default=[]);a=parser.parse_args();root=a.final.resolve();repo=a.project.resolve();own=repo/'engine/integration/qemu-static'
    a.output.mkdir(parents=True,exist_ok=False);files={}
    def add(path,name):
        assert name not in files,name
        assert Path(name).suffix in ('.json','.log','.txt','.py'),name
        files[name]=Path(path).read_bytes()
    report=read(root/'report.json');native=read(root/'build/report.json');epoch=read(root/'epoch.json')
    assert report['passed'] and report['full'] and not report['nativeObjectReuse'] and report['sourceUnits']==916
    assert native['passed'] and not native['nativeObjectReuse'] and native['sourceUnits']==916
    assert sha(root/'epoch.json')==report['epochSha256'];hashes(epoch['inputs']);hashes(epoch['ownInputs'])
    assert sha(epoch['baselineReport'])==epoch['baselineReportSha256'];assert sha(epoch['descriptor'])==epoch['descriptorSha256']
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):hashes(native[group])
    assert native['providerSha256']==report['providerSha256']==sha(report['provider'])
    for file,digest in epoch['inputs'].items():
        source=root/'build/source/project/engine/cpu/tcg'/Path(file).name
        assert sha(source)==digest,source
    recipe=read(root/'packet/recipe.json')
    for name,entry in recipe['files'].items():assert sha(root/'packet'/name)==entry['templateSha256']
    assert sha(root/'packet/recipe.json')==native['recipeSha256']
    assert len(report['cases'])==27;positive=0;negative=0;pinned=0
    for row in report['cases']:
        assert row['passed'] and row['returncode']==row['expected']
        raw=(root/row['log']).read_bytes();assert hashlib.sha256(raw).hexdigest()==row['logSha256']
        if row['control'] in (0,5):
            assert row['returncode']==0
            for marker in (b'RETIRE_CONTEXT cpu=0 phase=owner-closed receipts=1 backing=noaccess',b'RETIRE_PEER cpu=1 instructions=1 r0=19 cycles=5',b'RETIRE_RESULT contexts=2 handlesCleared=1 graphs=0 cpus=0 threadSplits=1 backingFreed=4 ownerExited=1 ioJoined=1 rcuJoined=1 tcgReleased=1 restart=unproven'):
                assert marker in raw,marker
            assert b'RCU callbacks drained and thread joined; pending=0' in raw
            positive+=1
            if row['control']==5:assert b'RETIRE_PIN blocked=1' in raw;pinned+=1
        else:negative+=1
        add(root/row['log'],'final/'+row['log'])
    assert (positive,negative,pinned)==(22,5,11)
    lifecycle=0
    for compiler in ('gcc','msvc'):
        d=root/('legacy-'+compiler);r=read(d/'report.json');assert r['passed'] and len(r['runs'])==6
        assert not r['sameProcessReusable'] and not r['sameProcessConcurrent'];hashes(r['inputs']);hashes({str(d/name):digest for name,digest in r['logHashes'].items()})
        assert native['providerSha256'] in r['inputs'].values();lifecycle+=6
        for file in d.iterdir():add(file,'legacy-'+compiler+'/'+file.name)
    reference=read(repo/'docs/auditoria/execucao/r02-source-rebuild/manifesto.json');hashes(reference['protected'])
    old_zip=repo/'docs/auditoria/execucao/r02-source-rebuild/evidence.zip';assert sha(old_zip)==reference['evidenceSha256']
    with zipfile.ZipFile(old_zip) as z:direct=json.loads(z.read('direct/report.json'))
    libpath=next(Path(x) for x in direct['sourceInputs'] if Path(x).name=='arm-frequency-library.json');assert sha(libpath)==direct['sourceInputs'][str(libpath)]
    lib=read(libpath);assert sha(lib['dll'])==reference['referenceProviderSha256'];hashes(lib['objectBindings']);hashes(lib['sourceBindings'])
    for name in ('epoch.json','report.json','cases.json','build-driver.log'):add(root/name,'final/'+name)
    for name in ('report.json','prebuild.json'):add(root/'build'/name,'final/build/'+name)
    add(root/'packet/recipe.json','final/recipe.json')
    for file in (root/'build/logs').glob('*.log'):add(file,'final/build/logs/'+file.name)
    for file in (root/'inputs').iterdir():add(file,'final/inputs/'+file.name+'.txt')
    for file in root.glob('*.txt'):add(file,'final/own-sources/'+file.name)
    for i in (1,9,10,29,30):assert not (root/'build/logs'/('compile-%04d.log'%i)).read_bytes(),i
    diagnostics=[]
    for index,d in enumerate(a.diagnostic):
        r=read(d/'report.json');e=read(d/'epoch.json');plan=read(d/'diagnostic.json');assert not r['full'] and r['nativeObjectReuse']
        assert sha(d/'epoch.json')==r['epochSha256'];hashes(plan['sourceDependencies']);hashes(plan['objectHashes']);hashes(e['inputs']);assert sha(r['provider'])==r['providerSha256']
        assert sha(e['baselineReport'])==e['baselineReportSha256']
        for path,digest in e['ownInputs'].items():assert sha(d/(Path(path).name+'.txt'))==digest,path
        for row in r['cases']:assert sha(d/row['log'])==row['logSha256']
        for file in d.iterdir():
            if file.suffix in ('.json','.log','.txt'):add(file,'diagnostic-%d/'%index+file.name)
        for file in (d/'inputs').iterdir():add(file,'diagnostic-%d/inputs/'%index+file.name+'.txt')
        diagnostics.append(dict(path=str(d),passed=r['passed'],reportSha256=sha(d/'report.json'),nativeObjectReuse=True))
    tools={}
    for name in ('test_context_retirement.py','arm-context-retire-api.h','arm-context-retire.inc','collect_context_retirement.py'):
        file=own/name;tools[str(file)]=sha(file);add(file,'published-tools/'+name+('.txt' if file.suffix in ('.h','.inc') else ''))
        if file.suffix=='.py':
            r=subprocess.run(['python','-O',str(file)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
            assert r.returncode!=0 and b'without -O' in r.stdout;files['optimized/'+name+'.log']=r.stdout
    evidence=a.output/'evidence.zip'
    with zipfile.ZipFile(evidence,'w',zipfile.ZIP_DEFLATED) as z:
        for name,raw in sorted(files.items()):z.writestr(name,raw)
    manifest=dict(passed=True,head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=repo,text=True).strip(),sourceUnits=916,nativeObjectReuse=False,providerSha256=report['providerSha256'],nativeReportSha256=sha(root/'build/report.json'),cases=27,positiveWorkers=positive,negativeWorkers=negative,externalPinWorkers=pinned,legacyLifecycleObservations=lifecycle,referenceProviderSha256=reference['referenceProviderSha256'],protected=reference['protected'],tools=tools,diagnostics=diagnostics,evidenceSha256=sha(evidence),entries={name:hashlib.sha256(raw).hexdigest() for name,raw in files.items()},scope='Private terminal two-context group disposal. Owner-side closure/AS/map reclamation while peer executes; whole objects released after permanent group exit. Not independent CPU destruction with a live owner, reusable service, restart, unload, full Core or hardware/timing/performance approval.')
    (a.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode());print(json.dumps({k:manifest[k] for k in ('passed','positiveWorkers','negativeWorkers','externalPinWorkers','legacyLifecycleObservations','evidenceSha256')}))
if __name__=='__main__':main()
