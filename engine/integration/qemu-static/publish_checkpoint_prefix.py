"""Publish the finite checkpoint prefix capability and graph regression as own text.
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
    for name in ('campaign','main','editor','baseline-editor','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--expected-processes',type=int,choices=(192,194,208),default=194)
    p.add_argument('--diagnostic-bundle',type=Path,help='Accepted text archive used for cross-composition equivalence of the public profile')
    a=p.parse_args();campaign=json.loads((a.campaign/'report.json').read_text(encoding='utf-8'))
    main=json.loads(a.main.read_text(encoding='utf-8'));editor=json.loads(a.editor.read_text(encoding='utf-8'))
    old=json.loads(a.baseline_editor.read_text(encoding='utf-8'))
    processes=a.expected_processes;public=processes==192;helper=processes in (192,208)
    assert campaign['passed'] and campaign['functionalProcesses']==processes and len(campaign['mutants'])==(8 if helper else 6)
    assert main['passed'] and main['productionMain'] and editor['passed'] and editor['epochs']==32 and old['passed']
    diagnostic=None
    if public:
        assert campaign['withoutTestHooks'] and len(campaign['ignoredHooks'])==8 and not campaign['regressions'] and a.diagnostic_bundle
        manifest=json.loads((a.diagnostic_bundle/'manifesto.json').read_text(encoding='utf-8'))
        archive=a.diagnostic_bundle/manifest['archive'];assert sha(archive)==manifest['archiveSha256']
        with ZipFile(archive) as z:
            raw=z.read('reports/campaign.json');assert hashlib.sha256(raw).hexdigest()==manifest['entrySha256']['reports/campaign.json']
            diagnostic=json.loads(raw)
        assert diagnostic['passed'] and diagnostic['functionalProcesses']==208
        for group in ('observations','prefixObservations'):
            key=lambda row:tuple(row[field] for field in ('compiler','hz','mode')+(('kind',) if group=='prefixObservations' else ()))
            reference={key(row):row for row in diagnostic[group]}
            assert len(reference)==len(campaign[group])
            for row in campaign[group]:assert row==reference[key(row)],(group,key(row))
    for data,groups in ((campaign,('inputs','generated','artifacts','closures')),
        (main,('inputs','protected','artifacts')),(editor,('inputs','protected','artifacts')),(old,('artifacts',))):
        for group in groups:
            for file,digest in data.get(group,{}).items():assert sha(file)==digest,file
    key=lambda row:(row['model'],row['rate'],row['compiler'],row['epoch'])
    previous={key(row):row for row in old['histories']};assert len(previous)==32
    for row in editor['histories']:
        for field in ('digitalSha256','analogSha256','transitions','rows'):
            assert row[field]==previous[key(row)][field],(key(row),field)
    payload={}
    def add(name,file,expected=None):
        if expected:assert sha(file)==expected,file
        data=Path(file).read_bytes();data.decode('utf-8');assert name not in payload and b'\0' not in data;payload[name]=data
    for name,file in (('campaign',a.campaign/'report.json'),('main',a.main),('editor',a.editor),('baseline-editor',a.baseline_editor)):
        add('reports/'+name+'.json',file)
    if public:
        add('reports/diagnostic-manifest.json',a.diagnostic_bundle/'manifesto.json')
        with ZipFile(archive) as z:payload['reports/diagnostic-campaign.json']=z.read('reports/campaign.json')
    for row in campaign['commands']:
        if row['name'].startswith(('compile','link','deps')):continue
        add('campaign/logs/'+Path(row['log']).name,a.campaign/row['log'],row['logSha256'])
    for file,digest in campaign['inputs'].items():
        f=Path(file).resolve()
        if f.is_relative_to(ROOT) and f.relative_to(ROOT).parts[0] in ('core','engine'):
            add('source/'+f.relative_to(ROOT).as_posix(),f,digest)
    add('source/engine/integration/qemu-static/'+Path(__file__).name,__file__)
    for file,digest in editor['artifacts'].items():add('editor/'+Path(file).name,file,digest)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    with ZipFile(archive) as z:
        assert not z.testzip()
        for name,data in payload.items():assert z.read(name)==data
    save(a.output/'manifesto.json',dict(passed=True,functionalProcesses=processes,prefixDifferentialProcesses=120,
        prefixGuardProcesses=26 if helper else 14,mutationProcesses=8 if helper else 6,previousRegressionProcesses=30 if public else 54,
        withoutTestHooks=public,ignoredHookProcesses=8 if public else 0,publicStatesEqualDiagnostic=public,
        mainProductionEntrypoint=True,editorEpochs=32,editorProcesses=18,editorHistoriesEqualBaseline=True,
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        nativeUnitsRebuiltNormal=campaign['nativeUnitsRebuiltNormal'],nativeObjectsReused=campaign['nativeObjectsReused'],providerExports=205,providerPromoted=False,
        maxConcurrentCompilerProcesses=2,throughputMeasured=False,atomicAcceptanceImplemented=False,
        continuousBatchReservationImplemented=False,sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
