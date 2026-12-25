"""Archive Timer2 source, controls, Core build graphs and circuit results.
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
    for label in ('engine','controls','core'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));assert r['passed']
        for group in ('inputs','tools','protected','artifacts'):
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
                assert m and int(m[1])==79;portable[c]=79
            add(path.parent/'project/CMakeLists.txt','engine/project/CMakeLists.txt')
        elif label=='controls':
            assert r['controls']==16
            for c in ('gcc','msvc'):assert 'waveformCases=62720 deadlines=8960 domainPartitions=8960' in (path.parent/(c+'-positive.log')).read_text()
            for f in r['artifacts']:
                f=Path(f)
                if f.suffix=='.c':add(f,'controls/mutants/'+f.relative_to(path.parent).as_posix())
        else:
            counts=r['counts'];assert counts==dict(timer1=24,timer3=24,contract=4,timer3contract=2,timer2contract=2,timer0=16,gpio=4,clock=60,ctor=8,timer2=168,framework=4)
            assert not r['coreBuildFresh'] and not r['executionsReused'] and not r['frameworkStartupAccepted'];gates=r['frameworkAfter']
            for c in ('gcc','msvc'):
                file=path.parent/c/'build-state.json';s=json.loads(file.read_text());assert s['adapterRebuilt'] and s['modelAdded'] and s['clientsBuiltByCMake']
                assert any(f.endswith('timer2.c.obj') for f in s['objects']) and any('CheckedAvrTimer2ContractTest.cpp.obj' in f for f in s['objects'])
                old=Path(s['referenceBuild']);build=Path(s['path']);same=sum((build/Path(f).relative_to(old)).is_file() and sha(build/Path(f).relative_to(old))==h for f,h in s['before'].items())
                assert same==s['unchangedObjects'];reuse[c]=dict(objects=len(s['objects']),referenceObjects=len(s['before']),unchanged=same)
                add(file,'core/'+c+'/build-state.json');add(build/'compile_commands.json','core/'+c+'/compile_commands.json')
            for change in r['sourceDelta']:
                f=Path(change['snapshot']);assert sha(f)==change['before'];add(f,'reference/'+Path(change['path']).relative_to(ROOT).as_posix())
            add(path.parent/'runs.json','core/runs.json')
            for f in (path.parent/'source').rglob('*'):
                if f.is_file() and f.suffix in suffixes:add(f,'source/'+f.relative_to(path.parent/'source').as_posix())
    for i,directory in enumerate(a.history):
        for name in ('commands.json','failure.json','report.json'):
            f=directory/name
            if f.is_file():add(f,'history/'+str(i)+'/'+name)
        for f in directory.glob('*.log'):add(f,'history/'+str(i)+'/'+f.name)
        for f in (directory/'source-before-fix').rglob('*'):
            if f.is_file():add(f,'history/'+str(i)+'/source-before-fix/'+f.relative_to(directory/'source-before-fix').as_posix())
        for f in directory.glob('*/*.c'):add(f,'history/'+str(i)+'/'+f.relative_to(directory).as_posix())
    add(__file__,'source/engine/integration/qemu-static/collect_avr_timer2.py')
    assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.bin','.lqchip','.obj','.o','.a','.lib','.csv','.png','.jpg'} for n in entries)
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
    save(out/'manifesto.json',dict(passed=True,reports=reports,portable=portable,coreCounts=counts,objectReuse=reuse,entries=len(entries),archive=archive.name,
        archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in sorted(entries.items())},transcodedLogs=transcoded,
        waveformCasesPerCompiler=62720,deadlineCasesPerCompiler=8960,domainPartitionsPerCompiler=8960,modelNegativeControls=16,
        timer2Processes=168,timer2Epochs=336,regressionEpochs=272,coreScenarios=316,coreBuildFresh=False,executionsReused=0,
        fullPriorTimer1MatrixRepeated=False,fullPriorTimer3MatrixRepeated=False,compilerJobs=2,testsSequential=True,originalFirmwareUnchanged=True,frameworkAfter=gates,
        frameworkStartupAccepted=False,physicalTimingCertified=False,performanceGainDemonstrated=False,independentProductDistributionAccepted=False,
        binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
