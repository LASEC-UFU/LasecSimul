"""Collect textual queue/storage evidence; exclude binaries, SDK bodies and PC logs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('campaign','contract','output'):
        p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[])
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    entries={};encodings=[];reports={}
    suffixes={'.c','.cpp','.h','.hpp','.ts','.py','.cjs','.json','.xml','.txt','.md','.st','.xsd','.css','.html'}

    def add(path,name):
        raw=Path(path).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(path).suffix=='.log',path
            encodings.append(dict(entry=name,originalSha256=sha(path),originalEncoding='cp1252',archiveEncoding='utf-8'))
            raw=raw.decode('cp1252').encode('utf-8')
        assert name not in entries,name
        entries[name]=raw

    def logs(directory,prefix,commands):
        for command in commands:
            path=directory/command['log'];assert sha(path)==command['logSha256'],path
            add(path,prefix+path.name)

    campaign=None
    for label in ('campaign','contract'):
        path=getattr(a,label).resolve();report=json.loads(path.read_text(encoding='utf-8'));assert report['passed']
        if label=='campaign':
            campaign=report;assert not report['smoke'] and report['processes']==32 and report['epochs']==54
        for group in ('inputs','protected','artifacts'):
            for source,digest in report.get(group,{}).items():assert sha(source)==digest,source
        reports[label]=dict(path=str(path),sha256=sha(path))
        add(path,label+'/report.json');add(path.parent/'commands.json',label+'/commands.json')
        logs(path.parent,label+'/',report['commands'])
        for source in report['inputs']:
            source=Path(source)
            if source.is_relative_to(ROOT) and source.suffix.lower() in suffixes:
                name='source/'+source.relative_to(ROOT).as_posix()
                if name not in entries:add(source,name)
        if label=='campaign':
            for state in path.parent.glob('replay-editor-*-*.json'):add(state,'campaign/'+state.name)
            add(path.parent/'browser/report.json','campaign/browser/report.json')
            add(path.parent/'build-phase.json','campaign/build-phase.json')
            for source in (path.parent/'baseline source').rglob('*'):
                if source.is_file():add(source,'history/baseline/'+source.relative_to(path.parent/'baseline source').as_posix())
        else:
            add(path.parent/'runs.json','contract/runs.json')
            for run in report['runs']:
                log=path.parent/(run['compiler']+'-terminated.log');assert sha(log)==run['terminationLogSha256']
                add(log,'contract/'+log.name)
    for index,directory in enumerate(a.history):
        prefix='history/phase-'+str(index)+'/'
        for name in ('commands.json','runs.json','build-phase.json','report.json'):
            path=directory/name
            if path.is_file():add(path,prefix+name)
        commands=directory/'commands.json'
        if commands.is_file():logs(directory,prefix,json.loads(commands.read_text(encoding='utf-8')))
        for source in (directory/'source').rglob('*'):
            if source.is_file() and source.suffix.lower() in suffixes:
                add(source,prefix+'source/'+source.relative_to(directory/'source').as_posix())
    add(__file__,'source/engine/integration/qemu-static/collect_sam3x_monitor_spool.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(name)==raw for name,raw in entries.items())
    save(out/'manifesto.json',dict(passed=True,entries=len(entries),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in sorted(entries.items())},reports=reports,
        transcodedLogs=encodings,processes=campaign['processes'],epochs=campaign['epochs'],compilerJobs=2,testsSequential=True,
        corePayloadBytesPerDirection=32768,powerLossDurability=False,fullLosslessEndToEnd=False,fullAuditComplete=False,
        binariesIncluded=False,sdkBodiesIncluded=False,imagesIncluded=False,privatePcLogsIncluded=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
