"""Audit source-bound evidence for the internal reusable ARM session boundary.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,subprocess,zipfile
from pathlib import Path
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def read(p):return json.loads(Path(p).read_text())
def hashes(mapping):
    for path,digest in mapping.items():assert sha(path)==digest,path
def main():
    if not __debug__:raise SystemExit('Session verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('final','project','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--diagnostic',type=Path,action='append',default=[]);parser.add_argument('--failed-full',type=Path);a=parser.parse_args();root=a.final.resolve();repo=a.project.resolve();own=repo/'engine/integration/qemu-static'
    a.output.mkdir(parents=True,exist_ok=False);files={}
    def add(path,name):
        assert name not in files and Path(name).suffix in ('.json','.log','.py','.txt'),name
        files[name]=Path(path).read_bytes()
    report=read(root/'report.json');native=read(root/'build/report.json');session=read(root/'session-driver.json');epoch=read(root/'epoch.json')
    assert report['passed'] and report['full'] and not report['nativeObjectReuse'] and native['sourceUnits']==916 and report['rounds']==64
    assert sha(root/'session-driver.json')==report['sessionDriverSha256'];hashes(session['inputs']);hashes(epoch['inputs']);hashes(epoch['ownInputs'])
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):hashes(native[group])
    assert sha(report['provider'])==report['providerSha256']==native['providerSha256']
    candidate=root/'build/source/project/engine/cpu/tcg'
    raw=(candidate/'arm_instance.c').read_bytes()
    prototype=b'void lq_session_probe_admitted(void);\n';hook=b'    lq_session_probe_admitted();\n';suffix=b'\n#include "arm-context-retire-api.h"\nbool lq_context_group_maps_ready'
    assert raw.startswith(prototype) and raw.count(hook)==1 and raw.count(suffix)==1
    stripped=raw[len(prototype):].replace(hook,b'').split(suffix)[0]
    assert stripped==(repo/'engine/cpu/tcg/arm_instance.c').read_bytes()
    for name in ('arm_instance.h','arm_session.h'):assert sha(candidate/name)==sha(repo/'engine/cpu/tcg'/name)
    recipe=read(root/'packet/recipe.json')
    for name,entry in recipe['files'].items():assert sha(root/'packet'/name)==entry['templateSha256']
    assert sha(root/'packet/recipe.json')==native['recipeSha256']
    assert len(report['cases'])==6;positive=0
    for row in report['cases']:
        assert row['passed'] and row['returncode']==row['expected']
        raw=(root/row['log']).read_bytes();assert hashlib.sha256(raw).hexdigest()==row['logSha256']
        if row['control']!=2:
            assert row['returncode']==0
            assert b'SESSION_POOL rounds=64 sessions=65 physicalCpus=2 sameService=1 peerUpdates=64 oldHandlesRefused=1 retiredBackingNoaccess=1 terminalPending=1' in raw
            assert b'RETIRE_RESULT contexts=2 handlesCleared=1 graphs=0 cpus=0 threadSplits=1 backingFreed=4 ownerExited=1 ioJoined=1 rcuJoined=1 tcgReleased=1 restart=unproven' in raw
            assert b'RCU callbacks drained and thread joined; pending=0' in raw;positive+=1
        if row['control']==1:assert b'SESSION_PIN close=EAGAIN earlyReopen=EBUSY outputPreserved=1' in raw
        if row['control']==3:assert b'SESSION_ADMISSION close=EAGAIN foreignOwner=EPERM lateRequest=refused' in raw
        if row['control']==5:assert b'SESSION_PREFLIGHT close=EBUSY sessionUsable=1 admissionOpen=1 holdReleased=1' in raw
        if row['control']==2:assert b'reason=callback epoch' in raw
        if row['control'] in (0,1,3,5):assert b'SESSION_SCHEDULER peerInstructions=256 frontierReschedules=0' in raw
        if row['control']==4:
            assert b'SESSION_TRACE' in raw and b'granted=0 slots=0 capture=0' in raw
            counts=re.search(rb'SESSION_SCHEDULER peerInstructions=(\d+) frontierReschedules=(\d+)',raw)
            assert counts and int(counts[2])>0 and int(counts[1])==64+8*int(counts[2])
            for line in raw.splitlines():
                if line.startswith(b'SESSION_TRACE'):
                    sample=re.search(rb'ownNs=([\d.]+) globalNs=([\d.]+)',line)
                    assert sample and 9937<=float(sample[1])-float(sample[2])<=10001 and b'deadlineNs=-1' in line
        add(root/row['log'],'final/'+row['log'])
    assert positive==5;lifecycle=0
    for compiler in ('gcc','msvc'):
        d=root/('legacy-'+compiler);r=read(d/'report.json');assert r['passed'] and len(r['runs'])==6 and not r['sameProcessReusable'] and not r['sameProcessConcurrent']
        hashes(r['inputs']);hashes({str(d/name):digest for name,digest in r['logHashes'].items()});assert native['providerSha256'] in r['inputs'].values();lifecycle+=6
        for file in d.iterdir():add(file,'legacy-'+compiler+'/'+file.name)
    reference=read(repo/'docs/auditoria/execucao/r02-source-rebuild/manifesto.json');hashes(reference['protected']);old_zip=repo/'docs/auditoria/execucao/r02-source-rebuild/evidence.zip';assert sha(old_zip)==reference['evidenceSha256']
    with zipfile.ZipFile(old_zip) as z:direct=json.loads(z.read('direct/report.json'))
    libpath=next(Path(x) for x in direct['sourceInputs'] if Path(x).name=='arm-frequency-library.json');assert sha(libpath)==direct['sourceInputs'][str(libpath)];lib=read(libpath)
    assert sha(lib['dll'])==reference['referenceProviderSha256'];hashes(lib['objectBindings'])
    changed={path:dict(acceptedSha256=digest,currentSha256=sha(path)) for path,digest in lib['sourceBindings'].items() if sha(path)!=digest}
    assert set(Path(p).name for p in changed)=={'arm_instance.c','arm_instance.h'},changed
    for name in ('report.json','epoch.json','cases.json','session-driver.json','build-driver.log'):add(root/name,'final/'+name)
    for name in ('report.json','prebuild.json'):add(root/'build'/name,'final/build/'+name)
    for file in (root/'build/logs').glob('*.log'):add(file,'final/build/logs/'+file.name)
    for file in (root/'session-sources').iterdir():add(file,'final/session-sources/'+file.name)
    for file in (root/'inputs').iterdir():add(file,'final/inputs/'+file.name+'.txt')
    for file in root.glob('*.txt'):add(file,'final/own-sources/'+file.name)
    add(root/'packet/recipe.json','final/recipe.json')
    for i in (1,9,10,29,30):assert not (root/'build/logs'/('compile-%04d.log'%i)).read_bytes(),i
    diagnostics=[]
    if a.failed_full:
        d=a.failed_full;r=read(d/'report.json');failed=read(d/'build/report.json')
        assert not r['passed'] and r['full'] and failed['passed'] and not failed['nativeObjectReuse']
        for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):hashes(failed[group])
        assert sha(r['provider'])==r['providerSha256']
        for row in r['cases']:assert sha(d/row['log'])==row['logSha256']
        for file in d.iterdir():
            if file.suffix in ('.json','.log','.txt'):add(file,'failed-full/'+file.name)
        for name in ('report.json','prebuild.json'):add(d/'build'/name,'failed-full/build/'+name)
        for file in (d/'build/logs').glob('*.log'):add(file,'failed-full/build/logs/'+file.name)
        for directory in ('inputs','session-sources'):
            for file in (d/directory).iterdir():add(file,'failed-full/'+directory+'/'+file.name+('.txt' if file.suffix!='.txt' else ''))
    for index,d in enumerate(a.diagnostic):
        r=read(d/'report.json');e=read(d/'epoch.json');plan=read(d/'diagnostic.json');extra=read(d/'session-driver.json')
        assert not r['full'] and r['nativeObjectReuse'];hashes(e['inputs']);hashes(plan['sourceDependencies']);hashes(plan['objectHashes']);assert sha(r['provider'])==r['providerSha256']
        for path,digest in extra['inputs'].items():assert sha(d/'session-sources'/(Path(path).name+'.txt'))==digest,path
        for row in r['cases']:assert sha(d/row['log'])==row['logSha256']
        for file in d.iterdir():
            if file.suffix in ('.json','.log','.txt'):add(file,'diagnostic-%d/'%index+file.name)
        for directory in ('inputs','session-sources'):
            for file in (d/directory).iterdir():add(file,'diagnostic-%d/'%index+directory+'/'+file.name+('.txt' if file.suffix!='.txt' else ''))
        diagnostics.append(dict(path=str(d),passed=r['passed'],reportSha256=sha(d/'report.json'),nativeObjectReuse=True))
    published={}
    sources=[own/'test_session_pool.py',own/'arm-session-pool-probe.inc',own/'collect_session_pool.py',repo/'engine/cpu/tcg/arm_instance.c',repo/'engine/cpu/tcg/arm_instance.h',repo/'engine/cpu/tcg/arm_session.h']
    for file in sources:
        published[str(file)]=sha(file);add(file,'published-tools/'+file.name+('.txt' if file.suffix in ('.inc','.h','.c') else ''))
        if file.suffix=='.py':
            r=subprocess.run(['python','-O',str(file)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT);assert r.returncode!=0 and b'without -O' in r.stdout;files['optimized/'+file.name+'.log']=r.stdout
    evidence=a.output/'evidence.zip'
    with zipfile.ZipFile(evidence,'w',zipfile.ZIP_DEFLATED) as z:
        for name,raw in sorted(files.items()):z.writestr(name,raw)
    manifest=dict(passed=True,head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=repo,text=True).strip(),sourceUnits=916,nativeObjectReuse=False,providerSha256=native['providerSha256'],positiveWorkers=5,negativeWorkers=1,sessionsPerPositiveWorker=65,sequentialRebindingsPerWorker=64,legacyLifecycleObservations=lifecycle,referenceProviderSha256=reference['referenceProviderSha256'],protected=reference['protected'],acceptedSourceChanges=changed,publishedSources=published,diagnostics=diagnostics,evidenceSha256=sha(evidence),entries={name:hashlib.sha256(raw).hexdigest() for name,raw in files.items()},scope='Internal reusable session boundary on two persistent M4 cores; controlled admitted request and mapping pin, recoverable close preflight, old-handle refusal, explicit native-frontier rescheduling and terminal group cleanup. Public provider/Core integration, general time causality, complete hardware corpus, service restart/unload and R01/R10 completion remain pending.')
    (a.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode());print(json.dumps({k:manifest[k] for k in ('passed','positiveWorkers','negativeWorkers','sessionsPerPositiveWorker','legacyLifecycleObservations','evidenceSha256')}))
if __name__=='__main__':main()
