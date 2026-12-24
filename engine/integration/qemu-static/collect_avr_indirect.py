"""Archive AVRe indirect ISA, own C and Core loader evidence as text only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('engine','controls','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[])
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    entries={};reports={};encodings=[];portable={};providers={};reuse={};fresh_history=0
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            encodings.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'))
            raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    for label in ('engine','controls'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));assert r['passed']
        for group in ('inputs','tools','artifacts'):
            for file,digest in r.get(group,{}).items():assert sha(file)==digest,file
        reports[label]=dict(path=str(path),sha256=sha(path));add(path,label+'/report.json')
        add(path.parent/'commands.json',label+'/commands.json')
        for command in r['commands']:
            assert command['returncode']==command['expected'],command['name']
            log=path.parent/(command['name']+'.log')
            if 'logSha256' in command:assert sha(log)==command['logSha256'],log
            add(log,label+'/'+log.name)
        for file in r['inputs']:
            file=Path(file)
            if file.is_relative_to(ROOT):add(file,'source/'+file.relative_to(ROOT).as_posix())
        if label=='engine':
            assert r['checkedExperiment'] and r['checkedIndirectExecutions']==38912 and r['negativeControls']==20
            for compiler in ('gcc','msvc'):
                text=(path.parent/(compiler+'-portable.log')).read_text(encoding='utf-8')
                match=re.search(r'100% tests passed(?:, 0 tests failed)? out of (\d+)',text);assert match,compiler
                portable[compiler]=int(match[1]);assert portable[compiler]>=67
                library=Path(r['builds'][compiler]['path'])/'engine/lqemu-cpu-avr.dll'
                providers[compiler]=dict(path=str(library),sha256=sha(library));assert r['artifacts'][str(library)]==sha(library)
                build=r['builds'][compiler]
                reuse[compiler]=dict(reused=build['reused'],before=len(build['beforeObjects']),unchanged=build['unchangedObjects'])
            add(path.parent/'project/CMakeLists.txt','engine/project/CMakeLists.txt')
        else:
            assert r['controls']==14
            for file in r['artifacts']:
                file=Path(file)
                if file.suffix=='.c':add(file,'controls/mutants/'+file.relative_to(path.parent).as_posix())
    for index,directory in enumerate(a.history):
        prefix='history/'+str(index)+'/'
        history_report=directory/'report.json'
        if history_report.is_file():
            previous=json.loads(history_report.read_text(encoding='utf-8'));assert previous['passed']
            for group in ('inputs','tools','artifacts'):
                for file,digest in previous.get(group,{}).items():
                    actual=Path(file)
                    if group=='inputs' and actual==ROOT/'engine/tests/avr_indirect_test.c':actual=directory/'source-before-warning/avr_indirect_test.c'
                    assert sha(actual)==digest,actual
            fresh_history+=sum(not b['reused'] for b in previous.get('builds',{}).values())
        for name in ('report.json','commands.json','inputs.json'):
            file=directory/name
            if file.is_file():add(file,prefix+file.name)
        for file in directory.glob('*.log'):add(file,prefix+file.name)
        for file in (directory/'source-before-warning').glob('*'):add(file,prefix+'source-before-warning/'+file.name)
    add(__file__,'source/engine/integration/qemu-static/collect_avr_indirect.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
        assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.bin','.lqchip','.obj','.o','.lib','.csv','.png','.jpg'} for n in z.namelist())
    save(out/'manifesto.json',dict(passed=True,reports=reports,providers=providers,portable=portable,reuse=reuse,freshHistoricalBuilds=fresh_history,
        entries=len(entries),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(entries.items())},transcodedLogs=encodings,
        isaExecutionsPerCompiler=3551616,isaRefusalsPerCompiler=2908524,isaNegativeControls=14,
        coreLoaderCExecutions=38912,compilerJobs=2,testsSequential=True,avrProvidersRebuilt=True,
        nativeArmRebuilt=False,fullCircuitCorpusRerun=False,arduinoFrameworkAcceptance=False,
        performanceGainDemonstrated=False,binariesIncluded=False,sdkBodiesIncluded=False,
        privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
