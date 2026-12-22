"""Verify native idle/service sources, Core traces, ABI and negative controls.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,subprocess,zipfile
from pathlib import Path
from test_service_api import ROOT,NATIVE,HOST,sha

def read(p):return json.loads(Path(p).read_text(encoding='utf-8'))
def hashes(mapping):
    for path,digest in mapping.items():assert sha(path)==digest,path

def main():
    if not __debug__:raise SystemExit('Service idle verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','idle','regression','compat','controls','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--attempt',type=Path,action='append',default=[]);a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False);files={}
    def add(path,name):
        name=name.replace('\\','/');assert name not in files and Path(name).suffix in ('.json','.log','.txt','.py'),name;files[name]=Path(path).read_bytes()
    def gather(directory,prefix):
        for file in directory.rglob('*'):
            rel=file.relative_to(directory)
            if file.is_file() and file.suffix in ('.json','.log','.txt') and not any(part.startswith('build-') for part in rel.parts[:-1]) and not file.is_relative_to(directory/'build') and not file.is_relative_to(directory/'packet') and not file.is_relative_to(directory/'inputs'):
                add(file,prefix+'/'+rel.as_posix())
    def rows(directory,items):
        for row in items:assert sha(directory/row['log'])==row['logSha256'],row['log']
    def core(directory,expected,objects):
        report=read(directory/'report.json');epoch=read(directory/'epoch.json');assert report['passed'] and len(report['runs'])==expected
        hashes(epoch['inputs']);hashes(epoch['external']);hashes(report['executables']);assert sha(directory/'epoch.json')==report['epochSha256'] and sha(directory/'project/CMakeLists.txt')==report['cmakeSourceSha256']
        for path,digest in epoch['inputs'].items():assert sha(directory/'own-sources'/(Path(path).relative_to(ROOT).as_posix()+'.txt'))==digest,path
        assert set(report['buildState'])=={'gcc','msvc'}
        for compiler,state in report['buildState'].items():
            build=directory/('build-'+compiler);hashes(state['objects']);assert len(read(build/'compile_commands.json'))==objects and sha(build/'compile_commands.json')==state['compileCommandsSha256'] and sha(build/'build.ninja')==state['buildNinjaSha256']
            add(build/'compile_commands.json',directory.name+'/'+compiler+'/compile_commands.json');add(build/'build.ninja',directory.name+'/'+compiler+'/build.ninja.txt')
        rows(directory,report['build']+report['runs']);assert all(r['passed'] and r['returncode']==0 for r in report['build']+report['runs']);gather(directory,directory.name);return report
    native=a.native.resolve();r=read(native/'report.json');n=read(native/'build/report.json');e=read(native/'epoch.json')
    assert r['passed'] and r['full'] and not r['abiOnly'] and r['timeControl']=='none' and not r['nativeObjectReuse'] and n['sourceUnits']==916
    hashes(e['inputs']);hashes(r['hostExecutables']);assert sha(native/'epoch.json')==r['epochSha256'] and sha(r['provider'])==r['providerSha256']==n['providerSha256']
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):hashes(n[group])
    assert len(r['runs'])==16;rows(native,r['runs']);assert all(row['passed'] and row['returncode']==0 for row in r['runs'])
    assert {(x['compiler'],x['clock'],x['mode']) for x in r['runs']}=={(c,k,m) for c in ('gcc','msvc') for k in ('legacy','rational') for m in ('normal','frontier','throw','abi')}
    for row in r['runs']:
        if row['mode']=='abi':assert 'SYNC_ABI table=24 ' in (native/row['log']).read_text()
    for name in NATIVE:assert sha(native/'build/source/project'/name)==sha(ROOT/name),name
    recipe=read(native/'packet/recipe.json');assert sha(native/'packet/recipe.json')==n['recipeSha256']
    for name,value in recipe['files'].items():assert sha(native/'packet'/name)==value['templateSha256']
    gather(native,'native');add(native/'packet/recipe.json','native/recipe.json')
    for name in ('report.json','prebuild.json'):add(native/'build'/name,'native/build/'+name)
    for file in (native/'build/logs').glob('*.log'):add(file,'native/build/logs/'+file.name)
    for i,cmd in enumerate(n['commands']):
        if any(Path(x).name in ('arm_instance.c','arm_engine.c','arm_runtime.c','clock-composed.c') for x in cmd['command']):assert b'warning:' not in (native/'build/logs'/('compile-%04d.log'%i)).read_bytes(),i
    idle=a.idle.resolve();ir=core(idle,144,8);assert not ir['smoke'] and ir['providerSha256']==r['providerSha256'];traces={};samples=0
    expected={'idle-'+c+'-'+chip+'-'+f+'-'+m for c in ('gcc','msvc') for chip in ('integer','fractional') for f in ('1','1.5','2','2.5','3','0') for m in ('systick','peer-systick','external','peer-external','cancel','timer-cancel')}
    assert {row['label'] for row in ir['runs']}==expected
    for row in ir['runs']:
        text=(idle/row['log']).read_text();assert 'IDLE_ERROR:' not in text and len(re.findall(r'IDLE_CORE round=\d core=\d status=0 ',text))==6
        match=re.search(r'SERVICE_IDLE cohorts=3 sessions=6 cyclesAccounted=1 mappingsReleased=1 terminalClosed=1 hz=(\d+) rejoins=(\d+) globalSamples=(\d+) globalMonotonic=1 coreHorizon=1 trace=(.*)',text);assert match,row['label'];samples+=int(match[3]);assert int(match[3])>0
        chip='fractional' if '-fractional-' in row['label'] else 'integer';mode=next(m for m in ('peer-systick','peer-external','timer-cancel','systick','external','cancel') if row['label'].endswith('-'+m));key=(chip,mode)
        if key in traces:assert traces[key]==match[4],row['label']
        else:traces[key]=match[4]
    regression=a.regression.resolve();rr=core(regression,316,10);assert not rr['smoke'] and rr['providerSha256']==r['providerSha256'];expected=set()
    for c in ('gcc','msvc'):
        for chip in ('integer','fractional'):
            for f in ('1','1.5','2','2.5','3','0'):
                for m in ('normal','cancel','read-throw','commit-throw'):expected.add('cohort-'+c+'-'+chip+'-'+f+'-'+m)
        for clock in ('legacy','rational'):
            for f in ('1','1.5','2','2.5','3','0'):
                for m in ('normal','throws'):expected.add('scheduler-'+c+'-'+clock+'-'+f+'-'+m)
                for m in ('normal','boundary','small','cancel','read-throw','write-throw','commit-throw'):expected.add('driver-'+c+'-'+clock+'-'+f+'-'+m)
        expected.update(('epoch-legacy-refused-'+c,'epoch-absent-refused-'+c))
    assert {row['label'] for row in rr['runs']}==expected
    busy_traces={}
    for row in rr['runs']:
        if not row['label'].startswith('cohort-'):continue
        match=re.search(r'SERVICE_SCHEDULER cohorts=3 sessions=6 .* trace=(.*)',(regression/row['log']).read_text());assert match
        key=('fractional' if '-fractional-' in row['label'] else 'integer',next(m for m in ('normal','cancel','read-throw','commit-throw') if row['label'].endswith('-'+m)))
        if key in busy_traces:assert busy_traces[key]==match[1],row['label']
        else:busy_traces[key]=match[1]
    compat=a.compat.resolve();cr=read(compat/'report.json');assert cr['passed'] and cr['providerSha256']==r['providerSha256'] and len(cr['runs'])==8;hashes(cr['inputs']);hashes(cr['executables']);assert sha(cr['source'])==cr['sourceSha256'] and sha(cr['descriptor'])==cr['descriptorSha256'];rows(compat,cr['runs'])
    original=(ROOT/'engine/tests/cpu_service_dll_client.c').read_text();assert (compat/'one.c').read_text()==original.replace('cores[1].model="cortex-m4f";','cores[1].model="cortex-m4f";info.core_count=1;').replace('api->open(service,2,','api->open(service,1,')
    add(compat/'one.c','compat/one.c.txt');gather(compat,'compat')
    for c in ('gcc','msvc'):
        life=read(compat/('legacy-'+c)/'report.json');assert life['passed'] and len(life['runs'])==6;hashes(life['inputs']);hashes({str(compat/('legacy-'+c)/path):digest for path,digest in life['logHashes'].items()})
    controls=a.controls.resolve();control=read(controls/'report.json');assert control['passed'] and len(control['runs'])==12;rows(controls,control['runs']);assert all(x['detected'] and x['returncode']==1 and x['expected'] in (controls/x['log']).read_text() for x in control['runs']);gather(controls,'controls')
    assert {(x['control'],x['compiler'],x['chip']) for x in control['runs']}=={(n,c,k) for n in ('idle-charge','epoch-noop','dormant-live') for c in ('gcc','msvc') for k in ('integer','fractional')}
    hosts=Path(control['hosts']);hr=read(hosts/'report.json');assert hr['passed'] and hr['smoke'] and len(hr['runs'])==24 and sha(hosts/'report.json')==control['hostReportSha256'];hashes(control['hostExecutables']);he=read(hosts/'epoch.json');hashes(he['inputs']);assert sha(hosts/'epoch.json')==control['hostEpochSha256']==hr['epochSha256']
    for path,digest in he['inputs'].items():assert sha(hosts/'own-sources'/(Path(path).relative_to(ROOT).as_posix()+'.txt'))==digest
    gather(hosts,'control-hosts')
    for name,entry in control['providers'].items():
        directory=Path(entry['directory']);nr=read(directory/'report.json');assert nr['timeControl']==name and not nr['full'] and nr['abiOnly'] and nr['nativeObjectReuse'] and sha(directory/'report.json')==entry['reportSha256'] and sha(nr['provider'])==entry['providerSha256'];plan=read(directory/'diagnostic.json');hashes(plan['sourceDependencies']);hashes(plan['objectHashes']);hashes(read(directory/'epoch.json')['inputs'])
        target,anchor,replacement={
            'idle-charge':('arm_instance.c','instance->io.cycles+=cycles;','instance->io.cycles+=cycles+(service?1:0);'),
            'epoch-noop':('clock_idle.inc','int lq_tcg_clock_begin_completed(CPUState *anchor)\n{','int lq_tcg_clock_begin_completed(CPUState *anchor)\n{\n    return 0; /* deliberate missing epoch alignment */'),
            'dormant-live':('arm_instance.c','instance->cpu->halted=true;','instance->cpu->halted=false; /* deliberate dormant timeline blocker */'),
        }[name]
        source=(ROOT/'engine/cpu/tcg'/target).read_text();assert source.count(anchor)==1 and (directory/'inputs/project/engine/cpu/tcg'/target).read_text()==source.replace(anchor,replacement);gather(directory,'controls/native-'+name)
    attempts=[]
    for directory in a.attempt:
        directory=directory.resolve();epoch=read(directory/'epoch.json')
        for source,digest in epoch['inputs'].items():assert sha(directory/'own-sources'/(Path(source).relative_to(ROOT).as_posix()+'.txt'))==digest,source
        progress=read(directory/'progress.json');rows(directory,progress['build']+progress['runs']);gather(directory,'attempts/'+directory.name);attempts.append(dict(path=str(directory),accepted=False,epochSha256=sha(directory/'epoch.json')))
    previous=read(ROOT/'docs/auditoria/execucao/r01-service-scheduler/manifesto.json');assert sha(ROOT/'docs/auditoria/execucao/r01-service-scheduler/evidence.zip')==previous['evidenceSha256'];hashes(previous['protected'])
    published={};extra=['engine/integration/qemu-static/'+x for x in ('test_service_api.py','test_service_scheduler.py','test_service_idle.py','test_service_idle_compat.py','run_service_idle_controls.py','collect_service_idle.py')]+['core/src/mcu/lqemu/CheckedCpuScheduler.cpp','core/src/mcu/lqemu/CheckedCpuScheduler.hpp','core/test/core/mcu/CheckedCpuServiceIdleTest.cpp']
    for name in sorted(set(NATIVE+HOST+extra)):
        published[name]=sha(ROOT/name);add(ROOT/name,'published/'+name+('' if name.endswith('.py') else '.txt'))
    archive=a.output/'evidence.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in sorted(files.items()):z.writestr(name,data)
    manifest=dict(passed=True,head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip(),nativeSourceUnits=916,nativeObjectReuse=False,providerSha256=r['providerSha256'],baselineHostRuns=16,idleCases=144,idleLogicalSessions=864,globalSamples=samples,cohortRegressionCases=96,cohortRegressionSessions=576,legacyCoreCases=216,capabilityRefusals=4,oneCoreAbiCases=4,legacyLifecycleObservations=12,negativeOracleRejections=12,published=published,protected=previous['protected'],attempts=attempts,previousEvidenceSha256=previous['evidenceSha256'],evidenceSha256=sha(archive),entries={name:hashlib.sha256(data).hexdigest() for name,data in files.items()},scope='Rational shared-service idle/native SysTick/NVIC and explicit completed-frontier join/cohort begin, dormant timeline release, Core horizon and counter verification. Native ns timer precision retained; no silicon cycle accuracy, app circuit/clock-rate changes/DMA/all producers/new hardware/global throughput or complete audit acceptance.')
    (a.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode());print(json.dumps({k:manifest[k] for k in ('passed','nativeSourceUnits','idleCases','globalSamples','legacyCoreCases','evidenceSha256')}))
if __name__=='__main__':main()
