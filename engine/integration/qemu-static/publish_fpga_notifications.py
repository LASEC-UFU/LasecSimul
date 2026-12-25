"""Publish notification, real-GHDL and mixed-history evidence without binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('campaign','output'):p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();out=a.output.resolve()
    phases=('transport-flags','core','roundtrip','mixed-smoke','mixed-matrix','regressions-final')
    reports={n:json.loads((root/n/'report.json').read_text()) for n in phases}
    assert all(r['passed'] for r in reports.values())
    for report in reports.values():
        for group in ('inputs','protected','artifacts'):
            for name,h in report.get(group,{}).items():assert sha(name)==h,name
    rt=reports['roundtrip'];matrix=reports['mixed-matrix'];reg=reports['regressions-final']
    assert len(rt['rows'])==28 and rt['negativeControls']==4
    assert len(matrix['rows'])==14 and matrix['audio'] and not matrix['smoke'] and matrix['coreClientReused']
    assert len(matrix['negatives'])==2 and all(n['detected'] for n in matrix['negatives'])
    assert reg['legacyVpiRegressionProcesses']==8 and reg['watchdogModesPerCompiler']==6
    reference=ROOT/'docs/auditoria/execucao/r09-mixed-audio-native'
    original=json.loads((reference/'manifesto.json').read_text());archive=reference/original['archive']
    assert sha(archive)==original['archiveSha256']
    with zipfile.ZipFile(archive) as z:
        previous=json.loads(z.read('smoke-stop-sealed/report.json'))
    expected=previous['rows'][0]['audioTraces']
    assert all(row['audioTraces']==expected for row in matrix['rows'])
    assert reports['mixed-smoke']['rows'][0]['audioTraces']==expected
    payload={}
    def add(name,path):
        path=Path(path);raw=path.read_bytes();raw.decode('utf-8');assert b'\0' not in raw,name
        assert name not in payload;payload[name]=raw
    # Compiler output can quote third-party header bodies. Keep its receipts
    # and hashes in reports, but publish runtime logs only.
    excluded_prefixes=('build','compile','link','configure','gcc-configure','gcc-core-build','gcc-benchmark-build',
        'msvc-configure','msvc-core-build','msvc-benchmark-build')
    for phase in (*phases,'transport','regressions','regressions-fixed'):
        directory=root/phase
        for path in directory.iterdir():
            if path.is_file() and path.suffix=='.json':add(phase+'/'+path.name,path)
            if path.is_file() and path.suffix=='.log' and not path.name.startswith(excluded_prefixes) and not any(
                token in path.stem for token in ('-build','-configure','-compile','-link')):
                add(phase+'/logs/'+path.name,path)
    before=json.loads((root/'before.json').read_text());add('before.json',root/'before.json')
    for name,h in before.items():
        relative=Path(name).relative_to(ROOT)
        snapshot=root/'before'/relative;assert sha(snapshot)==h,name
        add('before/'+relative.as_posix(),snapshot)
        add('after/'+relative.as_posix(),ROOT/relative)
    names=('engine/tests/fpga_roundtrip_benchmark.cpp','engine/tests/fpga_wait_watchdog.cpp',
        'engine/integration/qemu-static/build_fpga_notifications.py','engine/integration/qemu-static/benchmark_fpga_notifications.py',
        'engine/integration/qemu-static/verify_fpga_notification_regressions.py','engine/integration/qemu-static/publish_fpga_notifications.py')
    for name in names:add('after/'+name,ROOT/name)
    # Preserve the failed Windows-flag parser, whose command receipts identify
    # the refusal before any VPI or unit-test acceptance.
    add('attempts/flag-parser.py',root/'transport/source/build_fpga_notifications.py')
    add('attempts/watchdog-before-ctor-fix.cpp',root/'regressions/source/fpga_wait_watchdog.cpp')
    add('attempts/watchdog-before-budget-fix.cpp',root/'regressions-fixed/source/fpga_wait_watchdog.cpp')
    add('reference-bridge-adapter.cpp',root/'roundtrip/legacy-bridge.cpp')
    add('reference-manifest.json',reference/'manifesto.json')
    holds=[]
    for row in matrix['rows']:
        text=(root/'mixed-matrix'/(row['name']+'.log')).read_text()
        found=re.search(r'MIXED_AUDIO_DONE rate=48000 rows=38641 holds=(\d+) fastSlowEqual=1 pause=1 stopSealed=1 finalBytes=1',text)
        assert found and int(found[1])>=4;holds.append(int(found[1]))
    out.mkdir(parents=True,exist_ok=False)
    target=out/'evidencia-texto.zip'
    with zipfile.ZipFile(target,'w',zipfile.ZIP_DEFLATED) as z:
        for name,raw in sorted(payload.items()):z.writestr(name,raw)
    smoke=reports['mixed-smoke']['rows'][0]['processWallSeconds']
    save(out/'manifesto.json',dict(passed=True,archive=target.name,archiveSha256=sha(target),entries=len(payload),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in payload.items()},
        protocolWindows=28,protocolNegativeControls=4,protocolStatistics=rt['statistics'],medianProtocolPairedSpeedup=rt['medianPairedSpeedup'],
        oldMixedProcessWallSeconds=previous['rows'][0]['processWallSeconds'],newMixedSmokeProcessWallSeconds=smoke,
        mixedBeforeAfterProcessRatio=previous['rows'][0]['processWallSeconds']/smoke,
        mixedMatrixCases=14,audioRowsPerReader=14*38641,scopeRows=14*8051,logicRows=14*8051,
        mixedRetentionHolds=sum(holds),nativeHistoryHashesEqualToPrevious=True,mixedCounterSamples=matrix['samples'],
        legacyVpiRegressionProcesses=8,watchdogModes=12,nativeProviderRebuilt=False,acceptedInstalledVpiOverwritten=False,
        compilerJobsMaximum=2,testsSequential=True,compilerOutputBodiesIncluded=False,binariesIncluded=False,
        thirdPartySourceBodiesIncluded=False,privatePcLogsIncluded=False,browserConsumerTested=False,
        audioPlaybackTested=False,sustainedThreeTimesAccepted=False,irq100kRegressionResolved=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),matrixCases=14,protocolSpeedup=rt['medianPairedSpeedup'])))


if __name__=='__main__':main()
