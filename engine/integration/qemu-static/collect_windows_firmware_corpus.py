"""Publish firmware/circuit cross-compiler evidence, excluding binary payloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('gcc','msvc','analysis','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);entries={};reports={};encodings=[]
    suffixes={'.c','.cpp','.h','.hpp','.cmake','.py','.cjs','.json','.xml','.txt','.md','.xsd','.inc','.S'}
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            encodings.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'))
            raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    def command_logs(directory,prefix):
        path=directory/'commands.json'
        if not path.is_file():return
        add(path,prefix+'commands.json')
        for command in json.loads(path.read_text(encoding='utf-8')):
            log=directory/command['log'];assert sha(log)==command['logSha256'];add(log,prefix+log.name)
    analysis=json.loads(a.analysis.read_text(encoding='utf-8'))
    assert analysis['passed'] and analysis['crossCompilerEqual'] and len(analysis['rows'])==262
    for label in ('gcc','msvc','analysis'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));assert r['passed']
        if label!='analysis':assert not r['smoke'] and len(r['runs'])==131
        for group in ('inputs','protected','artifacts'):
            for name,digest in r.get(group,{}).items():assert sha(name)==digest,name
        reports[label]=dict(path=str(path),sha256=sha(path));add(path,label+'/report.json');command_logs(path.parent,label+'/')
        if label!='analysis':
            for name in ('build-state.json','corpus.json','runs.json'):add(path.parent/name,label+'/'+name)
            for f in (path.parent/'reference').glob('*.log'):add(f,'reference/'+f.name)
            add(path.parent/'baseline-CMakeLists.txt',label+'/baseline-CMakeLists.txt')
        for name in r['inputs']:
            file=Path(name)
            if file.is_relative_to(ROOT) and file.suffix in suffixes:add(file,'source/'+file.relative_to(ROOT).as_posix())
    for index,directory in enumerate(a.history):
        prefix='history/'+str(index)+'/'
        command_logs(directory,prefix)
        for name in ('report.json','build-state.json','failure.json','runner-before-alias.py','runner-before-kind.py','runner-failed.py'):
            path=directory/name
            if path.is_file():add(path,prefix+name)
    add(__file__,'source/engine/integration/qemu-static/collect_windows_firmware_corpus.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(name)==raw for name,raw in entries.items())
        assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.lqchip','.obj','.o','.lib','.csv','.png','.jpg'} for n in z.namelist())
    save(out/'manifesto.json',dict(passed=True,reports=reports,entries=len(entries),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(entries.items())},transcodedLogs=encodings,
        processes=262,crossCompilerEqual=True,oracleSourcesEqual=True,compilerJobs=2,testsSequential=True,
        nativeProvidersRebuilt=False,binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,
        physicalBoardAcceptance=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
