"""Publish accepted-state gate tests and full-Core graph regression as own text.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import ROOT,sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','main','editor','baseline_editor','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();r=json.loads((a.campaign/'report.json').read_text(encoding='utf-8'))
    main=json.loads(a.main.read_text(encoding='utf-8'));editor=json.loads(a.editor.read_text(encoding='utf-8'));old=json.loads(a.baseline_editor.read_text(encoding='utf-8'))
    assert r['passed'] and r['functionalProcesses']==166 and r['accessNativeProcesses']==24
    assert main['passed'] and main['productionMain'] and editor['passed'] and editor['epochs']==32 and old['passed']
    assert len(r['mutations'])==6 and not r['continuousBatchReservationImplemented']
    for data,groups in ((r,('inputs','generated','artifacts','closures','reusedObjects')),
        (main,('inputs','protected','artifacts')),(editor,('inputs','protected','artifacts')),(old,('artifacts',))):
        for group in groups:
            for file,digest in data.get(group,{}).items():assert sha(file)==digest,file
    key=lambda row:(row['model'],row['rate'],row['compiler'],row['epoch'])
    previous={key(row):row for row in old['histories']};assert len(previous)==32
    for row in editor['histories']:
        for field in ('digitalSha256','analogSha256','transitions','rows'):assert row[field]==previous[key(row)][field],(key(row),field)
    payload={}
    def add(name,file,expected=None):
        if expected:assert sha(file)==expected,file
        data=Path(file).read_bytes();data.decode('utf-8');assert name not in payload and b'\0' not in data;payload[name]=data
    add('reports/campaign.json',a.campaign/'report.json');add('reports/main.json',a.main);add('reports/editor.json',a.editor);add('reports/baseline-editor.json',a.baseline_editor)
    for row in r['commands']:
        if row['name'].startswith(('compile','link')):continue
        add('campaign/logs/'+Path(row['log']).name,row['log'],r['artifacts'][row['log']])
    for file,digest in r['artifacts'].items():
        if Path(file).name.startswith('decoded-trace-') and Path(file).suffix=='.json':add('campaign/traces/'+Path(file).name,file,digest)
    for file in (a.campaign/'source').rglob('*'):
        if file.is_file():
            relative=file.relative_to(a.campaign/'source');canonical=str((ROOT/relative).resolve())
            digest=r['inputs'].get(canonical,r['closures'].get(canonical));assert digest,canonical
            add('source/'+relative.as_posix(),file,digest)
    add('source/engine/integration/qemu-static/'+Path(__file__).name,__file__)
    for file,digest in editor['artifacts'].items():add('editor/'+Path(file).name,file,digest)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    with ZipFile(archive) as z:
        assert not z.testzip()
        for name,data in payload.items():assert z.read(name)==data
    save(a.output/'manifesto.json',dict(passed=True,functionalProcesses=166,accessUnitProcesses=2,accessNativeProcesses=24,mutationProcesses=6,
        mainProductionEntrypoint=True,editorEpochs=32,editorProcesses=18,editorHistoriesEqualBaseline=True,
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        rebuiltObjectsPerCompiler=r['coreObjectsRebuiltPerCompiler'],reusedObjectsPerCompiler=r['coreObjectsReusedPerCompiler'],
        nativeRebuild=False,providerPromoted=False,maxConcurrentCompilerProcesses=2,throughputMeasured=False,
        atomicAcceptanceImplemented=False,continuousBatchReservationImplemented=False,sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
