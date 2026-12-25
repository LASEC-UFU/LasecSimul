"""Archive AVR USART, unary ISA, original HardwareSerial and Uno SDK startup.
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
    for n in ('engine','controls','unary','library','core','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args();out=a.output.resolve();assert not out.exists()
    entries={};reports={};transcoded=[];portable={};counts={};reuse={};gates={}
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            transcoded.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'));raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    suffixes={'.c','.cpp','.h','.hpp','.py','.cmake','.txt','.xml','.inc','.S','.json','.schema'}
    for label in ('engine','controls','unary','library','core'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));assert r['compiled'] if label=='library' else r['passed']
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
            assert r['checkedExperiment'] and r['negativeControls']==20
            for c in ('gcc','msvc'):
                text=(path.parent/(c+'-portable.log')).read_text();m=re.search(r'100% tests passed(?:, 0 tests failed)? out of (\d+)',text)
                assert m and int(m[1])==82;portable[c]=82
            add(path.parent/'project/CMakeLists.txt','engine/project/CMakeLists.txt')
        elif label in ('controls','unary'):
            assert r['controls']==20
            for c in ('gcc','msvc'):assert ('txCases=23808 rxCases=23808' if label=='controls' else 'cases=12582912 operations=6 registers=32 values=256 flags=256') in (path.parent/(c+'-positive.log')).read_text()
            for f in r['artifacts']:
                f=Path(f)
                if f.suffix=='.c':add(f,label+'/mutants/'+f.relative_to(path.parent).as_posix())
        elif label=='library':
            assert not r['sdkPatched'] and r['libraryEntry'] and r['circuit'] and r['symbolPrefix']=='uart' and not r['frameworkStartupAccepted']
            assert r['sdkCommit']=='86df345b3cf46754a5db38fb983ec2808ce31303'
            for f in r['firmwares'].values():assert f['coreSources']==25 and not f['originalSdkMain']
        else:
            counts=r['counts'];assert counts==dict(timer1=24,timer2=24,timer3=24,contract=4,timer2contract=2,timer3contract=2,timer0=16,gpio=4,clock=60,ctor=8,adccontract=2,adcFree=168,adcSingle=24,arduino=56,libraryprobe=2,framework=4,usartcontract=2,usart=56,serial=56,startup=56,serialprobe=2)
            assert r['completeMatrix'] and not r['coreBuildFresh'] and not r['executionsReused'];gates=r['frameworkState']
            assert sha(r['libraryReport'])==r['librarySha256']==reports['library']['sha256']
            for c in ('gcc','msvc'):
                file=path.parent/c/'build-state.json';s=json.loads(file.read_text());assert not s['coreBuildFresh']
                assert any(f.endswith('usart.c.obj') for f in s['objects']) and any('CheckedAvrUsartContractTest.cpp.obj' in f for f in s['objects'])
                old=Path(s['referenceBuild']);build=Path(s['path']);same=sum((build/Path(f).relative_to(old)).is_file() and sha(build/Path(f).relative_to(old))==h for f,h in s['before'].items())
                assert same==s['unchangedObjects']
                old_objects={Path(f).relative_to(old).as_posix():h for f,h in s['before'].items()}
                changed=[Path(f).relative_to(build).as_posix() for f,h in s['objects'].items() if old_objects.get(Path(f).relative_to(build).as_posix())!=h]
                reuse[c]=dict(objects=len(s['objects']),referenceObjects=len(s['before']),unchanged=same,changedOrAdded=changed)
                assert any('CheckedAvrUsartArduinoTest.cpp.obj' in f for f in s['objects']) and any('CheckedAvrUsartTest.cpp.obj' in f for f in s['objects'])
                add(file,'core/'+c+'/build-state.json');add(build/'compile_commands.json','core/'+c+'/compile_commands.json')
            for change in r['sourceDelta']:
                f=Path(change['snapshot']);assert sha(f)==change['before'];add(f,'reference/'+Path(change['path']).relative_to(ROOT).as_posix())
            for change in r.get('phaseDelta',[]):
                f=Path(change['snapshot']);assert sha(f)==change['before'];add(f,'phase-reference/'+Path(change['path']).relative_to(ROOT).as_posix())
            add(path.parent/'runs.json','core/runs.json')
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
    add(__file__,'source/engine/integration/qemu-static/collect_avr_usart.py')
    assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.bin','.lqchip','.obj','.o','.a','.lib','.csv','.png','.jpg'} for n in entries)
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
    save(out/'manifesto.json',dict(passed=True,reports=reports,portable=portable,coreCounts=counts,objectReuse=reuse,entries=len(entries),archive=archive.name,
        archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in sorted(entries.items())},transcodedLogs=transcoded,
        txCasesPerCompiler=23808,rxCasesPerCompiler=23808,unaryCasesPerCompiler=12582912,usartNegativeControls=20,unaryNegativeControls=20,
        usartProcesses=56,usartEpochs=112,hardwareSerialProcesses=56,hardwareSerialEpochs=112,originalSdkMainProcesses=56,originalSdkMainEpochs=112,
        usartContracts=2,usartContractEpochs=4,priorCoreEpochs=816,coreScenarios=596,
        coreBuildFresh=False,executionsReused=0,fullPriorTimerMatricesRepeated=False,fullImmediateAdcMatrixRepeated=True,compilerJobs=2,testsSequential=True,originalFirmwareUnchanged=True,frameworkState=gates,
        originalSerialLibraryAcceptedForUno=True,originalSerialLibraryExecutedOnLeonardo=False,unoSdkMainAcceptedForDigitalFixture=True,fullFrameworkCertified=False,physicalTimingCertified=False,
        performanceGainDemonstrated=False,independentProductDistributionAccepted=False,binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
