"""Verify ESP GPIO/Core and shared Scheduler regressions; archive text only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'portable', 'core', 'ordinary', 'planned', 'mixed', 'baseline', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--diagnostic', type=Path, action='append', default=[])
    args = parser.parse_args()
    names = ('native', 'portable', 'core', 'ordinary', 'planned', 'mixed', 'baseline')
    reports = {}
    bindings = {}
    for name in names:
        source = getattr(args, name).resolve()
        report = json.loads(source.read_text())
        assert report['passed'], name
        for group in ('inputs', 'protected', 'dependencyHashes', 'generated', 'artifacts', 'external', 'specification', 'executables'):
            for path, digest in report.get(group, {}).items():
                assert sha(path) == digest, (name, group, path)
        commands = report.get('commands', []) + (report.get('build', []) if name in ('ordinary', 'planned') else [])
        for row in commands:
            assert row['returncode'] == row.get('expected', 0), (name, row)
            log = source.parent/row.get('log', row.get('name', '')+'.log')
            assert log.exists(), log
            if 'logSha256' in row:
                assert sha(log) == row['logSha256'], log
        if name in ('ordinary', 'planned'):
            epoch = json.loads((source.parent/'epoch.json').read_text())
            assert sha(source.parent/'epoch.json') == report['epochSha256']
            for path, digest in {**epoch['inputs'], **epoch['external']}.items():
                assert sha(path) == digest, (name, path)
            for compiler in report['buildState'].values():
                for path, digest in compiler['objects'].items():
                    assert sha(path) == digest, path
            assert len(report['runs']) == 144
            for row in report['runs']:
                assert row['passed'] and not row['returncode']
                assert sha(source.parent/row['log']) == row['logSha256']
                text = (source.parent/row['log']).read_text()
                trace = re.search(r'SERVICE_IDLE .* hz=(\d+).* trace=(.+)', text)
                assert trace, row['label']
                key = row['label'].split('-', 2)[2].split('-')
                # chip/factor/mode; compare both compilers and both drivers.
                chip, factor, mode = key[0], key[1], '-'.join(key[2:])
                expected = bindings.setdefault((chip, mode), trace.groups())
                assert expected == trace.groups(), (name, row['label'])
            assert report['planned'] == (name == 'planned')
        reports[name] = report
    native, portable, core, ordinary, planned, mixed, baseline = [reports[name] for name in names]
    assert baseline['referenceSha256'] == sha(args.planned)
    assert len(baseline['rows']) == 12 and all(row['same'] for row in baseline['rows'])
    assert sha(native['provider']) == native['providerSha256'] == core['providerSha256']
    assert native['maxCores'] == 2 and native['sharedRamBlockViews'] and native['checkedProvider']
    for item in native['runtimeDependencies'].values():
        assert sha(item['path']) == item['sha256']
    assert portable['gpioDriveCasesPerCompiler'] == 20224 and portable['gpioIrqCasesPerCompiler'] == 7584
    assert portable['testsPerCompiler'] == 3
    assert len(core['runs']) == 168 and core['regressionProcesses'] == 280
    assert core['gpioProcesses'] == 48 and core['gpioEpochPairs'] == 144 and core['gpioFirmwareExecutions'] == 288
    grid = {(model, factor, origin, idle) for model in ('esp32', 'esp32s3')
        for factor in ('1', '1.5', '2', '2.5', '3', '0') for origin in (0, 123456789) for idle in ('0', '1')}
    baselines = {}
    for kind, prefix in (('gpio', 'GPIO TRACE '), ('irq', 'TRACE ')):
        rows = [row for row in core['runs'] if row.get('kind') == kind]
        assert len(rows) == 48
        assert {(r['model'], r['factor'], r['origin'], r['idle']) for r in rows} == grid
        for row in rows:
            log = args.core.resolve().parent/row['log']
            assert row['passed'] and sha(log) == row['logSha256']
            trace = '\n'.join(line for line in log.read_text().splitlines() if line.startswith(prefix))
            assert trace
            key = (kind, row['model'])
            assert baselines.setdefault(key, trace) == trace, row['name']
    assert mixed['peers'] == 2 and mixed['cycles'] == 3 and len(mixed['rows']) == 7
    assert mixed['samples'] == mixed['peerSamples'] == 168
    assert mixed['fences'] == mixed['peerFences'] == 42 and len(mixed['negatives']) == 2
    assert all(row['detected'] for row in mixed['negatives'])
    assert all(row['samples'] == mixed['rows'][0]['samples'] for row in mixed['rows'])
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    entries = []
    with ZipFile(out/'evidencia-texto.zip', 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        def add(path, name, accepted):
            raw = path.read_bytes()
            raw.decode('utf-8')
            assert b'\0' not in raw, path
            archive.writestr(name, raw)
            entries.append(dict(path=name, source=str(path), sha256=hashlib.sha256(raw).hexdigest(), bytes=len(raw), accepted=accepted))
        for name in names:
            source = getattr(args, name).resolve()
            (out/(name+'-report.json')).write_bytes(source.read_bytes())
            for path in sorted(source.parent.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log', '.rsp', '.ld', '.txt'):
                    add(path, name+'/'+path.name, True)
            own = source.parent/'own-sources'
            if own.exists():
                for path in sorted(own.rglob('*.txt')):
                    add(path, name+'/'+path.relative_to(source.parent).as_posix(), True)
            override = source.parent/'override'
            if override.exists():
                for path in sorted(override.rglob('*')):
                    if path.is_file() and path.suffix in ('.cpp', '.hpp'):
                        add(path, name+'/'+path.relative_to(source.parent).as_posix(), True)
        for folder in args.diagnostic:
            for path in sorted(folder.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log'):
                    add(path, 'diagnostic/'+folder.name+'/'+path.name, False)
        sources = ['core/CMakeLists.txt', 'engine/CMakeLists.txt', 'core/src/mcu/McuComponent.cpp',
            'core/src/mcu/lqemu/McuComponentChecked.cpp', 'core/src/mcu/lqemu/CheckedCpuScheduler.cpp',
            'core/src/mcu/lqemu/CheckedCpuScheduler.hpp', 'core/src/mcu/lqemu/CheckedPinChanges.hpp',
            'core/src/mcu/lqemu/CheckedEsp32InterruptAdapter.cpp', 'core/src/mcu/lqemu/CheckedEsp32InterruptAdapter.hpp',
            'core/test/core/mcu/CheckedXtensaGpioTest.cpp', 'engine/ip/src/esp_gpio.c',
            'engine/ip/include/lqemu/esp_gpio.h', 'engine/tests/esp_gpio_test.c', 'engine/tests/fixtures/xtensa_gpio.S',
            'engine/integration/qemu-static/test_esp_gpio_portable.py', 'engine/integration/qemu-static/test_esp_gpio_core.py',
            'engine/integration/qemu-static/test_checked_three_engine_speed.py', 'engine/integration/qemu-static/analyze_esp_gpio.py']
        for name in sources:
            add(ROOT/name, 'source/'+name, True)
    save(out/'archive-index.json', entries)
    files = {path.name: sha(path) for path in sorted(out.iterdir()) if path.is_file()}
    save(out/'manifesto.json', dict(passed=True, scope='simple GPIO/IO_MUX and electrical native IRQ in two-core ESP32 Core; ARM and FPGA/PLC Scheduler regressions',
        campaigns={name: str(getattr(args, name).resolve()) for name in names},
        analyzer=str(Path(__file__).resolve()), analyzerSha256=sha(__file__),
        physicalPads=79, gpioDriveCasesPerCompiler=20224, gpioIrqCasesPerCompiler=7584,
        portableCompilers=['gcc', 'msvc'], portableTestsPerCompiler=3,
        gpioProcesses=48, gpioEpochPairs=144, gpioFirmwareExecutions=288,
        previousXtensaCoreProcesses=120, coreRegressionProcesses=280, armIdlePairs=144, armIdleProcesses=288,
        precedingHeadArmTraceCases=12, precedingHeadArmTracesIdentical=True,
        olderHistoricalArmTraceDifferences=baseline['historicalDifferences'],
        mixedCases=7, mixedEpochs=21, mixedSamplesPerMcu=168, mixedFencesPerMcu=42, mixedNegativeControls=2,
        unchangedCoreCommonObjects=core['unchangedCommonObjects'],
        traceSha256={kind+'-'+model: hashlib.sha256(trace.encode()).hexdigest() for (kind, model), trace in baselines.items()},
        tracesExactAcrossFactorsAndIdle=True, sharedElectricalOwner=True, peerWritesAfterOwnerFirmwareClosed=True,
        simultaneousExternalWakeOrder='core index for first guest unit after cohort input publication; rule not applied to native timer wakes',
        nativeProviderReusedByHash=True, nativeProviderSha256=native['providerSha256'],
        idfSpecificationCommit=portable['idfCommit'], fullSocAcceptance=False, espIdfAcceptance=False,
        nativeRuntimeRestart=False, performanceAcceptance=False, physicalCyclesExact=False, files=files))
    print(json.dumps(dict(passed=True, archiveEntries=len(entries), output=str(out))))


if __name__ == '__main__':
    main()
