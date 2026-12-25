"""Archive ATmega32U4 ADC, twelve electrical channels and complete immediate regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import zipfile
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('engine','controls','legacycontrols','core','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args();out=a.output.resolve();assert not out.exists()
    entries={};reports={};transcoded=[];portable={};counts={};reuse={};gates={};engine_test_logs={};providers={};native_coverage={}
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            transcoded.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'));raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    suffixes={'.c','.cpp','.h','.hpp','.py','.cmake','.txt','.xml','.inc','.S','.json','.schema'}
    for label in ('engine','controls','legacycontrols','core'):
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
            providers={str((Path(r['builds'][c]['path'])/'engine/lqemu-cpu-avr.dll').resolve()):c for c in ('gcc','msvc')}
            for c in ('gcc','msvc'):
                text=(path.parent/(c+'-portable.log')).read_text();m=re.search(r'100% tests passed(?:, 0 tests failed)? out of (\d+)',text)
                assert m and int(m[1])==84;portable[c]=84
            add(path.parent/'project/CMakeLists.txt','engine/project/CMakeLists.txt')
            for c in ('gcc','msvc'):
                log=Path(r['builds'][c]['path'])/'Testing/Temporary/LastTest.log'
                assert log.read_text(encoding='utf-8',errors='replace').count('AVR checked IO: windows=224 accesses=442 permissions=perByte overlap=atomic CPUaliases=excluded')==8
                engine_test_logs[c]=dict(path=str(log),sha256=sha(log));add(log,'engine/'+c+'/LastTest.log')
        elif label=='controls':
            assert r['controls']==26
            for c in ('gcc','msvc'):assert 'codeCases=196608 thresholds=4092 channels=12 divisors=8 references=2 mux5=latched IRQ=28 DIDR=0+2 partitions=16 quantizer=1023' in (path.parent/(c+'-positive.log')).read_text()
            for f in r['artifacts']:
                f=Path(f)
                if f.suffix=='.c':add(f,label+'/mutants/'+f.relative_to(path.parent).as_posix())
        elif label=='legacycontrols':
            assert r['controls']==20
            for f in r['artifacts']:
                f=Path(f)
                if f.suffix=='.c':add(f,label+'/mutants/'+f.relative_to(path.parent).as_posix())
        else:
            counts=r['counts'];assert counts==dict(timer1=24,timer2=24,timer3=24,contract=4,timer2contract=2,timer3contract=2,timer0=16,gpio=4,clock=60,ctor=8,adccontract=2,adcFree=168,adcSingle=24,arduino=56,libraryprobe=2,framework=4,usartcontract=2,usart=56,serial=56,startup=56,serialprobe=2,timer4contract=2,timer4=224,adc32u4contract=2,adc32u4=768)
            assert Counter(row['kind'] for row in r['runs'])==counts
            assert len({row['name'] for row in r['runs']})==len(r['runs'])==1592
            assert r['completeMatrix'] and not r['coreBuildFresh'] and r['executionsReused']==0;gates=r['frameworkState']
            assert sum(row['epochs'] for row in r['runs'])==3148
            assert sha(r['engineReport'])==r['engineSha256']==reports['engine']['sha256']
            commands={command['name']:command for command in r['commands']};observed=set();contracts=set()
            hosts={str((Path(r['builds'][c]['path'])/'checked_avr_adc32u4_test.exe').resolve()):c for c in ('gcc','msvc')}
            contract_hosts={str((Path(r['builds'][c]['path'])/'checked_avr_adc32u4_contract_test.exe').resolve()):c for c in ('gcc','msvc')}
            for row in r['runs']:
                if row['kind'] not in ('adc32u4','adc32u4contract'):continue
                command=commands[row['name']];argv=command['command'];assert row['passed'] and row['epochs']==2 and command['returncode']==0
                body=(path.parent/command['log']).read_text(encoding='utf-8')
                if row['kind']=='adc32u4contract':
                    host=contract_hosts[str(Path(argv[0]).resolve())]
                    assert providers[str(Path(argv[1]).resolve())]==host and host not in contracts
                    assert 'channels=12 references=2 conversions=48 sample=1799 completion=3271 DIDR=0+2 IRQ=28 epochs=2' in body
                    contracts.add(host);continue
                assert len(argv)==9 and 'firstSample=1811 firstIRQ=3283 period=1664 epochs=2' in body and 'leases=retired dll=unloaded' in body
                cell=(hosts[str(Path(argv[0]).resolve())],int(argv[8]),providers[str(Path(argv[1]).resolve())],argv[4],int(argv[5]),argv[6],int(argv[7]))
                assert cell not in observed;observed.add(cell)
            expected={(host,ch,provider,rate,origin,step,free)
                for host in ('gcc','msvc') for ch in (0,1,4,5,6,7,8,9,10,11,12,13) for provider in ('gcc','msvc')
                for rate in (('1','1.5','2','2.5','3','0','switch') if ch in (0,13) else ('0',))
                for origin in (0,1000000000003) for free,step in ((1,'before'),(1,'after'),(1,'none'),(0,'none'))}
            assert observed==expected and contracts=={'gcc','msvc'}
            native_coverage=dict(verifiedCells=len(observed),contracts=sorted(contracts),fullRateChannels=[0,13],freeRateChannels=[1,4,5,6,7,8,9,10,11,12],
                ledgerSha256=hashlib.sha256(json.dumps(sorted(observed),separators=(',',':')).encode('utf-8')).hexdigest())
            for c in ('gcc','msvc'):
                file=path.parent/c/'build-state.json';s=json.loads(file.read_text());assert not s['coreBuildFresh']
                assert any(f.endswith('timer4.c.obj') for f in s['objects']) and any('CheckedAvrAdc32u4ContractTest.cpp.obj' in f for f in s['objects'])
                old=Path(s['referenceBuild']);build=Path(s['path']);same=sum((build/Path(f).relative_to(old)).is_file() and sha(build/Path(f).relative_to(old))==h for f,h in s['before'].items())
                assert same==s['unchangedObjects']
                old_objects={Path(f).relative_to(old).as_posix():h for f,h in s['before'].items()}
                changed=[Path(f).relative_to(build).as_posix() for f,h in s['objects'].items() if old_objects.get(Path(f).relative_to(build).as_posix())!=h]
                reuse[c]=dict(objects=len(s['objects']),referenceObjects=len(s['before']),unchanged=same,changedOrAdded=changed)
                assert any('CheckedAvrAdc32u4Test.cpp.obj' in f for f in s['objects'])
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
    add(__file__,'source/engine/integration/qemu-static/collect_avr_adc32u4.py')
    assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.bin','.lqchip','.obj','.o','.a','.lib','.csv','.png','.jpg'} for n in entries)
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
    save(out/'manifesto.json',dict(passed=True,reports=reports,portable=portable,coreCounts=counts,objectReuse=reuse,nativeCoverage=native_coverage,entries=len(entries),archive=archive.name,
        archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in sorted(entries.items())},transcodedLogs=transcoded,
        adc32u4CodeCasesPerCompiler=196608,adc32u4ThresholdCasesPerCompiler=4092,adc32u4NegativeControls=26,adc328pNegativeControls=20,checkedProviderNegativeControls=24,
        adc32u4Processes=768,adc32u4Epochs=1536,adc32u4Contracts=2,adc32u4ContractEpochs=4,priorCoreScenarios=822,priorCoreEpochs=1608,coreScenarios=1592,coreEpochs=3148,
        coreBuildFresh=False,executionsReused=r['executionsReused'],fullPriorTimerMatricesRepeated=False,fullImmediateTimer4MatrixRepeated=True,compilerJobs=2,testsSequential=True,originalFirmwareUnchanged=True,frameworkState=gates,
        ioByteWindows=224,ioAccessesPerSuite=442,ioSuitesPerCompiler=8,engineTestLogs=engine_test_logs,
        leonardoNominalAdcAccepted=True,leonardoDifferentialAdcAccepted=False,fullFrameworkCertified=False,physicalTimingCertified=False,asynchronousPllCertified=False,comparePadsCertified=False,
        performanceGainDemonstrated=False,independentProductDistributionAccepted=False,binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
