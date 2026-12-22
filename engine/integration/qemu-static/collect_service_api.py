"""Verify the public service capability and real Core host integration epoch.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,subprocess,zipfile
from pathlib import Path
from test_service_api import NATIVE,HOST
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def read(p):return json.loads(Path(p).read_text())
def hashes(mapping):
    for path,digest in mapping.items():assert sha(path)==digest,path
def main():
    if not __debug__:raise SystemExit('Service verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('final','project','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--diagnostic',type=Path);a=parser.parse_args();root=a.final.resolve();repo=a.project.resolve();files={};a.output.mkdir(parents=True,exist_ok=False)
    def add(path,name):
        name=name.replace('\\','/')
        assert name not in files and Path(name).suffix in ('.json','.log','.txt','.py'),name
        files[name]=Path(path).read_bytes()
    report=read(root/'report.json');native=read(root/'build/report.json');epoch=read(root/'epoch.json')
    assert report['passed'] and report['full'] and not report['nativeObjectReuse'] and native['sourceUnits']==916
    assert report['epochSha256']==sha(root/'epoch.json');hashes(epoch['inputs']);hashes(report['hostExecutables'])
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):hashes(native[group])
    assert sha(report['provider'])==report['providerSha256']==native['providerSha256']
    assert len(report['runs'])==8
    for row in report['runs']:
        assert row['passed'] and row['returncode']==0 and sha(root/row['log'])==row['logSha256']
        text=(root/row['log']).read_text()
        if row['mode']=='abi':assert 'SERVICE_ABI size=64 version=1' in text and 'planCopied=1' in text
        else:
            assert 'CORE_SERVICE sessions=65 cores=2 reusable=1 mappingsReleased=1 busyClosePreserved=1 ownerRefused=1' in text
            fields=re.search(r'frontierYields=(\d+) callbackExceptions=(\d+) terminalClosed=1',text);assert fields
            assert (int(fields[1])>0)==(row['mode']=='frontier')
            assert int(fields[2])==(1 if row['mode']=='throw' else 0)
        add(root/row['log'],'final/'+row['log'])
    for name in NATIVE:assert sha(root/'build/source/project'/name)==sha(repo/name),name
    recipe=read(root/'packet/recipe.json')
    for name,value in recipe['files'].items():assert sha(root/'packet'/name)==value['templateSha256']
    assert sha(root/'packet/recipe.json')==native['recipeSha256']
    for compiler in ('gcc','msvc'):
        directory=root/('legacy-'+compiler);r=read(directory/'report.json');assert r['passed'] and len(r['runs'])==6 and not r['sameProcessConcurrent'] and not r['sameProcessReusable']
        hashes(r['inputs']);hashes({str(directory/name):digest for name,digest in r['logHashes'].items()})
        assert native['providerSha256'] in r['inputs'].values()
        for file in directory.iterdir():add(file,'legacy-'+compiler+'/'+file.name)
        directory=root/('engine-'+compiler);r=read(directory/'report.json');validation=read(directory/'ctest-validation.json')
        assert r['passed'] and validation['passed'] and validation['tests']==46
        for row in r['runs']:assert row['returncode']==0 and sha(directory/row['log'])==row['logSha256']
        assert len(re.findall(r'Test\s+#\d+:.*Passed',(directory/'step-2.log').read_text()))==46
        for file in directory.iterdir():
            if file.suffix in ('.json','.log'):add(file,'engine-'+compiler+'/'+file.name)
        for name in ('build.log','abi-build.log'):add(root/('host-'+compiler)/name,'hosts/'+compiler+'/'+name)
        add(root/(compiler+'-missing-capability.log'),'negative/'+compiler+'-missing-capability.log')
        assert b'capability is missing or incompatible' in (root/(compiler+'-missing-capability.log')).read_bytes()
    absent=read(root/'missing-capability.json');assert len(absent)==2 and all(x['passed'] and x['returncode']==1 for x in absent)
    add(root/'missing-capability.json','negative/missing-capability.json')
    single=root/'single-core-verified';one=read(single/'report.json');assert one['passed'] and one['coreCount']==1 and len(one['runs'])==2
    assert sha(one['originalSource'])==one['originalSourceSha256'] and sha(single/'abi-one.c')==one['sourceSha256']
    expected=Path(one['originalSource']).read_text().replace('cores[1].model="cortex-m4f";','cores[1].model="cortex-m4f";info.core_count=1;').replace('api->open(service,2,','api->open(service,1,')
    assert (single/'abi-one.c').read_text()==expected
    add(single/'abi-one.c','single-core/abi-one.c.txt');add(single/'report.json','single-core/report.json')
    for row in one['runs']:
        assert row['passed'] and row['returncode']==0 and sha(single/row['log'])==row['logSha256']
        assert sha(row['runCommand'][0])==row['exeSha256']
        add(single/row['log'],'single-core/'+row['log']);add(single/row['compiler']/'build.log','single-core/'+row['compiler']+'/build.log')
    core=root/'core-legacy';r=read(core/'report.json');assert r['passed'] and len(r['runs'])==108;hashes(read(core/'source-inputs.json'))
    for row in r['runs']:assert row['passed'] and row['returncode']==0 and sha(core/row['log'])==row['logSha256']
    for row in r['build']:assert row['returncode']==0 and sha(core/row['log'])==row['logSha256']
    for file in core.rglob('*'):
        if file.is_file() and file.suffix in ('.json','.log','.txt') and not file.is_relative_to(core/'build'):
            add(file,'core-legacy/'+file.relative_to(core).as_posix())
    reference=read(repo/'docs/auditoria/execucao/r02-source-rebuild/manifesto.json');hashes(reference['protected']);zip_path=repo/'docs/auditoria/execucao/r02-source-rebuild/evidence.zip';assert sha(zip_path)==reference['evidenceSha256']
    with zipfile.ZipFile(zip_path) as z:original=json.loads(z.read('direct/report.json'))
    path=next(Path(p) for p in original['sourceInputs'] if Path(p).name=='arm-frequency-library.json');assert sha(path)==original['sourceInputs'][str(path)];lib=read(path)
    assert sha(lib['dll'])==reference['referenceProviderSha256'];hashes(lib['objectBindings'])
    source_changes={path:dict(referenceSha256=digest,currentSha256=sha(path)) for path,digest in lib['sourceBindings'].items() if sha(path)!=digest}
    for path in source_changes:assert Path(path).resolve().is_relative_to(repo/'engine/cpu'),path
    for file in (root/'own-sources').rglob('*.txt'):add(file,'final/own-sources/'+file.relative_to(root/'own-sources').as_posix())
    for name in ('epoch.json','report.json','runs.json','host-build.json','build-driver.log'):add(root/name,'final/'+name)
    for name in ('report.json','prebuild.json'):add(root/'build'/name,'final/build/'+name)
    for file in (root/'build/logs').glob('*.log'):add(file,'final/build/logs/'+file.name)
    add(root/'packet/recipe.json','final/recipe.json')
    for i,row in enumerate(native['commands']):
        if any(Path(p).name in ('arm_core.c','arm_instance.c','arm_engine.c','arm_runtime.c','physmem-composed.c','tb-composed.c') for p in row['command']):
            assert b'warning:' not in (root/'build/logs'/('compile-%04d.log'%i)).read_bytes(),i
    if a.diagnostic:
        d=a.diagnostic;r=read(d/'report.json');plan=read(d/'diagnostic.json');e=read(d/'epoch.json')
        assert r['passed'] and not r['full'] and r['nativeObjectReuse'];hashes(plan['sourceDependencies']);hashes(plan['objectHashes']);assert sha(r['provider'])==r['providerSha256']
        for path,digest in e['inputs'].items():assert sha(d/'own-sources'/(Path(path).relative_to(repo).as_posix()+'.txt'))==digest,path
        for row in r['runs']:assert sha(d/row['log'])==row['logSha256']
        for file in d.iterdir():
            if file.suffix in ('.json','.log'):add(file,'diagnostic/'+file.name)
        for file in (d/'own-sources').rglob('*.txt'):add(file,'diagnostic/own-sources/'+file.relative_to(d/'own-sources').as_posix())
    published={}
    extra=['engine/CMakeLists.txt','engine/integration/qemu-static/test_service_api.py','engine/integration/qemu-static/collect_service_api.py']
    for name in sorted(set(NATIVE+HOST+extra)):
        file=repo/name;published[name]=sha(file);add(file,'published/'+name+('.txt' if file.suffix!='.py' else ''))
    for name in ('test_service_api.py','collect_service_api.py'):
        r=subprocess.run(['python','-O',str(repo/'engine/integration/qemu-static'/name)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        assert r.returncode!=0 and b'without -O' in r.stdout;files['optimized/'+name+'.log']=r.stdout
    archive=a.output/'evidence.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in sorted(files.items()):z.writestr(name,data)
    manifest=dict(passed=True,head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=repo,text=True).strip(),sourceUnits=916,nativeObjectReuse=False,providerSha256=native['providerSha256'],coreServiceRuns=6,coreSessionsPerRun=65,abiClients=2,singleCoreAbiClients=2,serviceAbiSize=64,legacyLifecycleObservations=12,legacyCoreCases=108,portableTests={'gcc':46,'msvc':46},missingCapabilityRefused=2,referenceProviderSha256=reference['referenceProviderSha256'],protected=reference['protected'],sourceChanges=source_changes,published=published,evidenceSha256=sha(archive),entries={name:hashlib.sha256(data).hexdigest() for name,data in files.items()},scope='Production optional service capability and real Core low-level host, GCC/MSVC clients. Experimental basic operations only; no Scheduler/circuit causality, timer/idle/clock/snapshot, full partial-native-failure recovery, new hardware or complete R01/R02/R10.')
    (a.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode());print(json.dumps({k:manifest[k] for k in ('passed','coreServiceRuns','abiClients','legacyCoreCases','portableTests','evidenceSha256')}))
if __name__=='__main__':main()
