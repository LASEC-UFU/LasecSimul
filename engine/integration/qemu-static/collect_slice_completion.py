"""Archive the private ARM completion experiment without binary/SDK payloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--report',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);path=a.report.resolve();r=json.loads(path.read_text());assert r['passed'] and len(r['runs'])==28
    entries={};encodings=[]
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            encodings.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'))
            raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    for group in ('inputs','generated','artifacts'):
        for file,digest in r[group].items():assert sha(file)==digest,file
    add(path,'experiment/report.json');add(path.parent/'runs.json','experiment/runs.json');add(path.parent/'commands.json','experiment/commands.json')
    for command in r['commands']:
        log=path.parent/command['log'];assert sha(log)==command['logSha256'];add(log,'experiment/'+log.name)
    for file in r['inputs']:
        file=Path(file)
        if file.is_relative_to(ROOT) and file.suffix in {'.py','.c','.cpp','.h','.hpp'}:add(file,'source/'+file.relative_to(ROOT).as_posix())
    for file in r['generated']:
        file=Path(file);assert file.is_relative_to(path.parent);add(file,'candidate/'+file.relative_to(path.parent).as_posix())
    native=next(Path(f) for f in r['inputs'] if Path(f).name=='native-reference.json')
    verify(json.loads(native.read_text()));add(native,'reference/native.json')
    add(__file__,'source/engine/integration/qemu-static/collect_slice_completion.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
        assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.obj','.o','.lib','.csv','.png','.jpg'} for n in z.namelist())
    save(out/'manifesto.json',dict(passed=True,report=dict(path=str(path),sha256=sha(path)),entries=len(entries),archive=archive.name,
        archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(entries.items())},transcodedLogs=encodings,
        irqPairs=14,nativeUnitsRebuilt=3,nativeUnitsReused=913,compilerJobs=1,testsSequential=True,productionChanged=False,
        fullNativeRebuild=False,fullCorpusPassed=False,performanceGainDemonstrated=False,promoted=False,grantsChanged=False,
        binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
