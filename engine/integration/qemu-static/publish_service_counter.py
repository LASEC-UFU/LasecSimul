# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish service-counter equivalence, rejection and paired-throughput evidence."""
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
    a=p.parse_args();directory=a.campaign.resolve();payload={};checked=set();reports={}
    def add(name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name;payload[name]=data
    for name in ('core','benchmark','guards-v3','editor'):
        path=directory/name/'report.json';report=json.loads(path.read_text());assert report['passed'] and not report['fullAuditComplete'];reports[name]=report
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():
                key=(file,digest)
                if key not in checked:assert sha(file)==digest,file;checked.add(key)
        add('reports/'+name+'.json',path)
        for row in report['commands']:
            log=path.parent/row['log'];assert sha(log)==row['logSha256'],log
            if row['name'].startswith(('compile','link')):continue
            add('logs/'+name+'/'+log.name,log)
    assert reports['benchmark']['measuredWindows']==56 and reports['benchmark']['ramEqual']
    assert reports['guards-v3']['negativeControls']==8 and reports['guards-v3']['processes']==237
    assert reports['editor']['editorEpochs']==28
    assert (ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp').read_bytes()==(directory/'core/CheckedCpuScheduler.cpp').read_bytes()
    add('source/before-CheckedCpuScheduler.cpp',directory/'before-CheckedCpuScheduler.cpp')
    add('source/CheckedCpuScheduler.cpp',ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp')
    add('source/core_service_counter_fault.cpp',ROOT/'engine/tests/core_service_counter_fault.cpp')
    for name in ('rebuild_checked_scheduler.py','benchmark_service_counter.py','test_service_counter.py','publish_service_counter.py'):
        add('tools/'+name,Path(__file__).with_name(name))
    for file in (directory/'guards-v3').glob('service-*.cpp'):add('source-negative/'+file.name,file)
    for file in (directory/'benchmark').glob('*-state.json'):add('ram/'+file.name,file)
    for rate in ('0','1','1.5','2','2.5','3','switch'):add('editor-histories/'+rate+'.json',directory/'editor'/('history-'+rate+'.json'))
    output=a.output.resolve();output.mkdir(parents=True,exist_ok=False);archive=output/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as stream:
        for name,data in sorted(payload.items()):stream.writestr(name,data)
    save(output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in payload.items()},statistics=reports['benchmark']['statistics'],
        measuredWindows=56,serviceProcesses=237,negativeSampleControls=8,editorEpochs=28,compiledSchedulerUnits=1,
        nativeProviderChanged=False,grantsChanged=False,continuousLookaheadEnabled=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
