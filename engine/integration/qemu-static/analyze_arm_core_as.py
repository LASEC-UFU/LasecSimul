"""Validate private ARM address-space reclamation and freeze exact test inputs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import re
import zipfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
    reports, inputs = {}, {}
    for suffix in ('first', 'disabled', 'devices-only', 'as-keep-listener',
                   'as-skip-commit', 'as-early-completion'):
        path = Path(str(args.prefix) + '-' + suffix + '.json')
        data = json.loads(path.read_text())
        assert data['passed'] and all(r['passed'] for r in data['runs'])
        assert [r['clock'] for r in data['runs']] == ['legacy', 'rational']
        inputs[str(path)] = sha(path)
        reports[suffix] = data
    normal = reports['first']
    assert normal['retireDevices'] and normal['retireAddressSpaces']
    for data in reports.values():
        for name in ('baseIdentity', 'baseObjectsSha256', 'inventorySha256', 'originalCoreSourceSha256'):
            assert data[name] == normal[name]
        if data['control'] != 'normal':
            assert all(r['returncode'] and r['expectedFault'] in r['output'] for r in data['runs'])
    expected = [int(Fraction(c * 10**9, 16000000)) for c in (4, 5, 13, 14)]
    for suffix, checks in (('first', 10149), ('disabled', 77), ('devices-only', 10127)):
        for run in reports[suffix]['runs']:
            measured = [int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)', run['output'])]
            assert measured == expected and run['checks'] == checks
            assert run['addressSpacesRetired'] == (suffix == 'first')
    archive_path = Path(str(args.prefix) + '-source.zip')
    assert not archive_path.exists(), 'never overwrite frozen evidence'
    frozen = {}
    with zipfile.ZipFile(archive_path, 'w', zipfile.ZIP_DEFLATED) as archive:
        for suffix, data in reports.items():
            dist = Path(data['linkCommand'][-1]).parent
            for name, digest in data['sourceBindings'].items():
                snapshot = dist / 'source-snapshot' / Path(name).name
                assert sha(snapshot) == digest
                target = suffix + '/' + snapshot.name
                archive.write(snapshot, target)
                frozen[target] = digest
    # Verify the accepted native deferred-free implementation used by the
    # composed physmem unit, in addition to observing its actual g_free calls.
    inventory = json.loads((Path(__file__).resolve().parents[2] / 'build/audit/p5-host-audio-inventory.json').read_text())
    physmem = next(Path(p) for p in normal['sourceBindings'] if p.replace('\\', '/').endswith('/system/physmem.c'))
    native_root = physmem.parent.parent
    include_hashes = {}
    for name in ('system/lqemu-cpu-address-space-retire.inc',
                 'system/lqemu-cpu-address-space-exit.inc', 'include/lqemu/cpu-address-space-exit.h'):
        assert sha(native_root / name) == inventory['includes'][name]['sha256']
        include_hashes[name] = sha(native_root / name)
    result = dict(passed=True, inputs=inputs, mmioNs=expected, controls=3,
                  nativeDeferredFreeIncludesVerified=include_hashes,
                  archive=str(archive_path), archiveSha256=sha(archive_path), frozenSources=frozen,
                  analyzerSha256=sha(Path(__file__)),
                  scope='One private Cortex-M4F AS: last listener commit precedes slot free; a held reader prevents AS/storage reclamation; actual g_free calls precede receipt. Two clocks, three negative controls and both prior paths. CPU/TCG/backing, nested FlatView callbacks, module unload and partial-realization rollback are not accepted here.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('ARM private AS campaign:', result['passed'], 'MMIO ns:', expected)


if __name__ == '__main__':
    main()
