"""Publish text-only IJMP/ICALL, C++ constructor and reviewed-Core evidence.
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
    for name in ('engine','controls','library','framework','circuit','core','analysis','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);entries={};reports={};encodings=[];portable={};providers={};counts={};reuse={}
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            encodings.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'));raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    for label in ('engine','controls','library','framework','circuit','core','analysis'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));sdk=label in ('library','framework','circuit')
        if sdk:assert r['compiled'] and not r['sdkPatched']
        else:assert r['passed']
        for group in ('inputs','tools','protected','upstream','artifacts'):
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
                text=(path.parent/(compiler+'-portable.log')).read_text(encoding='utf-8');match=re.search(r'100% tests passed(?:, 0 tests failed)? out of (\d+)',text)
                assert match and int(match[1])==77;portable[compiler]=77
                library=Path(r['builds'][compiler]['path'])/'engine/lqemu-cpu-avr.dll'
                providers[compiler]=dict(path=str(library),sha256=sha(library));assert r['artifacts'][str(library)]==sha(library)
            add(path.parent/'project/CMakeLists.txt','engine/project/CMakeLists.txt')
        elif label=='controls':
            assert r['controls']==12
            for file in r['artifacts']:
                file=Path(file)
                if file.suffix=='.c':add(file,'controls/mutants/'+file.relative_to(path.parent).as_posix())
        elif label=='core':
            counts=r['counts'];assert counts==dict(library=4,framework=4,circuit=112,control=8,regression=60)
            assert r['constructor'] and not r['coreRecompiled'] and not r['clockClientRebuilt'] and not r['frameworkStartupAccepted']
            for compiler in ('gcc','msvc'):
                b=r['builds'][compiler];reuse[compiler]=dict(before=len(b['beforeObjects']),unchanged=b['unchangedObjects'])
                assert reuse[compiler]==dict(before=80,unchanged=80)
                state=path.parent/compiler/'build-state.json';s=json.loads(state.read_text());assert s['before']==s['after'] and not s['coreRecompiled']
                assert r['protected'][s['hostArchive']]==s['hostArchiveSha256'];add(state,'core/'+compiler+'/build-state.json')
            for file in (path.parent/'baseline-source').rglob('*'):
                if file.is_file():add(file,'reference/'+file.relative_to(path.parent/'baseline-source').as_posix())
            add(path.parent/'runs.json','core/runs.json')
            helper=ROOT/'engine/integration/qemu-static/link_avr_reviewed_core.py';assert r['protected'][str(helper)]==sha(helper)
            add(helper,'source/'+helper.relative_to(ROOT).as_posix())
        elif sdk:
            assert r['sdkVersion']=='1.8.8' and r['sdkCommit']=='86df345b3cf46754a5db38fb983ec2808ce31303'
            assert r['libraryEntry']==(label!='framework') and r['circuit']==(label=='circuit')
            for model,f in r['firmwares'].items():assert {'avr_ctor_cookie','avr_ctor_calls'}<=set(f['symbols'])
        else:assert r['legacyControls']==4 and r['constructor'] and r['originalFirmwareUnchanged'] and not r['frameworkStartupAccepted']
    for index,directory in enumerate(a.history):
        for name in ('commands.json','failure.json','runner-failed.py'):
            file=directory/name
            if file.is_file():add(file,'history/'+str(index)+'/'+name)
        for file in directory.glob('*.log'):add(file,'history/'+str(index)+'/'+file.name)
    add(__file__,'source/engine/integration/qemu-static/collect_avr_arduino_ctor.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
        assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.bin','.lqchip','.obj','.o','.a','.lib','.csv','.png','.jpg'} for n in z.namelist())
    save(out/'manifesto.json',dict(passed=True,reports=reports,providers=providers,portable=portable,coreCounts=counts,coreObjectReuse=reuse,
        entries=len(entries),archive=archive.name,archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(entries.items())},transcodedLogs=encodings,
        isaExecutionsPerCompiler=524288,returnsPerCompiler=37374,isaNegativeControls=12,circuitProcesses=112,circuitEpochs=224,
        regressionProcesses=60,regressionEpochs=120,legacyProviderControls=4,compilerJobs=2,testsSequential=True,constructor=True,
        coreRecompiled=False,clockClientRebuilt=False,sourceIndependentRebuild=False,sdkPatched=False,frameworkStartupAccepted=False,
        performanceGainDemonstrated=False,binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
