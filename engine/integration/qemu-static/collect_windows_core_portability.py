"""Publish textual Windows portability evidence without toolchain/SDK bodies.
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
    p.add_argument('--report',type=Path,action='append',required=True)
    p.add_argument('--history',type=Path,action='append',default=[])
    p.add_argument('--seh-history',type=Path,action='append',default=[])
    p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);entries={};reports=[];encodings=[]
    suffixes={'.c','.cpp','.h','.hpp','.cmake','.txt','.json','.xml','.py','.cjs','.xsd'}

    def add(path,name):
        raw=Path(path).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(path).suffix=='.log',path
            encodings.append(dict(entry=name,originalSha256=sha(path),originalEncoding='cp1252',archiveEncoding='utf-8'))
            raw=raw.decode('cp1252').encode('utf-8')
        assert name not in entries,name;entries[name]=raw

    def commands(directory,prefix):
        file=directory/'commands.json';add(file,prefix+'commands.json')
        for c in json.loads(file.read_text(encoding='utf-8')):
            log=directory/c['log'];assert sha(log)==c['logSha256'],log;add(log,prefix+log.name)

    for index,path in enumerate(a.report):
        r=json.loads(path.read_text(encoding='utf-8'));assert r['passed'];prefix='accepted/'+str(index)+'/'
        for group in ('inputs','protected','artifacts'):
            for f,digest in r.get(group,{}).items():assert sha(f)==digest,f
        reports.append(dict(path=str(path.resolve()),sha256=sha(path),compiler=r.get('compiler'),variants=r.get('variants')))
        add(path,prefix+'report.json');commands(path.parent,prefix)
        state=path.parent/'build-state.json'
        if state.is_file():
            for f,digest in json.loads(state.read_text(encoding='utf-8'))['objects'].items():assert sha(f)==digest,f
            add(state,prefix+'build-state.json')
        for f in r['inputs']:
            f=Path(f)
            if f.is_relative_to(ROOT) and f.suffix.lower() in suffixes:
                name='source/'+f.relative_to(ROOT).as_posix()
                if name not in entries:add(f,name)
        for filename in ('windows_core_ipc.cjs','replay.py'):
            f=path.parent/filename
            if f.is_file():add(f,prefix+filename)
    for index,directory in enumerate(a.history):
        prefix='history/'+str(index)+'/'
        state=json.loads((directory/'build-state.json').read_text(encoding='utf-8'))
        for group in ('objects','protected'):
            for f,digest in state.get(group,{}).items():assert sha(f)==digest,f
        add(directory/'build-state.json',prefix+'build-state.json');commands(directory,prefix)
        for f,digest in state['inputs'].items():
            f=Path(f)
            if f.is_relative_to(ROOT) and sha(f)!=digest:
                snapshot=directory/'source'/f.relative_to(ROOT);assert sha(snapshot)==digest,f
                add(snapshot,prefix+'source/'+f.relative_to(ROOT).as_posix())
    for index,directory in enumerate(a.seh_history):
        prefix='history/seh-'+str(index)+'/'
        commands(directory,prefix)
        for f in (directory/'source').rglob('*'):
            if f.is_file():add(f,prefix+'source/'+f.relative_to(directory/'source').as_posix())
    add(__file__,'source/engine/integration/qemu-static/collect_windows_core_portability.py')
    helper=ROOT/'engine/integration/qemu-static/import_windows_core_baseline.py'
    add(helper,'source/engine/integration/qemu-static/import_windows_core_baseline.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(name)==raw for name,raw in entries.items())
        assert all(Path(n).suffix.lower() not in {'.exe','.dll','.obj','.o','.lib','.elf','.png','.jpg','.csv'} for n in z.namelist())
    save(out/'manifesto.json',dict(passed=True,reports=reports,entries=len(entries),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(entries.items())},transcodedLogs=encodings,
        compilerJobs=2,testsSequential=True,binariesIncluded=False,sdkBodiesIncluded=False,toolchainBodiesIncluded=False,
        privatePcLogsIncluded=False,cleanMachineReproduction=False,nativeProviderRebuilt=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
