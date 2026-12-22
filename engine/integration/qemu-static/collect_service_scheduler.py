"""Verify actual Core/shared-service Scheduler traces and source provenance.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,subprocess,zipfile
from pathlib import Path
from test_service_scheduler import ROOT,closure

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def read(path):return json.loads(Path(path).read_text(encoding='utf-8'))
def hashes(mapping):
    for path,digest in mapping.items():assert sha(path)==digest,path

def main():
    if not __debug__:raise SystemExit('Service Scheduler verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('final','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--control',type=Path,action='append',required=True);p.add_argument('--attempt',type=Path,action='append',default=[]);a=p.parse_args()
    a.output.mkdir(parents=True,exist_ok=False);files={}
    def add(path,name):
        name=name.replace('\\','/');assert name not in files and Path(name).suffix in ('.json','.log','.txt','.py'),name
        files[name]=Path(path).read_bytes()
    def verify_build(directory,report,live=True):
        epoch=read(directory/'epoch.json');assert sha(directory/'epoch.json')==report['epochSha256']
        if live:hashes(epoch['inputs'])
        hashes(epoch['external']);hashes(report['executables'])
        assert sha(directory/'project/CMakeLists.txt')==report['cmakeSourceSha256']
        for source,digest in epoch['inputs'].items():assert sha(directory/'own-sources'/(Path(source).relative_to(ROOT).as_posix()+'.txt'))==digest,source
        assert set(report['buildState'])=={'gcc','msvc'}
        for compiler,state in report['buildState'].items():
            build=directory/('build-'+compiler);assert sha(build/'compile_commands.json')==state['compileCommandsSha256'] and sha(build/'build.ninja')==state['buildNinjaSha256'];hashes(state['objects'])
            commands=read(build/'compile_commands.json');assert len(commands)==10
            for entry in commands:assert str(Path(entry['file']).resolve()) in epoch['inputs'] or Path(entry['file']).name=='CheckedCpuScheduler-control.cpp',entry['file']
            add(build/'compile_commands.json',directory.name+'/'+compiler+'/compile_commands.json');add(build/'build.ninja',directory.name+'/'+compiler+'/build.ninja.txt')
        assert len(report['build'])==4
        for row in report['build']+report['runs']:assert sha(directory/row['log'])==row['logSha256'],row['log']
        for row in report['build']:assert row['passed'] and row['returncode']==0
        for file in directory.rglob('*'):
            if file.is_file() and file.suffix in ('.json','.log','.txt') and not file.is_relative_to(directory/'build-gcc') and not file.is_relative_to(directory/'build-msvc'):
                add(file,directory.name+'/'+file.relative_to(directory).as_posix())
        return epoch
    final=a.final.resolve();r=read(final/'report.json');assert r['passed'] and not r['smoke'] and r['control']=='none' and r['nativeProviderReused']
    epoch=verify_build(final,r);assert epoch['inputs']==closure()
    expected=set();factors=('1','1.5','2','2.5','3','0');modes=('normal','cancel','read-throw','commit-throw','idle-refused')
    for compiler in ('gcc','msvc'):
        for chip in ('integer','fractional'):
            for factor in factors:
                for mode in modes:expected.add('cohort-'+compiler+'-'+chip+'-'+factor+'-'+mode)
        for clock in ('legacy','rational'):
            for factor in factors:
                for mode in ('normal','throws'):expected.add('scheduler-'+compiler+'-'+clock+'-'+factor+'-'+mode)
                for mode in ('normal','boundary','small','cancel','read-throw','write-throw','commit-throw'):expected.add('driver-'+compiler+'-'+clock+'-'+factor+'-'+mode)
        expected.update(('epoch-legacy-refused-'+compiler,'epoch-absent-refused-'+compiler))
    assert len(r['runs'])==340 and {row['label'] for row in r['runs']}==expected
    traces={}
    for row in r['runs']:
        assert row['passed'] and row['returncode']==0 and not row['expectedRejection']
        label=row['label'];text=(final/row['log']).read_text(encoding='utf-8')
        if label.startswith('cohort-'):
            match=re.search(r'SERVICE_SCHEDULER cohorts=3 sessions=6 busyEpochRefused=3 lateStartRefused=3 mappingsReleased=1 terminalClosed=1 hz=(\d+) trace=(.*)',text);assert match,label
            chip='fractional' if '-fractional-' in label else 'integer';mode=next(m for m in modes if label.endswith('-'+m));key=(chip,mode)
            if key in traces:assert traces[key]==match[0],label
            else:traces[key]=match[0]
            if mode=='normal':assert 'CPU_ERROR:' not in text and 'CPU_RESULT' not in text
            elif mode in ('read-throw','commit-throw'):
                message='cohort sample failure' if mode=='read-throw' else 'cohort commit failure'
                assert text.count('CPU_ERROR: '+message)==3 and text.count('CPU_ERROR:')==3,label
            elif mode=='cancel':assert text.count('CPU_RESULT core=0 status=0 cancelled=1 cycles=3 instructions=3')==3 and 'CPU_ERROR:' not in text,label
            elif mode=='idle-refused':assert len(re.findall(r'CPU_RESULT core=0 status=-\d+ cancelled=0 cycles=4 instructions=4',text))==3 and 'CPU_ERROR:' not in text,label
        elif label.startswith('epoch-'):assert 'SERVICE_EPOCH refused=1 terminalClosed=1' in text
    controls={}
    for directory in a.control:
        directory=directory.resolve();report=read(directory/'report.json');name=report['control'];assert name in ('drop-origin','future-grant') and name not in controls
        assert not report['passed'] and report['controlDetected'] and report['smoke'] and len(report['runs'])==4
        verify_build(directory,report)
        source=(ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp').read_text(encoding='utf-8')
        anchor,replacement={
            'drop-origin':('epoch->offsetPs=static_cast<LqTime>(epoch->originNs*1000)-epoch->initial[0].global.now_ps;','epoch->offsetPs=0;'),
            'future-grant':('m_maximum(1),m_continuous(true)','m_maximum(1),m_continuous(false)'),
        }[name]
        assert source.count(anchor)==1 and (directory/'project/CheckedCpuScheduler-control.cpp').read_text(encoding='utf-8')==source.replace(anchor,replacement)
        assert sha(directory/'project/CheckedCpuScheduler-control.cpp')==sha(directory/'own-sources/control.cpp.txt')
        for row in report['runs']:assert row['returncode']==1 and row['expectedRejection'] and not row['passed']
        controls[name]=4
    assert set(controls)=={'drop-origin','future-grant'}
    attempts=[]
    for directory in a.attempt:
        directory=directory.resolve();old=read(directory/'epoch.json')
        for source,digest in old['inputs'].items():assert sha(directory/'own-sources'/(Path(source).relative_to(ROOT).as_posix()+'.txt'))==digest
        progress=read(directory/'progress.json')
        for row in progress['build']+progress['runs']:assert sha(directory/row['log'])==row['logSha256']
        for file in directory.rglob('*'):
            if file.is_file() and file.suffix in ('.json','.log','.txt') and not any(part.startswith('build-') for part in file.relative_to(directory).parts[:-1]):add(file,'attempts/'+directory.name+'/'+file.relative_to(directory).as_posix())
        attempts.append(dict(path=str(directory),epochSha256=sha(directory/'epoch.json'),accepted=False))
    baseline=ROOT/'docs/auditoria/execucao/r01-service-time';previous=read(baseline/'manifesto.json');assert sha(baseline/'evidence.zip')==previous['evidenceSha256'] and r['providerSha256']==previous['providerSha256'];hashes(previous['protected'])
    old=read(ROOT/'docs/auditoria/execucao/r01-public-service/manifesto.json');assert previous['providerSha256'] in epoch['external'].values() and old['providerSha256'] in epoch['external'].values()
    published={}
    paths=['core/CMakeLists.txt','core/src/mcu/lqemu/CheckedCpuService.cpp','core/src/mcu/lqemu/CheckedCpuService.hpp','core/src/mcu/lqemu/CheckedCpuScheduler.cpp','core/src/mcu/lqemu/CheckedCpuScheduler.hpp','core/test/core/mcu/CheckedCpuServiceSchedulerTest.cpp','engine/integration/qemu-static/test_service_scheduler.py','engine/integration/qemu-static/collect_service_scheduler.py']
    for name in paths:published[name]=sha(ROOT/name);add(ROOT/name,'published/'+name+('' if name.endswith('.py') else '.txt'))
    archive=a.output/'evidence.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in sorted(files.items()):z.writestr(name,data)
    manifest=dict(passed=True,head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip(),coreBuilds=2,nativeProviderReused=True,providerSha256=r['providerSha256'],coreCases=340,cohortCases=120,logicalSessions=720,legacyCases=216,capabilityRefusals=4,negativeControls=controls,attempts=attempts,published=published,protected=previous['protected'],previousEvidenceSha256=previous['evidenceSha256'],evidenceSha256=sha(archive),entries={name:hashlib.sha256(data).hexdigest() for name,data in files.items()},scope='Core Scheduler service cohorts with shared epoch, settled grants, linked MMIO board traces, rational phases, reuse/cancel/callback failures; native idle explicitly refused. No integrated app circuit, native timer/idle/clock/DMA/new hardware/global performance or complete R01/R04 acceptance.')
    (a.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode());print(json.dumps({k:manifest[k] for k in ('passed','coreCases','logicalSessions','legacyCases','evidenceSha256')}))
if __name__=='__main__':main()
