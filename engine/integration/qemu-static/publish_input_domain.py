"""Freeze current declared-input checks and Main integration as text evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save
from verify_input_domain_evidence import verify


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('campaign', 'main', 'editor', 'ctest', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    for name in ('dma', 'dma-client', 'dma-reference', 'performance', 'irq-client', 'irq-reference'):
        parser.add_argument('--' + name, type=Path)
    parser.add_argument('--bundle',type=Path)
    parser.add_argument('--relocated-editor',type=Path)
    parser.add_argument('--command-session',type=Path)
    parser.add_argument('--command-client',type=Path)
    parser.add_argument('--peripheral-session',type=Path)
    parser.add_argument('--peripheral-client',type=Path)
    parser.add_argument('--peripheral-hal',type=Path)
    parser.add_argument('--peripheral-hal-client',type=Path)
    parser.add_argument('--avr-editor',type=Path)
    parser.add_argument('--avr-reference',type=Path)
    args = parser.parse_args()
    paths = {name: getattr(args, name).resolve() for name in ('campaign', 'main', 'editor', 'ctest')}
    if args.avr_editor:
        assert args.avr_reference
        paths.update({'avr-editor':args.avr_editor.resolve(),'avr-reference':args.avr_reference.resolve()})
    if args.peripheral_session:
        assert args.peripheral_client and args.peripheral_hal and args.peripheral_hal_client
        paths.update({'peripheral-session':args.peripheral_session.resolve(),'peripheral-client':args.peripheral_client.resolve(),
                      'peripheral-hal':args.peripheral_hal.resolve(),'peripheral-hal-client':args.peripheral_hal_client.resolve()})
    if args.command_session:
        assert args.command_client
        paths.update({'command-session':args.command_session.resolve(),'command-client':args.command_client.resolve()})
    if args.bundle:
        assert args.relocated_editor
        paths.update(bundle=args.bundle.resolve(),**{'relocated-editor':args.relocated_editor.resolve()})
    if args.dma:
        assert args.dma_client and args.dma_reference
        paths.update({'dma': args.dma.resolve(), 'dma-client': args.dma_client.resolve(), 'dma-reference': args.dma_reference.resolve()})
    if args.performance:
        assert args.irq_client and args.irq_reference
        paths.update({'performance': args.performance.resolve(), 'irq-client': args.irq_client.resolve(), 'irq-reference': args.irq_reference.resolve()})
    reports = {name: json.loads(file.read_text(encoding='utf-8')) for name, file in paths.items()}
    payload, text_artifacts, campaign_logs, hal_logs = {}, {}, {}, {}

    def add(name, file, expected=None):
        data = Path(file).read_bytes()
        assert expected is None or hashlib.sha256(data).hexdigest() == expected, file
        data.decode('utf-8')
        assert b'\0' not in data
        if name in payload:
            assert payload[name] == data
        payload[name] = data
        return name

    for name, report in reports.items():
        assert report['passed'], name
        for group in ('inputs', 'protected', 'closures', 'artifacts'):
            for file, digest in report.get(group, {}).items():
                if name in ('irq-reference','avr-reference') and group!='artifacts':
                    # Exact historical receipt bytes are bound by the fresh
                    # performance run. Current source differences are recorded
                    # there; historical binaries/maps/logs remain strict.
                    continue
                assert sha(file) == digest, (name, group, file)
        add('reports/' + name + '.json', paths[name])
        text_artifacts[name] = {}
        for file, digest in report.get('artifacts', {}).items():
            path = Path(file)
            if path.suffix in ('.json', '.log', '.cpp', '.hpp'):
                entry = add('data/' + digest + path.suffix, path, digest)
                text_artifacts[name][file] = entry
        for row in report.get('commands', []):
            file = Path(row['log'])
            if not file.is_absolute():
                file = paths[name].parent / file
            expected = row.get('logSha256') or report['artifacts'][str(file)]
            entry = add('data/' + expected + '.log', file, expected)
            if name == 'campaign':
                campaign_logs[row['name']] = entry
        if name=='peripheral-hal':
            for file,digest in report['inputs'].items():
                path=Path(file)
                if path.suffix=='.log':hal_logs[file]=add('data/'+digest+'.log',path,digest)
    for report_name in ('campaign', 'dma-client','peripheral-client'):
      for group in ('inputs', 'closures'):
        for file, digest in reports.get(report_name, {}).get(group, {}).items():
            path = Path(file)
            own_roots = (ROOT/'core/src', ROOT/'core/test', ROOT/'test/core', ROOT/'engine/core', ROOT/'engine/cpu', ROOT/'engine/tests', Path(__file__).parent.resolve())
            if any(path.is_relative_to(root) for root in own_roots):
                add('source/' + path.relative_to(ROOT).as_posix(), path, digest)
    if reports['campaign'].get('cpuAccessBarrierImplemented'):
        file=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp'
        add('source/core/src/mcu/lqemu/CheckedCpuScheduler.cpp',file,reports['main']['inputs'][str(file)])
    if reports['campaign'].get('commandInputImplemented'):
        for name in ('SimulationSession.hpp','SimulationSession.cpp'):
            file=ROOT/'core/src/session'/name
            add('source/core/src/session/'+name,file,reports['main']['inputs'][str(file)])
    if reports['campaign'].get('peripheralInputsPrepared'):
        for suffix in ('mcu/CheckedFirmware.hpp','mcu/McuComponent.hpp','mcu/lqemu/CheckedPeripheralAccess.hpp',
                       'mcu/lqemu/CheckedStm32GpioAdapter.cpp','mcu/lqemu/McuComponentChecked.cpp','simulation/Scheduler.hpp','simulation/Scheduler.cpp'):
            file=ROOT/'core/src'/suffix
            add('source/core/src/'+suffix,file,reports['main']['inputs'][str(file)])
    if reports['campaign'].get('memoryControllerInputsPrepared'):
        file=ROOT/'core/CMakeLists.txt'
        add('source/core/CMakeLists.txt',file,reports['main']['inputs'][str(file)])
        for suffix in ('mcu/lqemu/CheckedMemoryBus.hpp','mcu/lqemu/CheckedMemoryBus.cpp','mcu/lqemu/CheckedMemorySource.hpp'):
            file=ROOT/'core/src'/suffix
            add('source/core/src/'+suffix,file,reports['main']['inputs'][str(file)])
    if reports['campaign'].get('ownedMemoryStorageImplemented'):
        for suffix in ('mcu/CheckedMemoryStorage.hpp','mcu/CheckedFirmwareLoader.hpp','mcu/lqemu/CheckedFirmwareLoader.cpp','mcu/lqemu/SessionChecked.cpp'):
            file=ROOT/'core/src'/suffix
            add('source/core/src/'+suffix,file,reports['main']['inputs'][str(file)])
    for name in ('build_avr_clock_editor.py', 'test_development_arm_editor.py', 'test_scheduler_commit_main.py',
                 'publish_input_domain.py', 'verify_input_domain_evidence.py', 'test_input_domain_evidence.py',
                 'link_current_core_client.py', 'test_current_dma_memory_guard.py', 'test_io_admission_performance.py',
                 'test_current_command_input.py','test_current_peripheral_inputs.py','test_current_peripheral_hal.py','build_owned_irq_benchmark.py'):
        file = Path(__file__).parent / name
        add('source/engine/integration/qemu-static/' + name, file)
    args.output.mkdir(parents=True, exist_ok=False)
    archive = args.output / 'evidencia-texto.zip'
    with ZipFile(archive, 'x', ZIP_DEFLATED) as bundle:
        for name, data in sorted(payload.items()):
            bundle.writestr(name, data)
    save(args.output / 'manifesto.json', dict(passed=True, archive=archive.name,
        archiveSha256=sha(archive), textEntries=len(payload),
        entrySha256={name: hashlib.sha256(data).hexdigest() for name, data in sorted(payload.items())},
        campaignLogs=campaign_logs, textArtifacts=text_artifacts,
        baselineHalLogs=hal_logs,
        futureTimeAccepted=False, fullAuditComplete=False, sdkBodiesPublished=False, pcTelemetryPublished=False))
    result = verify(args.output)
    save(args.output / 'verificacao-evidencia.json', result)
    print(json.dumps(result))


if __name__ == '__main__':
    main()
