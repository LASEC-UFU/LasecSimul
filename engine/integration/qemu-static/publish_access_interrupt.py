"""Publish own text for accepted-state access preemption and Core regression.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','main','editor','baseline-editor','scheduler','ctest','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    paths={name:getattr(args,name) for name in ('campaign','main','editor','baseline_editor','scheduler','ctest')}
    paths['campaign']=args.campaign/'report.json'
    reports={name:json.loads(file.read_text(encoding='utf-8')) for name,file in paths.items()}
    campaign=reports['campaign']; main=reports['main']; editor=reports['editor']; baseline=reports['baseline_editor']
    assert all(r['passed'] for r in reports.values())
    assert campaign['functionalProcesses']==60 and campaign['negativeControls']==2
    assert campaign['nativeAccessProcesses']==30 and campaign['nativePreemptions']==6
    assert main['productionMain'] and editor['epochs']==32 and baseline['epochs']==32
    assert reports['scheduler']['processes']==2 and reports['scheduler']['assertionsEnabled']
    assert reports['ctest']['tests']==1 and reports['ctest']['mainArtifactsUnchanged']
    for name,report in reports.items():
        groups=('artifacts',) if name=='baseline_editor' else ('inputs','protected','closures','artifacts')
        for group in groups:
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    key=lambda row:(row['model'],row['rate'],row['compiler'],row['epoch'])
    previous={key(row):row for row in baseline['histories']}; assert len(previous)==32
    for row in editor['histories']:
        for field in ('digitalSha256','analogSha256','transitions','rows'):
            assert row[field]==previous[key(row)][field],(key(row),field)
    payload={}
    def add(name,file,digest=None):
        data=Path(file).read_bytes(); data.decode('utf-8')
        if digest:assert hashlib.sha256(data).hexdigest()==digest,file
        assert name not in payload and b'\0' not in data
        payload[name]=data
    for name,file in paths.items():add('reports/'+name+'.json',file)
    for row in campaign['commands']:
        if row['name'].startswith(('compile-','link-')):continue
        add('campaign/logs/'+row['log'],args.campaign/row['log'],row['logSha256'])
    for row in reports['scheduler']['commands']:
        if row['name'].endswith('-run'):
            add('scheduler/'+Path(row['log']).name,row['log'],reports['scheduler']['artifacts'][row['log']])
    scheduler_source=ROOT/'test/core/simulation/SchedulerTest.cpp'
    add('source/test/core/simulation/SchedulerTest.cpp',scheduler_source,reports['scheduler']['inputs'][str(scheduler_source)])
    add('scheduler/run-scheduler-regression.py',args.scheduler.parent.parent/'run-scheduler-regression.py')
    ctest_log=next(row['log'] for row in reports['ctest']['commands'] if row['name']=='ctest')
    add('ctest/ctest.log',ctest_log,reports['ctest']['artifacts'][ctest_log])
    add('ctest/run-ctest.py',args.ctest.parent.parent/'run-ctest.py')
    for file in (args.campaign/'source').rglob('*'):
        if file.is_file():
            relative=file.relative_to(args.campaign/'source')
            canonical=str((ROOT/relative).resolve())
            digest=campaign['inputs'].get(canonical,campaign['closures'].get(canonical)); assert digest,canonical
            add('source/'+relative.as_posix(),file,digest)
    before=next(file for file in campaign['inputs'] if Path(file).name=='Scheduler.cpp.before')
    add('before/Scheduler.cpp',before,campaign['inputs'][before])
    cmake=ROOT/'core/CMakeLists.txt'
    add('source/core/CMakeLists.txt',cmake,main['inputs'][str(cmake)])
    add('source/engine/integration/qemu-static/'+Path(__file__).name,__file__)
    for file,digest in editor['artifacts'].items():
        assert Path(file).suffix in ('.json','.log')
        add('editor/'+Path(file).name,file,digest)
    args.output.mkdir(parents=True,exist_ok=False)
    archive=args.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as output:
        for name,data in sorted(payload.items()):output.writestr(name,data)
    with ZipFile(archive) as check:
        assert not check.testzip()
        for name,data in payload.items():assert check.read(name)==data
    save(args.output/'manifesto.json',dict(passed=True,functionalProcesses=60,negativeControls=2,
        accessInterruptScenarios=140,nativeAccessProcesses=30,nativePreemptions=6,generalSchedulerProcesses=2,ctestTests=1,
        productionMain=True,editorEpochs=32,editorProcesses=len(editor['commands']),editorHistoriesEqualBaseline=True,
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        throughputMeasured=False,futureTimeAccepted=False,continuousBatchReservationImplemented=False,
        nativeProviderChanged=False,sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))

if __name__=='__main__':main()
