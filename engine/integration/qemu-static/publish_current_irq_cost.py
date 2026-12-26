"""Publish paired current-Core IRQ cost and separate sampled latency evidence.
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
    for name in ('build','performance','profile-build','core-profile','native-profile','before-builder','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();reports={name:json.loads(getattr(a,name).read_text(encoding='utf-8')) for name in ('build','performance','profile_build','core_profile','native_profile')}
    perf=reports['performance'];core=reports['core_profile'];native=reports['native_profile']
    assert perf['passed'] and len(perf['performance'])==56 and perf['mmioEqual'] and perf['ramEqual'] and perf['currentCoreObjectGraph']
    assert core['passed'] and core['functionalProcesses']==6 and core['latencyEstimatesOnly'] and not core['throughputAcceptance']
    assert native['passed'] and native['functionalProcesses']==12 and native['strides']==[67,61] and not native['throughputAcceptance']
    builder=Path(__file__).with_name('build_current_irq_benchmark.py').resolve();bindings=[]
    for report in reports.values():
        assert report['passed']
        for group in ('inputs','protected','artifacts','generated'):
            for file,digest in report.get(group,{}).items():
                if sha(file)==digest:continue
                assert Path(file).resolve()==builder and sha(a.before_builder)==digest,file
                bindings.append(dict(recordedPath=file,snapshot=str(a.before_builder.resolve()),sha256=digest))
    payload={}
    def add(name,file,digest=None):
        if digest:assert sha(file)==digest,file
        body=Path(file).read_bytes();body.decode('utf-8');assert b'\0' not in body and name not in payload;payload[name]=body
    for name in reports:add('reports/'+name+'.json',getattr(a,name))
    for row in perf['commands']:add('performance/'+row['log'],a.performance.parent/row['log'],row['logSha256'])
    for file,digest in perf['artifacts'].items():add('performance/state/'+Path(file).name,file,digest)
    for label,report,file in (('core-profile',core,a.core_profile),('native-profile',native,a.native_profile)):
        for row in report['commands']:
            if not row['name'].startswith(('profile-','calibration-')) and '-profile-' not in row['name']:continue
            add(label+'/'+row['log'],file.parent/row['log'],row['logSha256'])
    for label,report in (('build',reports['build']),('profile-build',reports['profile_build']),('native-profile',native)):
        group='generated' if label=='native-profile' else 'artifacts'
        for file,digest in report[group].items():
            f=Path(file)
            if f.suffix not in ('.cpp','.c','.h','.hpp','.inc'):continue
            add('private-source/'+label+'/'+f.parent.name+'/'+f.name,f,digest)
    add('source-before/build_current_irq_benchmark.py',a.before_builder)
    sources=['build_current_irq_benchmark.py','test_io_admission_performance.py','profile_current_irq_counter.py',
        'profile_current_native_irq.py','profile_native_irq.py','profile_checked_irq.py',Path(__file__).name]
    for name in sources:add('source/engine/integration/qemu-static/'+name,Path(__file__).with_name(name))
    for name in ('CheckedCpuSession.cpp','CheckedCpuSession.hpp','CheckedCpuScheduler.cpp','CheckedCpuScheduler.hpp','McuComponentChecked.cpp'):
        add('source/core/src/mcu/lqemu/'+name,ROOT/'core/src/mcu/lqemu'/name)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,body in sorted(payload.items()):z.writestr(name,body)
    with ZipFile(archive) as z:
        assert not z.testzip()
        for name,body in payload.items():assert z.read(name)==body
    save(out/'manifesto.json',dict(passed=True,pairedWindows=56,pairsPerBackend=14,currentCoreObjectGraph=True,
        coreProfileProcesses=6,nativeProfileProcesses=12,mmioEqual=True,ramEqual=True,statistics=perf['statistics'],
        historicalSourceBindings=bindings,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(body).hexdigest() for name,body in sorted(payload.items())},
        profilingConcurrentWithThroughput=False,compilationConcurrentWithThroughput=False,productSourcesChanged=False,
        nativeSamplingStrides=[67,61],historial171Explained=False,irq100kRegressionResolved=False,
        sdkBodiesPublished=False,pcTelemetryPublished=False,providerPromoted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
