"""Publish textual evidence for Timer3 and fresh Core AVR clients.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('engine','controls','core','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args()
    out=a.output.resolve();assert not out.exists();entries={};reports={};transcoded=[];portable={};counts={};build_objects={};gates={}
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            transcoded.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'))
            raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    text_suffixes={'.c','.cpp','.h','.hpp','.py','.cmake','.txt','.xml','.inc','.S','.json','.schema'}
    for label in ('engine','controls','core'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));assert r['passed']
        for group in ('inputs','tools','protected','artifacts'):
            for f,h in r.get(group,{}).items():assert sha(f)==h,f
        reports[label]=dict(path=str(path),sha256=sha(path));add(path,label+'/report.json');add(path.parent/'commands.json',label+'/commands.json')
        for cmd in r['commands']:
            assert cmd['returncode']==cmd.get('expected',0),cmd['name']
            if cmd.get('reusedExecution'):
                def signature(args):return [('file',sha(v)) if Path(v).is_file() else ('argument',v) for v in args]
                expected=[tuple(v) for v in cmd['argumentDigests']]
                assert signature(cmd['command'])==signature(cmd['requestedCommand'])==expected
                origin=Path(cmd['origin'])/'commands.json';assert sha(origin)==r['protected'][str(origin)]
                prior=next(v for v in json.loads(origin.read_text()) if v['name']==cmd['name'])
                assert prior['command']==cmd['command'] and prior['logSha256']==cmd['logSha256'] and prior['returncode']==cmd['returncode']
            log=path.parent/(cmd['name']+'.log')
            if 'logSha256' in cmd:assert sha(log)==cmd['logSha256']
            add(log,label+'/'+log.name)
        for f in r['inputs']:
            f=Path(f)
            if f.is_relative_to(ROOT) and f.suffix in text_suffixes:add(f,'source/'+f.relative_to(ROOT).as_posix())
        if label=='engine':
            assert r['checkedExperiment'] and r['negativeControls']==20
            for c in ('gcc','msvc'):
                text=(path.parent/(c+'-portable.log')).read_text();m=re.search(r'100% tests passed(?:, 0 tests failed)? out of (\d+)',text)
                assert m and int(m[1])==78;portable[c]=78
            add(path.parent/'project/CMakeLists.txt','engine/project/CMakeLists.txt')
        elif label=='controls':
            assert r['controls']==22
            for c in ('gcc','msvc'):
                text=(path.parent/(c+'-positive.log')).read_text()
                assert 'waveformCases=5760 wordLatchCases=196608 deadlines=210 domainPartitions=120' in text
            for f in r['artifacts']:
                f=Path(f)
                if f.suffix=='.c':add(f,'controls/mutants/'+f.relative_to(path.parent).as_posix())
        else:
            counts=r['counts'];assert counts==dict(timer1=136,contract=4,ctor=8,clock=60,gpio=4,timer0=16,timer3contract=2,timer3=168,framework=4)
            assert r['coreBuildOriginFresh'] and r['coreCommonObjectsReused']==0 and not r['frameworkStartupAccepted']
            gates=r['frameworkAfter']
            for c in ('gcc','msvc'):
                state=path.parent/c/'build-state.json';s=json.loads(state.read_text());assert not s['commonObjectsReused'] and len(s['objects'])>=80
                if not s['fresh']:assert s['sameCampaignObjectsBefore'] and s['partialBuildOrigin'] and r['compilationResumed']
                build_objects[c]=len(s['objects']);add(state,'core/'+c+'/build-state.json')
                add(Path(s['path'])/'compile_commands.json','core/'+c+'/compile_commands.json')
                assert any('CheckedAvrGpioAdapter.cpp' in f for f in s['objects'])
                assert any('timer1.c.obj' in f for f in s['objects'])
            add(path.parent/'runs.json','core/runs.json')
            for f in (path.parent/'source').rglob('*'):
                if f.is_file() and f.suffix in text_suffixes:add(f,'source/'+f.relative_to(path.parent/'source').as_posix())
    for i,directory in enumerate(a.history):
        for name in ('commands.json','failure.json','report.json'):
            f=directory/name
            if f.is_file():add(f,'history/'+str(i)+'/'+name)
        for f in directory.glob('*.log'):add(f,'history/'+str(i)+'/'+f.name)
        for f in (directory/'source-before-fix').rglob('*'):
            if f.is_file():add(f,'history/'+str(i)+'/source-before-fix/'+f.relative_to(directory/'source-before-fix').as_posix())
    add(__file__,'source/engine/integration/qemu-static/collect_avr_timer3.py')
    assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.bin','.lqchip','.obj','.o','.a','.lib','.csv','.png','.jpg'} for n in entries)
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
    save(out/'manifesto.json',dict(passed=True,reports=reports,portable=portable,coreCounts=counts,coreObjectCounts=build_objects,
        entries=len(entries),archive=archive.name,archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in sorted(entries.items())},transcodedLogs=transcoded,
        waveformCasesPerCompiler=5760,wordLatchCasesPerCompiler=196608,deadlineCasesPerCompiler=210,domainPartitionsPerCompiler=120,
        modelNegativeControls=22,timer3Processes=168,timer3Epochs=336,priorCircuitEpochs=448,coreBuildOriginInitiallyEmpty=True,
        finalCoreBuildFresh=r['coreBuildFresh'],partialBuildResumed=r['compilationResumed'],
        executionsReusedByBinaryAndArguments=r['executionsReused'],
        objectsFromPreviousAcceptedCoreBuilds=0,compilerJobs=2,testsSequential=True,originalFirmwareUnchanged=True,frameworkAfter=gates,
        frameworkStartupAccepted=False,physicalTimingCertified=False,performanceGainDemonstrated=False,independentProductDistributionAccepted=False,
        binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
