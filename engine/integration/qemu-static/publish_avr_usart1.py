"""Publish own USART1 sources, functional text logs and hash metadata only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import zipfile
from test_service_api import ROOT, sha, save


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    a = p.parse_args()
    campaign, out = a.campaign.resolve(), a.output.resolve()
    report = json.loads((campaign/'report.json').read_text(encoding='utf-8'))
    assert report['passed'] and report['negativeControls'] == 52
    for group in ('inputs', 'protected', 'artifacts'):
        for f, h in report[group].items():
            assert sha(f) == h, f
    controls_path = Path(report.get('controlsReport', campaign/'controls/report.json'))
    controls_root = controls_path.parent
    controls = json.loads(controls_path.read_text(encoding='utf-8'))
    assert controls['passed'] and controls['controls'] == 52
    for group in ('inputs', 'tools', 'artifacts'):
        for f, h in controls[group].items():
            assert sha(f) == h, f
    payloads = {}

    def add(name, f, digest=None):
        assert name not in payloads
        if digest:
            assert sha(f) == digest
        payloads[name] = Path(f)

    for name in ('report.json', 'commands.json', 'runs.json', 'builds.json'):
        add('campaign/'+name, campaign/name)
    add('controls/report.json', controls_path)
    add('controls/commands.json', controls_root/'commands.json')
    for f, h in report['protected'].items():
        file = Path(f)
        if file.name != 'commands.json':
            continue
        assert sha(file) == h
        for command in json.loads(file.read_text(encoding='utf-8')):
            if command['returncode'] != command['expected'] and command['name'].startswith('regression-'):
                add('attempts/'+command['log'], file.parent/command['log'], command['logSha256'])
    for command in report['commands']:
        name = command['name']
        if name.endswith(('-build', '-configure')) or name.startswith('descriptor-') or name.startswith('firmware-'):
            continue
        add('campaign/'+command['log'], campaign/command['log'], command['logSha256'])
    for command in controls['commands']:
        if not command['name'].endswith('-build'):
            add('controls/'+command['log'], controls_root/command['log'], command['logSha256'])
    for f, h in controls['artifacts'].items():
        if Path(f).suffix == '.c':
            add('controls/'+Path(f).relative_to(controls_root).as_posix(), f, h)
    names = ['core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp', 'core/test/core/mcu/CheckedAvrGpioTest.cpp',
        'core/test/core/mcu/CheckedAvrTimerTest.cpp', 'core/test/core/mcu/CheckedAvrTimer3ContractTest.cpp',
        'core/test/core/mcu/CheckedAvrTimer1ContractTest.cpp',
        'core/test/core/mcu/CheckedAvrTimer4ContractTest.cpp', 'core/test/core/mcu/CheckedAvrAdc32u4ContractTest.cpp',
        'core/test/core/mcu/CheckedAvrUsartTest.cpp', 'core/test/core/mcu/CheckedAvrUsartContractTest.cpp',
        'core/test/core/mcu/CheckedAvrUsartArduinoTest.cpp', 'engine/cpu/avr/usart.c', 'engine/cpu/avr/usart.h',
        'engine/tests/avr_usart_test.c', 'engine/tests/fixtures/avr_usart_core.S', 'engine/CMakeLists.txt',
        'engine/integration/qemu-static/test_avr_usart1_core.py', 'engine/integration/qemu-static/test_avr_usart_controls.py',
        'engine/integration/qemu-static/finish_avr_usart1_core.py']
    for n in names:
        assert sha(campaign/'source'/n) == report['inputs'][str(ROOT/n)]
        add('source/'+n, campaign/'source'/n)
    add('source/'+Path(__file__).relative_to(ROOT).as_posix(), __file__)
    out.mkdir(parents=True, exist_ok=False)
    archive = out/'evidencias-textuais.zip'
    with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED) as z:
        for name, f in sorted(payloads.items()):
            z.writestr(name, f.read_bytes())
    save(out/'manifesto.json', dict(passed=True, report=dict(path=str(campaign/'report.json'), sha256=sha(campaign/'report.json')),
        circuits=len(report['runs']), epochs=report['epochs'], negativeControls=52, compilerJobs=2,
        fullRegressionMatrix=report['fullRegressionMatrix'],
        skippedHistoricalRegressions=len(report['skippedHistoricalRegressions']),
        inheritedSerialExecutions=report.get('inheritedSerialExecutions', 0),
        newRegressionExecutions=report.get('newRegressionExecutions', 0),
        archive=dict(path=archive.name, sha256=sha(archive), entries=len(payloads)),
        entries={n:sha(f) for n,f in sorted(payloads.items())}, binaryBodiesPublished=False,
        thirdPartySourceBodiesPublished=False, pcTelemetryPublished=False, fullAuditComplete=False))
    print(json.dumps(dict(entries=len(payloads), archiveSha256=sha(archive))))


if __name__ == '__main__':
    main()
