"""Verify and collect the read-only service timeline source epoch.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,subprocess,zipfile
from pathlib import Path
from test_service_api import NATIVE,HOST

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def read(path):return json.loads(Path(path).read_text())
def hashes(mapping):
    for path,digest in mapping.items():assert sha(path)==digest,path

def main():
    if not __debug__:raise SystemExit('Service time verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('final','extra','project','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--control',type=Path,action='append',required=True)
    a=parser.parse_args();root=a.final.resolve();repo=a.project.resolve();a.output.mkdir(parents=True,exist_ok=False);files={}
    def add(path,name):
        name=name.replace('\\','/');assert name not in files and Path(name).suffix in ('.json','.log','.txt','.py'),name
        files[name]=Path(path).read_bytes()
    report=read(root/'report.json');native=read(root/'build/report.json');epoch=read(root/'epoch.json')
    assert report['passed'] and report['full'] and report['timeControl']=='none' and not report['nativeObjectReuse']
    assert native['sourceUnits']==916 and sha(root/'epoch.json')==report['epochSha256']
    hashes(epoch['inputs']);hashes(report['hostExecutables'])
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):hashes(native[group])
    assert sha(report['provider'])==report['providerSha256']==native['providerSha256']
    rows=report['runs'];assert len(rows)==16
    expected={(c,k,m) for c in ('gcc','msvc') for k in ('legacy','rational') for m in ('normal','frontier','throw','abi')}
    assert {(r['compiler'],r['clock'],r['mode']) for r in rows}==expected
    for row in rows:
        assert row['passed'] and row['returncode']==0 and sha(root/row['log'])==row['logSha256']
        text=(root/row['log']).read_text();rational=row['clock']=='rational'
        if row['mode']=='abi':assert 'SERVICE_ABI size=64 version=1' in text and 'TIME_ABI table=16 sample=120 rational='+str(int(rational)) in text
        else:
            assert 'CORE_SERVICE sessions=65 cores=2 reusable=1 mappingsReleased=1 busyClosePreserved=1 ownerRefused=1' in text
            assert 'SERVICE_TIME rational='+str(int(rational))+' samples='+str(258 if rational else 0)+' generationChecked=64 outputPreserved=1 ownerRefused=1 readOnly=1' in text
            fields=re.search(r'frontierYields=(\d+) callbackExceptions=(\d+) terminalClosed=1',text);assert fields
            assert (int(fields[1])>0)==(row['mode']=='frontier') and int(fields[2])==(1 if row['mode']=='throw' else 0)
        add(root/row['log'],'final/'+row['log'])
    for name in NATIVE:assert sha(root/'build/source/project'/name)==sha(repo/name),name
    recipe=read(root/'packet/recipe.json');assert sha(root/'packet/recipe.json')==native['recipeSha256']
    for name,value in recipe['files'].items():assert sha(root/'packet'/name)==value['templateSha256']
    controls={}
    for directory in a.control:
        r=read(directory/'report.json');name=r['timeControl'];assert name in ('global-as-own','generation-zero','error-output') and name not in controls
        assert not r['passed'] and not r['full'] and r['nativeObjectReuse'] and len(r['runs'])==8
        plan=read(directory/'diagnostic.json');hashes(plan['sourceDependencies']);hashes(plan['objectHashes']);hashes(r['hostExecutables'])
        hashes(read(directory/'epoch.json')['inputs'])
        anchor,replacement={
            'global-as-own':('sample.bias_ns=native.bias_ns;','sample.own=sample.global;sample.bias_ns=native.bias_ns;'),
            'generation-zero':('.generation=s->generations[index]','.generation=0'),
            'error-output':('if(!status)*out=sample;return status;','*out=sample;return status;'),
        }[name]
        original=(repo/'engine/cpu/tcg/arm_service.inc').read_text();assert original.count(anchor)==1
        assert (directory/'inputs/project/engine/cpu/tcg/arm_service.inc').read_text()==original.replace(anchor,replacement)
        assert sha(directory/'inputs/project/engine/cpu/tcg/arm_service.inc')==sha(directory/'own-sources'/('control-'+name+'.txt'))
        assert sha(r['provider'])==r['providerSha256']
        rejected=0
        for row in r['runs']:
            assert sha(directory/row['log'])==row['logSha256']
            if row['mode']!='abi':
                assert row['returncode']==1 and not row['passed']
                assert 'check failed:' in (directory/row['log']).read_text();rejected+=1
        assert rejected==6;controls[name]=dict(coreOracleRejections=rejected,reportSha256=sha(directory/'report.json'))
        for file in directory.rglob('*'):
            if file.is_file() and file.suffix in ('.json','.log','.txt') and not file.is_relative_to(directory/'inputs'):
                add(file,'controls/'+name+'/'+file.relative_to(directory).as_posix())
    assert set(controls)=={'global-as-own','generation-zero','error-output'}
    extra=a.extra.resolve();e=read(extra/'report.json');assert e['passed'] and e['providerSha256']==report['providerSha256']
    hashes(e['inputs']);hashes(e['executables']);assert sha(e['oldProvider'])==e['oldProviderSha256'] and sha(e['descriptor'])==e['descriptorSha256']
    assert {(r['label']) for r in e['runs']}=={'descriptor','build-gcc','build-msvc','fractional-gcc','fractional-msvc','old-time-absent-gcc','old-time-absent-msvc','legacy-gcc','legacy-msvc'}
    for row in e['runs']:assert row['passed'] and row['returncode']==0 and sha(extra/row['log'])==row['logSha256']
    for compiler in ('gcc','msvc'):
        text=(extra/('fractional-'+compiler+'.log')).read_text()
        assert 'period=250000/3 ownDistinctFromGlobal=1 phases=1,2 dormantPreserved=1 rebindGeneration=2 terminalClosed=1' in text
        lifecycle=read(extra/('legacy-'+compiler)/'report.json');assert lifecycle['passed'] and len(lifecycle['runs'])==6
        hashes(lifecycle['inputs']);hashes({str(extra/('legacy-'+compiler)/n):d for n,d in lifecycle['logHashes'].items()})
        assert report['providerSha256'] in lifecycle['inputs'].values()
    for file in extra.rglob('*'):
        if file.is_file() and file.suffix in ('.json','.log','.txt'):add(file,'extra/'+file.relative_to(extra).as_posix())
    previous=repo/'docs/auditoria/execucao/r01-public-service';baseline=read(previous/'manifesto.json')
    hashes(baseline['protected']);assert sha(previous/'evidence.zip')==baseline['evidenceSha256']
    for file in (root/'own-sources').rglob('*.txt'):add(file,'final/own-sources/'+file.relative_to(root/'own-sources').as_posix())
    for name in ('epoch.json','report.json','runs.json','host-build.json','build-driver.log'):add(root/name,'final/'+name)
    for name in ('report.json','prebuild.json'):add(root/'build'/name,'final/build/'+name)
    for file in (root/'build/logs').glob('*.log'):add(file,'final/build/logs/'+file.name)
    add(root/'packet/recipe.json','final/recipe.json')
    for compiler in ('gcc','msvc'):
        for name in ('build.log','abi-build.log'):add(root/('host-'+compiler)/name,'hosts/'+compiler+'/'+name)
    published={}
    additional=['engine/integration/qemu-static/test_service_api.py','engine/integration/qemu-static/collect_service_time.py','engine/integration/qemu-static/test_service_time_extra.py','engine/tests/cpu_service_time_client.c']
    for name in sorted(set(NATIVE+HOST+additional)):
        published[name]=sha(repo/name);add(repo/name,'published/'+name+('' if name.endswith('.py') else '.txt'))
    archive=a.output/'evidence.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in sorted(files.items()):z.writestr(name,data)
    manifest=dict(passed=True,head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=repo,text=True).strip(),sourceUnits=916,nativeObjectReuse=False,providerSha256=report['providerSha256'],coreRuns=12,coreSessions=780,abiRuns=4,rationalSamples=1548,fractionalClients=2,oldProviderCompatibility=2,legacyLifecycleObservations=12,negativeControls=controls,published=published,protected=baseline['protected'],previousEvidenceSha256=baseline['evidenceSha256'],evidenceSha256=sha(archive),entries={name:hashlib.sha256(data).hexdigest() for name,data in files.items()},scope='Read-only rational native service samples, exact four-cycle origin/rejoin oracle, binding generations and refusal preservation; legacy read refusal. No clock mutation, timer/idle/Scheduler/circuit/new hardware/performance acceptance or complete R01/R04.')
    (a.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode());print(json.dumps({k:manifest[k] for k in ('passed','sourceUnits','coreRuns','coreSessions','rationalSamples','evidenceSha256')}))
if __name__=='__main__':main()
