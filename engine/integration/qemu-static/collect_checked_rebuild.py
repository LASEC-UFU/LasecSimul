"""Verify and collect the R02 reconstruction epoch, without publishing vendor sources.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse, hashlib, json, re, subprocess, zipfile
from pathlib import Path

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def read(p):return json.loads(Path(p).read_text())

def main():
    if not __debug__:raise SystemExit('Evidence verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('packet-root','rebuild-root','failed-root','project','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    a=parser.parse_args();p=a.packet_root.resolve();b=a.rebuild_root.resolve();f=a.failed_root.resolve();repo=a.project.resolve()
    a.output.mkdir(parents=True,exist_ok=False);collected={}
    def add(src,name):
        src=Path(src);assert src.suffix in ('.json','.log','.txt','.py'),src
        assert name not in collected,name
        collected[name]=src.read_bytes()
    def verify(mapping,aliases=None):
        for name,digest in mapping.items():assert sha((aliases or {}).get(name,name))==digest,name
    first=read(b/'provider/report.json');moved=read(p/'relocated-build/report.json');recipe=read(p/'moved-source-packet/recipe.json')
    assert first['passed'] and moved['passed'] and first['sourceUnits']==moved['sourceUnits']==916
    assert not first['nativeObjectReuse'] and not moved['nativeObjectReuse']
    # The CLI guard was added AFTER the native epoch. Preserve exact epoch inputs.
    helper=repo/'engine/integration/qemu-static/rebuild_checked_provider.py'
    aliases={str(helper):p/'own-tool-snapshots/rebuild_checked_provider.py'}
    verify(first['sourceInputs'],aliases);verify(first['objectHashes'])
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):verify(moved[group])
    assert sha(moved['provider'])==moved['providerSha256']
    assert sha(first['provider'])==first['providerSha256']
    sdk=Path('C:/SourceCode/tools/msys64/ucrt64').resolve()
    assert all(Path(x).resolve().is_relative_to(sdk) for x in recipe['external'])
    assert not any(Path(x).suffix in ('.gch','.pch') for x in moved['dependencyHashes'])
    for name,entry in recipe['files'].items():assert sha(p/'moved-source-packet'/name)==entry['templateSha256']
    assert sha(p/'moved-source-packet/recipe.json')==moved['recipeSha256']
    assert sha(p/'moved-source-packet/replay.py')==recipe['replaySha256']
    lib_path=next(Path(x) for x in first['sourceInputs'] if Path(x).name=='arm-frequency-library.json');lib=read(lib_path)
    verify(lib['sourceBindings']);verify(lib['objectBindings']);assert sha(lib['dll'])==lib['dllSha256']
    protected=read(repo/'engine/integration/qemu-static/results/2026-12-22-arm-qom-properties-campaign.json')['preserved'];verify(protected)
    objdump=sdk/'bin/objdump.exe'
    def exports(path):
        r=subprocess.run([str(objdump),'-p',str(path)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True)
        names=r.stdout.split(b'[Ordinal/Name Pointer] Table',1)[1].split(b'The Function Table',1)[0]
        return re.findall(rb'^\s*\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9a-f]+\s+(\S+)',names,re.M)
    old=exports(lib['dll']);new=exports(moved['provider']);assert old==new and len(new)==199
    resource=next(row for row in first['commands'] if row['resource']);assert sha(resource['original'])==sha(resource['output'])
    relocated_resource=next(row for row in moved['commands'] if row['resource']);assert sha(resource['original'])==sha(relocated_resource['output'])
    lifecycle=0
    for compiler in ('gcc','msvc'):
        d=p/('validation-final-'+compiler);r=read(d/'report.json');assert r['passed'] and len(r['runs'])==6
        verify(r['inputs']);verify({str(d/name):digest for name,digest in r['logHashes'].items()})
        assert not r['sameProcessReusable'] and not r['sameProcessConcurrent'];lifecycle+=len(r['runs'])
        for file in d.iterdir():add(file,'lifecycle-'+compiler+'/'+file.name)
    core=read(p/'core-validation/report.json');assert core['passed'] and core['cases']==108 and len(core['runs'])==108
    assert core['providerSha256']==moved['providerSha256']
    for row in core['runs']:
        assert row['passed'] and row['returncode']==0
        assert sha(p/'core-validation'/row['log'])==row['logSha256']
    controls=read(p/'controls.json');assert controls['passed'] and len(controls['controls'])==2
    for row in controls['controls']:
        assert row['detected'] and row['returncode']!=0 and not row['nativeCompilationStarted']
        assert sha(p/row['log'])==row['logSha256']
    optimized=[]
    for script in ('rebuild_checked_provider.py','bundle_checked_provider.py'):
        r=subprocess.run(['python','-O',str(repo/'engine/integration/qemu-static'/script)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        assert r.returncode!=0 and b'without -O' in r.stdout
        collected['optimized/'+script+'.log']=r.stdout;optimized.append(script)
    assert b'without -O' in (p/'python-optimized-refused.log').read_bytes()
    # Own Core translation units and recursive quoted includes; not an OS trace.
    project=(p/'core-project/CMakeLists.txt').read_text();roots=[repo/'core/include',repo/'core/src',repo/'engine/cpu/include',repo/'engine/core/include',repo/'engine/chips/include']
    pending=[Path(x) for x in re.findall(r'"([^"]+\.(?:c|cpp))"',project)];sources={}
    while pending:
        path=pending.pop().resolve()
        if str(path) in sources:continue
        raw=path.read_bytes();relative=path.relative_to(repo).as_posix()
        committed=subprocess.run(['git','show','HEAD:'+relative],cwd=repo,stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True).stdout
        assert raw.replace(b'\r\n',b'\n')==committed.replace(b'\r\n',b'\n'),relative
        sources[str(path)]=sha(path)
        for name in re.findall(rb'^\s*#\s*include\s*"([^"]+)"',raw,re.M):
            name=name.decode();matches=[base/name for base in [path.parent,*roots] if (base/name).is_file()]
            assert matches,(path,name)
            pending.append(matches[0])
    artifact=read(p/'packet-artifact.json');assert sha(artifact['sourcePacket'])==artifact['sourcePacketSha256']
    with zipfile.ZipFile(artifact['sourcePacket']) as z:
        for name,entry in recipe['files'].items():assert hashlib.sha256(z.read(name)).hexdigest()==entry['templateSha256']
    used=[];map_text=(p/'relocated-build/provider.map').read_text(errors='replace')
    for i,members in enumerate(recipe['archives']):used.append(dict(built=len(members),observedLinked=len(set(re.findall(r'native-'+str(i)+r'\.a\(unit-(\d+)\.obj\)',map_text)))))
    for label,root in [('direct',b/'provider'),('relocated',p/'relocated-build')]:
        for name in ('report.json','prebuild.json'):add(root/name,label+'/'+name)
        for log in (root/'logs').glob('*.log'):add(log,label+'/logs/'+log.name)
    for directory in ('core-validation','own-tool-snapshots'):
        for file in (p/directory).iterdir():add(file,directory+'/'+file.name)
    for name in ('validation.json','controls.json','packet-artifact.json','core-build.json','core-build-0.log','core-build-1.log','replay-driver.log','changed-source-control.log','outside-source-control.log','python-optimized-refused.log','lifecycle-runner-original.py'):
        add(p/name,'diagnostics/'+name)
    add(p/'core-project/CMakeLists.txt','core-project/CMakeLists.txt')
    add(p/'moved-source-packet/recipe.json','packet/recipe.json')
    add(p/'moved-source-packet/replay.py','packet/replay.py')
    add(f/'provider/prebuild.json','failed/prebuild.json');add(f/'provider/original-driver.py','failed/original-driver.py')
    add(b/'driver.log','direct/driver.log')
    for name in ('clients.json','gcc-client.log','msvc-client.log'):add(b/name,'direct/'+name)
    for log in f.glob('*.log'):add(log,'failed/'+log.name)
    for name in ('rebuild_checked_provider.py','bundle_checked_provider.py','collect_checked_rebuild.py'):
        add(repo/'engine/integration/qemu-static'/name,'published-tools/'+name)
    add(repo/'engine/tests/run_checked_lifecycle.py','published-tools/run_checked_lifecycle.py')
    manifest=dict(passed=True,head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=repo,text=True).strip(),sourceUnits=916,packetFiles=len(recipe['files']),externalInputs=len(recipe['external']),compilerDependencies=len(moved['dependencyHashes']),nativeObjectReuse=False,referenceProviderSha256=lib['dllSha256'],providerSha256=moved['providerSha256'],exports=len(new),pixmanExports=sum(b'pixman' in x for x in new),resourceSha256=sha(resource['original']),protected=protected,coreQuotedSourceHashes=sources,coreCases=108,lifecycleObservations=lifecycle,negativeControls=2,optimizedRejected=optimized,archiveMembers=used,sourcePacket=artifact,epochInputAliases=aliases,scope='Source reconstruction and component validation only. Not bit-identical DLL, legal approval, full Core, new hardware, performance, reusable sessions or completion of R00-R10.')
    # Convert Path values without losing the original evidence bytes.
    manifest['epochInputAliases']={k:str(v) for k,v in aliases.items()}
    evidence=a.output/'evidence.zip'
    with zipfile.ZipFile(evidence,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in sorted(collected.items()):z.writestr(name,data)
    manifest['evidenceSha256']=sha(evidence);manifest['entries']={name:hashlib.sha256(data).hexdigest() for name,data in collected.items()}
    (a.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode())
    print(json.dumps({k:manifest[k] for k in ('passed','sourceUnits','packetFiles','externalInputs','compilerDependencies','exports','pixmanExports','coreCases','lifecycleObservations','archiveMembers','evidenceSha256')}))

if __name__=='__main__':main()
