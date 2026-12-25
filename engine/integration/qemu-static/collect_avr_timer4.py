"""Archive synchronous Timer4, complete AVR IO permissions and Core regression evidence.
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
    for n in ('engine','controls','core','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args();out=a.output.resolve();assert not out.exists()
    entries={};reports={};transcoded=[];portable={};counts={};reuse={};gates={};engine_test_logs={}
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            transcoded.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'));raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    suffixes={'.c','.cpp','.h','.hpp','.py','.cmake','.txt','.xml','.inc','.S','.json','.schema'}
    for label in ('engine','controls','core'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));assert r['passed']
        for group in ('inputs','tools','protected','artifacts','upstream'):
            for f,h in r.get(group,{}).items():assert sha(f)==h,f
        reports[label]=dict(path=str(path),sha256=sha(path));add(path,label+'/report.json');add(path.parent/'commands.json',label+'/commands.json')
        for c in r['commands']:
            assert c['returncode']==c.get('expected',0),c['name'];log=path.parent/(c['name']+'.log')
            if 'logSha256' in c:assert sha(log)==c['logSha256']
            add(log,label+'/'+log.name)
        for f in r['inputs']:
            f=Path(f)
            if f.is_relative_to(ROOT) and f.suffix in suffixes:add(f,'source/'+f.relative_to(ROOT).as_posix())
        if label=='engine':
            assert r['checkedExperiment'] and r['negativeControls']==24
            for c in ('gcc','msvc'):
                text=(path.parent/(c+'-portable.log')).read_text();m=re.search(r'100% tests passed(?:, 0 tests failed)? out of (\d+)',text)
                assert m and int(m[1])==83;portable[c]=83
            add(path.parent/'project/CMakeLists.txt','engine/project/CMakeLists.txt')
            for c in ('gcc','msvc'):
                log=Path(r['builds'][c]['path'])/'Testing/Temporary/LastTest.log'
                assert log.read_text(encoding='utf-8',errors='replace').count('AVR checked IO: windows=224 accesses=442 permissions=perByte overlap=atomic CPUaliases=excluded')==8
                engine_test_logs[c]=dict(path=str(log),sha256=sha(log));add(log,'engine/'+c+'/LastTest.log')
        elif label=='controls':
            assert r['controls']==20
            for c in ('gcc','msvc'):assert 'timelines=324000 highCases=1024 divisors=15 modes=3 sync=3+3 halves' in (path.parent/(c+'-positive.log')).read_text()
            for f in r['artifacts']:
                f=Path(f)
                if f.suffix=='.c':add(f,label+'/mutants/'+f.relative_to(path.parent).as_posix())
        else:
            counts=r['counts'];assert counts==dict(timer1=24,timer2=24,timer3=24,contract=4,timer2contract=2,timer3contract=2,timer0=16,gpio=4,clock=60,ctor=8,adccontract=2,adcFree=168,adcSingle=24,arduino=56,libraryprobe=2,framework=4,usartcontract=2,usart=56,serial=56,startup=56,serialprobe=2,timer4contract=2,timer4=224)
            assert r['completeMatrix'] and not r['coreBuildFresh'] and r['executionsReused'] in (0,820);gates=r['frameworkState']
            assert sum(row['epochs'] for row in r['runs'])==1608
            assert sha(r['engineReport'])==r['engineSha256']==reports['engine']['sha256']
            for c in ('gcc','msvc'):
                file=path.parent/c/'build-state.json';s=json.loads(file.read_text());assert not s['coreBuildFresh']
                assert any(f.endswith('timer4.c.obj') for f in s['objects']) and any('CheckedAvrTimer4ContractTest.cpp.obj' in f for f in s['objects'])
                old=Path(s['referenceBuild']);build=Path(s['path']);same=sum((build/Path(f).relative_to(old)).is_file() and sha(build/Path(f).relative_to(old))==h for f,h in s['before'].items())
                assert same==s['unchangedObjects']
                old_objects={Path(f).relative_to(old).as_posix():h for f,h in s['before'].items()}
                changed=[Path(f).relative_to(build).as_posix() for f,h in s['objects'].items() if old_objects.get(Path(f).relative_to(build).as_posix())!=h]
                reuse[c]=dict(objects=len(s['objects']),referenceObjects=len(s['before']),unchanged=same,changedOrAdded=changed)
                assert any('CheckedAvrTimer4Test.cpp.obj' in f for f in s['objects'])
                add(file,'core/'+c+'/build-state.json');add(build/'compile_commands.json','core/'+c+'/compile_commands.json')
            for change in r['sourceDelta']:
                f=Path(change['snapshot']);assert sha(f)==change['before'];add(f,'reference/'+Path(change['path']).relative_to(ROOT).as_posix())
            for change in r.get('phaseDelta',[]):
                f=Path(change['snapshot']);assert sha(f)==change['before'];add(f,'phase-reference/'+Path(change['path']).relative_to(ROOT).as_posix())
            add(path.parent/'runs.json','core/runs.json')
            for f in (path.parent/'resume-before').rglob('*'):
                if f.is_file():add(f,'resume-reference/'+f.relative_to(path.parent/'resume-before').as_posix())
            for f in (path.parent/'source').rglob('*'):
                if f.is_file() and f.suffix in suffixes:add(f,'source/'+f.relative_to(path.parent/'source').as_posix())
    for i,directory in enumerate(a.history):
        for name in ('commands.json','failure.json','report.json','runs.json'):
            f=directory/name
            if f.is_file():add(f,'history/'+str(i)+'/'+name)
        for f in directory.glob('*.log'):add(f,'history/'+str(i)+'/'+f.name)
        for f in (directory/'source-before-fix').rglob('*'):
            if f.is_file():add(f,'history/'+str(i)+'/source-before-fix/'+f.relative_to(directory/'source-before-fix').as_posix())
        for f in directory.glob('*/*.c'):add(f,'history/'+str(i)+'/'+f.relative_to(directory).as_posix())
        for f in directory.iterdir():
            if f.is_file() and f.suffix in {'.c','.h','.cpp','.py','.S'}:add(f,'history/'+str(i)+'/source-attempt/'+f.name)
    add(__file__,'source/engine/integration/qemu-static/collect_avr_timer4.py')
    assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.bin','.lqchip','.obj','.o','.a','.lib','.csv','.png','.jpg'} for n in entries)
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
    save(out/'manifesto.json',dict(passed=True,reports=reports,portable=portable,coreCounts=counts,objectReuse=reuse,entries=len(entries),archive=archive.name,
        archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in sorted(entries.items())},transcodedLogs=transcoded,
        counterTimelineCasesPerCompiler=324000,highByteCasesPerCompiler=1024,timer4NegativeControls=20,checkedProviderNegativeControls=24,
        timer4Processes=224,timer4Epochs=448,timer4Contracts=2,timer4ContractEpochs=4,priorCoreEpochs=1156,coreScenarios=822,coreEpochs=1608,
        coreBuildFresh=False,executionsReused=r['executionsReused'],fullPriorTimerMatricesRepeated=False,fullImmediateUsartMatrixRepeated=True,compilerJobs=2,testsSequential=True,originalFirmwareUnchanged=True,frameworkState=gates,
        ioByteWindows=224,ioAccessesPerSuite=442,ioSuitesPerCompiler=8,engineTestLogs=engine_test_logs,
        leonardoAdcStillAbsent=True,fullFrameworkCertified=False,physicalTimingCertified=False,asynchronousPllCertified=False,comparePadsCertified=False,
        performanceGainDemonstrated=False,independentProductDistributionAccepted=False,binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
