"""Publish own startup sources, functional logs and hashes, without SDK bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','controls','supplement','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();campaign=a.campaign.resolve();controls=a.controls.resolve()
    report=json.loads((campaign/'report.json').read_text(encoding='utf-8'))
    mutations=json.loads((controls/'report.json').read_text(encoding='utf-8'))
    supplement=a.supplement.resolve();compat=json.loads((supplement/'report.json').read_text(encoding='utf-8'))
    assert report['passed'] and not report['smoke'] and report['frameworkStartupAccepted']
    assert mutations['passed'] and mutations['negativeProcesses']==12
    assert compat['passed'] and compat['processes']==6
    for data in (report,mutations,compat):
        for group in ('inputs','protected','artifacts'):
            for f,h in data.get(group,{}).items():assert sha(f)==h,f
    payload={}
    def add(name,file,expected=None):
        file=Path(file);assert name not in payload
        if expected:assert sha(file)==expected,file
        file.read_bytes().decode('utf-8');payload[name]=file
    for name in ('report.json','commands.json','runs.json','builds.json'):add('campaign/'+name,campaign/name)
    add('controls/report.json',controls/'report.json')
    for name in ('report.json','commands.json'):add('compatibility/'+name,supplement/name)
    for row in compat['commands']:add('compatibility/'+row['log'],supplement/row['log'],row['logSha256'])
    for row in report['commands']:
        if row['name'].endswith(('-build','-configure')) or row['name'].startswith('descriptor-'):continue
        add('campaign/'+row['log'],campaign/row['log'],row['logSha256'])
    for row in mutations['commands']:
        if not row['name'].endswith('-run'):continue
        file=Path(row['log']);add('controls/'+file.relative_to(controls).as_posix(),file,mutations['artifacts'][str(file)])
    for file,digest in mutations['artifacts'].items():
        if Path(file).suffix=='.c':add('controls/'+Path(file).relative_to(controls).as_posix(),file,digest)
    # Prior attempts are immutable diagnostic evidence, never positive acceptance.
    for attempt in ('campaign-v1','campaign-v2','campaign-v3'):
        previous=campaign.parent/attempt;commands=previous/'commands.json'
        if not commands.exists():continue
        add('attempts/'+attempt+'/commands.json',commands)
        for row in json.loads(commands.read_text(encoding='utf-8')):
            if row['returncode']==row['expected'] or row['name'].endswith(('-build','-configure')):continue
            add('attempts/'+attempt+'/'+row['log'],previous/row['log'],row['logSha256'])
    names=['engine/CMakeLists.txt','core/CMakeLists.txt','engine/cpu/avr/usb.c','engine/cpu/avr/usb.h',
        'engine/cpu/avr/prototype.c','engine/cpu/avr/prototype.h','engine/cpu/avr/checked.c',
        'engine/cpu/include/lqemu/cpu_step.h','engine/cpu/include/lqemu/cpu_step_events.h',
        'engine/tests/avr_usb_test.c','engine/tests/avr_io_skip_test.c','engine/tests/avr_skip_test.c',
        'engine/tests/avr_step_test.cpp','engine/tests/avr_arduino_probe.c',
        'core/src/mcu/lqemu/CheckedCpuSession.cpp','core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp',
        'core/test/core/mcu/CheckedAvrUsbContractTest.cpp','core/test/core/mcu/CheckedAvrArduinoDigitalTest.cpp',
        'core/test/core/mcu/CheckedAvrGpioTest.cpp','core/test/core/mcu/CheckedAvrTimerTest.cpp',
        'core/test/core/mcu/CheckedAvrTimer1ContractTest.cpp','core/test/core/mcu/CheckedAvrTimer3ContractTest.cpp',
        'core/test/core/mcu/CheckedAvrTimer4ContractTest.cpp','core/test/core/mcu/CheckedAvrAdc32u4ContractTest.cpp',
        'core/test/core/mcu/CheckedAvrUsartContractTest.cpp',
        'engine/integration/qemu-static/test_avr_usb_startup.py']
    for name in names:add('source/'+name,campaign/'source'/name,report['inputs'][str(ROOT/name)])
    control_source=ROOT/'engine/integration/qemu-static/test_avr_usb_controls.py'
    add('source/'+control_source.relative_to(ROOT).as_posix(),control_source,mutations['inputs'][str(control_source)])
    compat_source=ROOT/'engine/integration/qemu-static/test_avr_usb_compatibility.py'
    add('source/'+compat_source.relative_to(ROOT).as_posix(),compat_source,compat['inputs'][str(compat_source)])
    add('source/'+Path(__file__).relative_to(ROOT).as_posix(),__file__)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencias-textuais.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,file in sorted(payload.items()):z.writestr(name,file.read_bytes())
    with ZipFile(archive) as z:
        assert not z.testzip()
        for name,file in payload.items():assert z.read(name)==file.read_bytes()
    counts={kind:sum(r['kind']==kind for r in report['runs']) for kind in {r['kind'] for r in report['runs']}}
    save(out/'manifesto.json',dict(passed=True,reportSha256=sha(campaign/'report.json'),counts=counts,
        modelNegativeProcesses=12,modelPositiveProcesses=2,compatibilityProcesses=6,compilerJobs=1,
        archive=dict(path=archive.name,sha256=sha(archive),entries=len(payload)),
        entries={name:sha(file) for name,file in sorted(payload.items())},
        binaryBodiesPublished=False,thirdPartySourceBodiesPublished=False,pcTelemetryPublished=False,
        usbEnumerationAccepted=False,pllTimingPhysical=False,fullRegressionMatrix=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,counts=counts,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
