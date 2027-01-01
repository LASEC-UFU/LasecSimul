"""Package the current shared managed-memory LX6/LX7 functional campaign.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from test_service_api import ROOT, sha, save


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('experiment', 'core', 'reference', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    experiment = args.experiment.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    core = json.loads(args.core.read_text(encoding='utf-8'))
    reference = json.loads(args.reference.read_text(encoding='utf-8'))
    campaign_path = experiment / 'report.json'
    campaign = json.loads(campaign_path.read_text(encoding='utf-8'))
    assert core['passed'] and core['productionMain']
    assert reference['passed'] and campaign['passed']
    assert campaign['functionalProcesses'] == 48
    assert campaign['sharedManagedMemory'] and campaign['baselineTracesEqual']
    assert not campaign['futureTimeAccepted'] and not campaign['throughputMeasured']
    assert len(campaign['cases']) == 48 and all(c['baselineTraceEqual'] for c in campaign['cases'])
    assert all(row['returncode'] == 0 for row in campaign['commands'])

    source_names = (
        'core/src/mcu/CheckedMemoryStorage.hpp',
        'core/src/simulation/AcceptedAccess.hpp',
        'core/src/mcu/lqemu/McuComponentChecked.cpp',
        'core/test/core/mcu/CheckedXtensaGpioTest.cpp',
        'core/test/core/mcu/CheckedMcuTestBoard.hpp',
        'core/test/core/mcu/CheckedMemoryStorageTest.cpp',
        'engine/integration/qemu-static/build_avr_clock_editor.py',
        'engine/integration/qemu-static/link_current_core_client.py',
        'engine/integration/qemu-static/test_current_shared_owned_xtensa.py',
        'engine/integration/qemu-static/publish_shared_owned_xtensa.py',
    )
    entries = {}

    def add(archive, name, path):
        path = Path(path)
        assert path.is_file(), path
        digest = sha(path)
        archive.write(path, name)
        entries[name] = {'bytes': path.stat().st_size, 'sha256': digest}

    with ZipFile(output / 'evidencias.zip', 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        for label, path in (('reports/core.json', args.core), ('reports/reference.json', args.reference),
                            ('reports/campaign.json', campaign_path),
                            ('reports/client.json', experiment / 'client/report.json')):
            add(archive, label, path)
        for name in source_names:
            add(archive, 'sources/' + Path(name).name, ROOT / name)
        for path in sorted(experiment.glob('*.log')):
            if path.name != 'checked-memory-storage-test.log':
                add(archive, 'logs/' + path.name, path)
        memory_test_log = experiment / 'checked-memory-storage-test.log'
        assert memory_test_log.is_file() and b'releaseOneKeepsPeer=1' in memory_test_log.read_bytes()
        add(archive, 'logs/' + memory_test_log.name, memory_test_log)
        for path in (experiment / 'client').glob('*.log'):
            add(archive, 'client-logs/' + path.name, path)

    archive_path = output / 'evidencias.zip'
    manifest = dict(passed=True, productionPromotion=False, fullAuditComplete=False,
        functionalProcesses=48, models=['esp32-lx6', 'esp32-s3-lx7'], sharedManagedMemory=True,
        ownerDomain='one Scheduler, same owner thread', tracesEqualToBaseline=True,
        firstRuntimeCanRetireWhilePeerContinues=True, futureTimeAccepted=False,
        throughputMeasured=False, sourceFiles=list(source_names),
        evidenceArchive=archive_path.name, evidenceArchiveSha256=sha(archive_path), entries=entries)
    save(output / 'manifesto.json', manifest)
    print(json.dumps(dict(passed=True, entries=len(entries), archiveSha256=sha(archive_path))))


if __name__ == '__main__':
    main()
