"""Collect textual compiler/per-phase IRQ evidence without SDK bodies or PC logs.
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
    for name in ('benchmark','profile','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);entries={};reports={};encodings=[]
    def add(file,name):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log',file
            encodings.append(dict(entry=name,originalSha256=sha(file),originalEncoding='cp1252',archiveEncoding='utf-8'))
            raw=raw.decode('cp1252').encode('utf-8')
        if name in entries:assert entries[name]==raw,name
        entries[name]=raw
    for label in ('benchmark','profile'):
        path=getattr(a,label).resolve();r=json.loads(path.read_text(encoding='utf-8'));assert r['passed']
        if label=='benchmark':assert len(r['rows'])==28
        else:assert len(r['results'])==6 and r['nativeUnitsRebuilt']==4
        for group in ('inputs','protected','generated','artifacts'):
            for file,digest in r.get(group,{}).items():assert sha(file)==digest,file
        reports[label]=dict(path=str(path),sha256=sha(path));add(path,label+'/report.json');add(path.parent/'commands.json',label+'/commands.json')
        for command in r['commands']:
            log=path.parent/command['log'];assert sha(log)==command['logSha256'];add(log,label+'/'+log.name)
        add(path.parent/'runs.json',label+'/runs.json')
        for file in r['inputs']:
            source=Path(file)
            if source.is_relative_to(ROOT) and source.suffix in {'.py','.cpp','.c','.h','.hpp'}:
                add(source,'source/'+source.relative_to(ROOT).as_posix())
        for file,digest in r.get('generated',{}).items():
            source=Path(file);assert source.is_relative_to(path.parent)
            add(source,label+'/generated/'+source.relative_to(path.parent).as_posix())
        if label=='benchmark':
            native=path.parent/'native-reference.json';verify(json.loads(native.read_text(encoding='utf-8')))
            add(native,'benchmark/native-reference.json')
            for name in ('power-before.json','power-after.json','runner.py','core_checked_irq_bench.cpp'):add(path.parent/name,'benchmark/'+name)
    add(__file__,'source/engine/integration/qemu-static/collect_irq_compilers_preparation.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(n)==raw for n,raw in entries.items())
        assert all(Path(n).suffix.lower() not in {'.dll','.exe','.elf','.obj','.o','.lib','.csv','.png','.jpg'} for n in z.namelist())
    save(out/'manifesto.json',dict(passed=True,reports=reports,entries=len(entries),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(entries.items())},transcodedLogs=encodings,
        compilerWindows=28,diagnosticProcesses=6,compilerJobs=1,testsSequential=True,productionChanged=False,grantsChanged=False,
        acceptedProviderUnchanged=True,binariesIncluded=False,sdkBodiesIncluded=False,privatePcLogsIncluded=False,
        historicalRegressionResolved=False,globalSpeedAcceptance=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
