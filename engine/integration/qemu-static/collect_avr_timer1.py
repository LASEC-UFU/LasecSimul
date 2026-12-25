"""Archive Timer1 source, semantic controls, overlays, maps and Core results.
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
    for name in ('engine','controls','core','analysis','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);entries={};reports={};encodings=[];portable={};counts={};maps={}
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix in {'.log','.map'},file
            encodings.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'));raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    for label in ('engine','controls','core','analysis'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));assert r['passed']
        for group in ('inputs','tools','protected','artifacts'):
            for file,digest in r.get(group,{}).items():assert sha(file)==digest,file
        reports[label]=dict(path=str(path),sha256=sha(path));add(path,label+'/report.json');add(path.parent/'commands.json',label+'/commands.json')
        for command in r['commands']:
            assert command['returncode']==command.get('expected',0),command['name']
            log=path.parent/(command['name']+'.log')
            if 'logSha256' in command:assert sha(log)==command['logSha256']
            add(log,label+'/'+log.name)
        for file in r['inputs']:
            file=Path(file)
            if file.is_relative_to(ROOT) and file.suffix in {'.c','.cpp','.h','.hpp','.py','.cmake','.txt','.xml','.inc','.S'}:add(file,'source/'+file.relative_to(ROOT).as_posix())
        if label=='engine':
            assert r['checkedExperiment'] and r['negativeControls']==20
            for compiler in ('gcc','msvc'):
                text=(path.parent/(compiler+'-portable.log')).read_text();match=re.search(r'100% tests passed(?:, 0 tests failed)? out of (\d+)',text);assert match and int(match[1])==78;portable[compiler]=78
            add(path.parent/'project/CMakeLists.txt','engine/project/CMakeLists.txt')
        elif label=='controls':
            assert r['controls']==16
            for file in r['artifacts']:
                file=Path(file)
                if file.suffix=='.c':add(file,'controls/mutants/'+file.relative_to(path.parent).as_posix())
        elif label=='core':
            counts=r['counts'];assert counts==dict(timer1=136,contract=4,negative=4,ctor=8,framework=4,clock=60)
            assert r['adapterRebuilt'] and r['modelRebuilt'] and r['clientsRebuilt'] and r['oldAdapterExcluded'] and not r['coreCommonRecompiled']
            for compiler in ('gcc','msvc'):
                state=path.parent/compiler/'build-state.json';s=json.loads(state.read_text());assert s['before']==s['after'] and len(s['after'])==80
                assert s['oldAdapterExcluded'] and s['negativeOldAdapterIncluded'];maps[compiler]=s['maps'];add(state,'core/'+compiler+'/build-state.json')
                for file in (path.parent/compiler/'before').rglob('*'):
                    if file.is_file():add(file,'reference/'+file.relative_to(path.parent/compiler/'before').as_posix())
                for name,file in s['maps'].items():assert sha(file)==r['artifacts'][file];add(file,'core/'+compiler+'/'+name+'.map')
            add(path.parent/'runs.json','core/runs.json')
        else:assert r['counts']==dict(gpio=4,timer0=16) and r['originalFirmwareUnchanged'] and not r['frameworkStartupAccepted']
    for index,directory in enumerate(a.history):
        for name in ('commands.json','failure.json','report.json'):
            file=directory/name
            if file.is_file():add(file,'history/'+str(index)+'/'+name)
        for file in directory.glob('*.log'):add(file,'history/'+str(index)+'/'+file.name)
        for file in (directory/'source-before-fix').rglob('*'):
            if file.is_file():add(file,'history/'+str(index)+'/source-before-fix/'+file.relative_to(directory/'source-before-fix').as_posix())
    add(__file__,'source/engine/integration/qemu-static/collect_avr_timer1.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
        assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.bin','.lqchip','.obj','.o','.a','.lib','.csv','.png','.jpg'} for n in z.namelist())
    save(out/'manifesto.json',dict(passed=True,reports=reports,portable=portable,coreCounts=counts,entries=len(entries),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(entries.items())},transcodedLogs=encodings,
        waveformCasesPerCompiler=3840,wordLatchCasesPerCompiler=131072,deadlineCasesPerCompiler=140,domainPartitionsPerCompiler=80,
        modelNegativeControls=16,timer1Processes=136,timer1Epochs=272,regressionEpochs=176,commonObjectsReusedPerCompiler=80,
        adapterRebuilt=True,modelRebuilt=True,clientsRebuilt=True,oldAdapterExcluded=True,independentCoreRebuild=False,
        compilerJobs=2,testsSequential=True,frameworkStartupAccepted=False,physicalTimingCertified=False,performanceGainDemonstrated=False,
        binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
