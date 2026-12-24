"""Collect textual monitor/editor evidence without SDKs, binaries or PC logs.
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
    for key in ('campaign','ip','control','control-source','output'):p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--failure',type=Path,action='append',default=[])
    p.add_argument('--legacy-monitor',type=Path)
    p.add_argument('--format-proof',type=Path)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    entries={};encodings=[];reports={};history={}
    formatting=json.loads(a.format_proof.read_text(encoding='utf-8')) if a.format_proof else None
    if formatting:
        assert formatting['passed'] and not formatting['runtimeCodeChanged'] and formatting['kind']=='CRLF to LF only'
        old=Path(formatting['snapshot']).read_bytes();new=Path(formatting['source']).read_bytes()
        assert old.replace(b'\r\n',b'\n')==new and sha(formatting['snapshot'])==formatting['beforeSha256'] and sha(formatting['source'])==formatting['afterSha256']

    def add(path,name):
        raw=Path(path).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(path).suffix=='.log',path
            encodings.append(dict(entry=name,originalSha256=sha(path),originalEncoding='cp1252',archiveEncoding='utf-8'))
            raw=raw.decode('cp1252').encode('utf-8')
        assert name not in entries,name;entries[name]=raw

    for label in (['campaign','ip']+(['legacy_monitor'] if a.legacy_monitor else [])):
        report_path=getattr(a,label).resolve();report=json.loads(report_path.read_text(encoding='utf-8'));assert report['passed']
        if label=='campaign':assert not report['smoke']
        reports[label]=dict(path=str(report_path),sha256=sha(report_path))
        for group in ('inputs','protected','artifacts'):
            for path,digest in report.get(group,{}).items():
                if sha(path)!=digest:
                    assert label=='campaign' and group=='inputs' and formatting and path==formatting['source'] and digest==formatting['beforeSha256'],path
        add(report_path,label+'/report.json');add(report_path.parent/'commands.json',label+'/commands.json')
        if label=='legacy_monitor':add(report_path.parent/'replay.py',label+'/replay.py')
        for command in report['commands']:
            log=report_path.parent/command['log'];assert sha(log)==command['logSha256'];add(log,label+'/'+log.name)
        for path in report['inputs']:
            source=Path(path)
            if source.is_relative_to(ROOT) and source.suffix.lower() in {'.c','.cpp','.h','.hpp','.ts','.py','.cjs','.json','.xml','.txt','.md','.st','.xsd','.css','.html'}:
                name='source/'+source.relative_to(ROOT).as_posix()
                if name not in entries:add(source,name)
        if label=='campaign':
            for command in report['commands']:
                if command['name'].startswith('editor-'):
                    for suffix in ('-state.json','-messages.json'):
                        path=report_path.parent/(command['name']+suffix);add(path,label+'/'+path.name)
            browser=report_path.parent/'browser/report.json';add(browser,'campaign/browser/report.json')
            for path in (report_path.parent/'baseline source').rglob('*'):
                if path.is_file():add(path,'history/baseline/'+path.relative_to(report_path.parent/'baseline source').as_posix())
    control=json.loads(a.control.read_text(encoding='utf-8'));assert control['passed'] and control['expectedFailure'] and control['returncode']==1
    if formatting:
        campaign=json.loads(a.campaign.read_text(encoding='utf-8'))
        for row in formatting['rows']:
            before=Path(campaign['ts'])/row['path'];after=a.format_proof.parent/'ts'/row['path']
            assert sha(before)==sha(after)==row['sha256']
        assert len(formatting['rows'])==formatting['javascriptFilesEqual']==449
        for name in ('report.json','commands.json','compile.log','state-before.ts'):add(a.format_proof.parent/name,'history/source-format/'+name)
    for path,digest in control['inputs'].items():
        if sha(path)!=digest:
            assert Path(path)==ROOT/'extension/src/mcu/mcuCommands.ts' and sha(a.control_source)==digest,path
            history[path]=dict(sha256=digest,snapshot=str(a.control_source.resolve()));add(a.control_source,'history/drain-control/mcuCommands-before.ts')
        else:add(path,'history/drain-control/'+Path(path).name)
    add(a.control,'history/drain-control/report.json');add(a.control.parent/'negative.log','history/drain-control/negative.log')
    assert sha(a.control.parent/'negative.log')==control['logSha256']
    for index,directory in enumerate(a.failure):
        prefix='history/failure-'+str(index)+'/'
        for name in ('commands.json','build-phase.json','diagnostic-native.log','diagnostic-native-command.json'):
            path=directory/name
            if path.is_file():add(path,prefix+name)
        command_path=directory/'commands.json'
        if command_path.is_file():
            for command in json.loads(command_path.read_text(encoding='utf-8')):
                log=directory/command['log'];assert sha(log)==command['logSha256'];add(log,prefix+log.name)
        for relative in ('extension/src/mcu/mcuCommands.ts','extension/src/mcu/checkedSam3xEditor.realCore.test.ts',
            'extension/src/core/coreLifecycle.ts','engine/integration/qemu-static/test_sam3x_uart_monitor.py'):
            path=directory/'source'/relative
            if path.is_file():add(path,prefix+'source/'+relative)
    add(__file__,'source/engine/integration/qemu-static/collect_sam3x_uart_monitor.py')
    archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(entries.items()):
            info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and all(z.read(name)==raw for name,raw in entries.items())
    campaign=json.loads(a.campaign.read_text(encoding='utf-8'))
    save(out/'manifesto.json',dict(passed=True,entries=len(entries),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in sorted(entries.items())},reports=reports,
        controlSourceHistory=history,transcodedLogs=encodings,processes=len(campaign['runs'])+1,epochs=sum(r['epochs'] for r in campaign['runs']),
        sourceFormatting=({key:formatting[key] for key in ('source','beforeSha256','afterSha256','javascriptFilesEqual','runtimeCodeChanged')} if formatting else None),
        compilerJobs=2,testsSequential=True,receiveInjectionAccepted=False,fullDueBoardAccepted=False,fullAuditComplete=False,
        binariesIncluded=False,sdkBodiesIncluded=False,imagesIncluded=False,privatePcLogsIncluded=False))
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
