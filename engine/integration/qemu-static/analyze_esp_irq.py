"""Verify bindings and publish text-only evidence for the ESP32 IRQ Core slice.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'portable', 'engine', 'core', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--rejected-core', type=Path, action='append', default=[])
    args = parser.parse_args()
    names = ('native', 'portable', 'engine', 'core')
    reports = {}
    for name in names:
        source = getattr(args, name).resolve()
        report = json.loads(source.read_text())
        assert report['passed'], name
        for group in ('inputs', 'protected', 'dependencyHashes', 'generated', 'artifacts', 'external', 'specification'):
            for path, digest in report.get(group, {}).items():
                assert sha(path) == digest, (name, group, path)
        for row in report['commands']:
            assert row['returncode'] == row.get('expected', 0), (name, row['name'])
            assert sha(source.parent/row['log']) == row['logSha256'], (name, row['log'])
        reports[name] = report
    native, portable, engine, core = [reports[name] for name in names]
    assert native['checkedProvider'] and native['maxCores'] == 2 and native['sharedRamBlockViews']
    assert not native['separateSharedControl'] and not native['functionalAcceptance']
    assert core['provider'] == native['provider'] and core['providerSha256'] == native['providerSha256']
    assert sha(native['provider']) == native['providerSha256']
    for dependency in native['runtimeDependencies'].values():
        assert sha(dependency['path']) == dependency['sha256']
    assert portable['casesPerCompiler'] == engine['casesPerCompiler'] == 10752
    assert engine['testsPerCompiler'] == 2
    assert len(portable['commands']) == 4 and len(engine['commands']) == 6
    assert len(core['runs']) == 120 and core['regressionProcesses'] == 280
    assert core['intercoreProcesses'] == 48 and core['intercoreEpochPairs'] == 144
    assert core['intercoreFirmwareExecutions'] == 288
    assert core['firmwareCircuitEpochs'] == 72 and core['dualCircuitEpochPairs'] == 72
    assert sum(row.get('kind') == 'dual' for row in core['runs']) == 24
    assert sum(row.get('kind') == 'service' for row in core['runs']) == 24
    irq = [row for row in core['runs'] if row.get('kind') == 'irq']
    grid = {(model, factor, origin, idle) for model in ('esp32', 'esp32s3')
        for factor in ('1', '1.5', '2', '2.5', '3', '0')
        for origin in (0, 123456789) for idle in ('0', '1')}
    assert len(irq) == len(grid) == 48
    assert {(row['model'], row['factor'], row['origin'], row['idle']) for row in irq} == grid
    baselines = {}
    for row in core['runs']:
        assert row['passed']
        log = args.core.resolve().parent/row['log']
        assert sha(log) == row['logSha256']
        if row.get('kind') != 'irq':
            continue
        assert row['epochs'] == 3 and row['cores'] == 2
        text = log.read_text()
        assert 'epochs=3 nativeIRQ=both ACK=cleared readback=1 pins=3.3V leases=retired' in text
        trace = '\n'.join(line for line in text.splitlines() if line.startswith(('TRACE ', 'GPIO ')))
        assert sum(line.startswith('TRACE ') for line in trace.splitlines()) == 33
        assert sum(line.startswith('GPIO ') for line in trace.splitlines()) == 6
        if row['model'] not in baselines:
            baselines[row['model']] = trace
        assert baselines[row['model']] == trace, row['name']
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    entries = []
    with ZipFile(out/'evidencia-texto.zip', 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        def add(source, target, accepted):
            raw = source.read_bytes()
            raw.decode('utf-8')
            assert b'\0' not in raw, source
            archive.writestr(target, raw)
            entries.append(dict(path=target, source=str(source), sha256=hashlib.sha256(raw).hexdigest(),
                bytes=len(raw), accepted=accepted))
        for name in names:
            source = getattr(args, name).resolve()
            (out/(name+'-report.json')).write_bytes(source.read_bytes())
            for path in sorted(source.parent.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log', '.rsp', '.ld'):
                    add(path, name+'/'+path.name, True)
        for folder in args.rejected_core:
            assert not (folder/'report.json').exists(), 'rejected diagnostic cannot be an accepted campaign'
            for path in sorted(folder.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log'):
                    add(path, 'rejected-core/'+folder.name+'/'+path.name, False)
        sources = ['core/CMakeLists.txt', 'engine/CMakeLists.txt',
            'core/src/mcu/lqemu/CheckedEsp32InterruptAdapter.cpp',
            'core/src/mcu/lqemu/CheckedEsp32InterruptAdapter.hpp',
            'core/test/core/mcu/CheckedXtensaInterruptTest.cpp', 'engine/ip/src/esp_irq.c',
            'engine/ip/include/lqemu/esp_irq.h', 'engine/tests/esp_irq_test.c',
            'engine/tests/fixtures/xtensa_intercore.S',
            'engine/integration/qemu-static/test_esp_irq_portable.py',
            'engine/integration/qemu-static/test_esp_irq_engine.py',
            'engine/integration/qemu-static/test_esp_irq_core.py',
            'engine/integration/qemu-static/test_service_api.py',
            'engine/integration/qemu-static/analyze_esp_irq.py']
        for name in sources:
            add(ROOT/name, 'source/'+name, True)
    save(out/'archive-index.json', entries)
    files = {path.name: sha(path) for path in sorted(out.iterdir()) if path.is_file()}
    save(out/'manifesto.json', dict(passed=True,
        scope='ESP32/LX6 and ESP32-S3/LX7 software interrupts and matrix; retained native two-core Core circuit',
        campaigns={name: str(getattr(args, name).resolve()) for name in names},
        analyzer=str(Path(__file__).resolve()), analyzerSha256=sha(__file__),
        portableCasesPerCompiler=10752, portableCompilers=['gcc', 'msvc'], cmakeTestsPerCompiler=2,
        intercoreProcesses=48, intercoreEpochPairs=144, intercoreFirmwareExecutions=288,
        previousXtensaCoreProcesses=72, coreRegressionProcesses=280,
        traceSha256={name: hashlib.sha256(trace.encode()).hexdigest() for name, trace in baselines.items()},
        sameVirtualTraceAcrossFactorsAndIdle=True, fixedFrequency=True,
        nativeProviderReusedByHash=True, nativeProviderSha256=native['providerSha256'],
        idfSpecificationCommit=portable['idfCommit'], unchangedCoreCommonObjects=core['unchangedCommonObjects'],
        oneNativeBootPerProcess=True, modulePinnedAfterActivation=True,
        nativeRuntimeRestart=False, moduleUnloadAfterActivation=False, physicalCyclesExact=False,
        espIdfAcceptance=False, fullSocAcceptance=False, performanceAcceptance=False,
        nestedInterruptAcceptance=False, nativeMatrixDifferentialAcceptance=False,
        outputCircuitUsesLaboratoryGpio=True, files=files))
    print(json.dumps(dict(passed=True, archiveEntries=len(entries), output=str(out))))


if __name__ == '__main__':
    main()
