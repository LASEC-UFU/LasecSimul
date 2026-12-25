# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish own Scheduler sources, exact functional oracles and negative controls."""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();directory=a.campaign.resolve();payload={};checked={};bindings=[];reports={}
    def add(name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name
        payload[name]=data
    names=('build-v3','test-v5','matrix','controls','editor','performance')
    for name in names:
        path=directory/name/'report.json';report=json.loads(path.read_text());assert report['passed'] and not report['fullAuditComplete'],name
        reports[name]=report
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():
                current=Path(file).resolve();key=(str(current),digest)
                if key in checked:continue
                if sha(current)!=digest:
                    snapshot=path.parent/'core_scheduler_io_admission.cpp'
                    if current==ROOT/'engine/tests/core_io_admission.cpp':
                        snapshot=Path(next(row['snapshot'] for row in report['historicalSourceBindings'] if Path(row['recordedPath']).resolve()==current and row['sha256']==digest))
                    assert current in {ROOT/'engine/tests/core_scheduler_io_admission.cpp',ROOT/'engine/tests/core_io_admission.cpp'} and sha(snapshot)==digest,file
                    bindings.append(dict(recordedPath=file,snapshot=str(snapshot),sha256=digest))
                else:assert sha(current)==digest,file
                checked[key]=True
        add('reports/'+name+'.json',path)
        for row in report['commands']:
            log=path.parent/row['log'];assert sha(log)==row['logSha256'],log
            if row['name'].startswith(('compile','link','binary-')):continue
            add('logs/'+name+'/'+log.name,log)
    matrix=reports['matrix'];assert matrix['processes']==432 and matrix['patterns']==9 and not matrix['continuousSchedulerIntegrated']
    assert reports['controls']['negativeProcesses']==6 and all(row['caught'] for row in reports['controls']['cases'])
    assert reports['editor']['editorEpochs']==28
    maps={name:(directory/'performance'/(name+'.map')).read_text(errors='replace') for name in ('reference','candidate')}
    assert 'runAdmitted@CheckedCpuScheduler' in maps['candidate'] and 'runAdmitted@CheckedCpuScheduler' not in maps['reference']
    assert 'lqemu_checked_host:CheckedCpuScheduler.cpp.obj' not in maps['candidate']
    selection={name:dict(mapSha256=sha(directory/'performance'/(name+'.map')),
        selectedSymbols=[line for line in body.splitlines() if any(symbol in line for symbol in
        ('runAdmitted@CheckedCpuScheduler','?step@CheckedCpuScheduler','??0CheckedCpuScheduler'))]) for name,body in maps.items()}
    payload['reports/performance-link-selection.json']=(json.dumps(selection,indent=2)+'\n').encode()
    for row in matrix['runs']:
        assert row['passed'] and row['shutdownClean'] and len(row['observers'])==13
        if row['admitted']:assert row['maximumBeforeFirstIo']>1 or '-v8-' in row['name']
        else:assert row['maximumBeforeFirstIo']<=1
    for hz in (16000000,12000000):
      for variant in range(9):
       for origin in matrix['origins']:
        for rate in matrix['rates']:
            prefix=f'{hz}-v{variant}-o{origin}-r{rate}-'
            reference,admitted=(next(row for row in matrix['runs'] if row['name']==prefix+mode) for mode in ('reference','admitted'))
            for key in ('events','observers','instructions','ramHex'):assert reference[key]==admitted[key],(prefix,key)
    own=['core/src/mcu/lqemu/'+name for name in ('CheckedCpuScheduler.cpp','CheckedCpuScheduler.hpp')]
    own+=['engine/tests/core_scheduler_io_admission.cpp','engine/tests/fixtures/arm_mmio_first.S']
    own+=['engine/integration/qemu-static/'+name for name in ('build_scheduler_io_admission.py','rebuild_scheduler_io_test.py',
        'test_scheduler_io_admission.py','control_scheduler_io_admission.py','test_scheduler_io_editor.py','benchmark_scheduler_io_default.py','publish_scheduler_io_admission.py')]
    for name in own:add('source/'+name,ROOT/name)
    for name in ('CheckedCpuScheduler.cpp','McuComponentChecked.cpp','SessionChecked.cpp'):
        assert (ROOT/'core/src/mcu/lqemu'/name).read_bytes()==(directory/'build-v3'/name).read_bytes()
    assert (ROOT/'engine/tests/core_scheduler_io_admission.cpp').read_bytes()==(directory/'test-v5/core_scheduler_io_admission.cpp').read_bytes()
    for name in ('CheckedCpuScheduler.cpp','CheckedCpuScheduler.hpp'):add('source-historical/before-'+name,directory/('before-'+name))
    add('source-historical/first-core-test.cpp',directory/'build-v3/core_scheduler_io_admission.cpp')
    for name in ('allow-future','rounded-event','ignore-quiet'):add('source-negative/'+name+'.cpp',directory/'controls'/(name+'.cpp'))
    for rate in ('0','1','1.5','2','2.5','3','switch'):add('editor-histories/'+rate+'.json',directory/'editor'/('history-'+rate+'.json'))
    for file in (directory/'performance').glob('*-state.json'):add('performance-states/'+file.name,file)
    output=a.output.resolve();output.mkdir(parents=True,exist_ok=False);archive=output/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as stream:
        for name,data in sorted(payload.items()):stream.writestr(name,data)
    active=[row for row in matrix['runs'] if row['admitted']]
    save(output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in payload.items()},historicalSourceBindings=bindings,
        matrixProcesses=432,negativeProcesses=6,editorProcesses=8,editorEpochs=28,quietObservations=5616,
        maximumBeforeFirstIo=max(row['maximumBeforeFirstIo'] for row in active),
        deferrals=sum(row['deferrals'] for row in active),discreteSchedulerIntegrated=True,continuousSchedulerIntegrated=False,
        performance=reports['performance']['statistics'],defaultEnabled=False,defaultOffPerformanceMeasured=True,
        enabledThroughputMeasured=False,fullNativeRebuild=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
