"""Audit terminal failed-CPU owner shutdown after native NVIC refusal. SPDX-License-Identifier: GPL-3.0-or-later."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix', type=Path, required=True)
    parser.add_argument('--preserved', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    assert not args.output.exists()
    inputs = {str(Path(__file__).resolve()): sha(__file__)}

    def bind(path):
        inputs[str(path)] = sha(path)
        return Path(path)

    def load(label):
        folder = Path(str(args.prefix) + '-' + label)
        report = json.loads(bind(folder.with_suffix('.json')).read_text())
        manifest = json.loads(bind(folder / 'prebuild-sources.json').read_text())
        members = json.loads(bind(folder / 'prebuild-source-members.json').read_text())
        assert manifest == report['sourceBindings'] and set(members) == set(manifest)
        with zipfile.ZipFile(bind(folder / 'prebuild-sources.zip')) as archive:
            assert set(archive.namelist()) == set(members.values())
            for name, digest in manifest.items():
                assert hashlib.sha256(archive.read(members[name])).hexdigest() == digest
                assert sha(name) == digest, name
        assert sha(bind(folder / 'core-test.exe')) == report['executableSha256']
        assert sha(bind(folder / 'core-test.map')) == report['linkMapSha256']
        assert report['passed'] and all(r['passed'] and not r['timedOut'] for r in report['runs'])
        return report

    positive = load('final')
    assert positive['failedOwner'] and positive['instance'] and positive['ownedPtimer']
    assert positive['ownedMappings'] and positive['releaseRuntime'] and positive['chipConfig']
    assert [r['clock'] for r in positive['runs']] == ['legacy', 'rational']
    oracle = [(0, 1, 3, 250), (0, 0, 4, 312), (2, 1, 3, 812), (2, 0, 4, 875)]
    markers = (
        'ARM failed owner: nativeNvicRefusal=1 cpuRealized=1 as=1 vcpu=1 published=0',
        'ARM failed owner: prepared=1 memoryPreserved=1 unpublished=1',
        'ARM failed owner: closed=1 asDetached=1 timersFreed=5 guest=0 late=10000',
        'ARM failed owner: awakeParked=1 nativeInstructions=0 hostMmio=0',
        'ARM failed owner: cpuFreed=1 graphFreed=1 instanceFreed=1 corePin=refused',
        'ARM failed owner: afterCpuFree=1000 rejected=1 nativeInstructions=0')
    for run in positive['runs']:
        assert run['returncode'] == 0 and run['runtimeFreed'] and run['ownerFiberExited']
        assert run['checks'] > 11000
        assert all(marker in run['output'] for marker in markers)
        assert 'ARM failed owner complete:' in run['output']
        assert 'type=lqemu-tcg-arm-core ref=3 expected=2' in run['output']
        assert not re.search(r'ARM (?:instance|core) MMIO:', run['output'])
    for label, control, fault in (
            ('negative-memory', 'failed-owner-keep-memory', '!lq_tcg_arm_core_memory(core)->container'),
            ('negative-clock', 'failed-owner-keep-clock', '!system->systick[M_REG_NS].cpuclk->callback && !system->systick[M_REG_NS].refclk->callback'),
            ('negative-prepare', 'failed-owner-keep-prepare', '!OBJECT(system)->parent && !DEVICE(system)->parent_bus && !DEVICE(&system->nvic)->parent_bus'),
            ('negative-as', 'failed-owner-skip-as', '!cpu->as && !cpu->cpu_ases && !cpu->cpu_ases_count')):
        report = load(label)
        assert report['control'] == control and report['failedOwner']
        assert [r['clock'] for r in report['runs']] == ['legacy', 'rational']
        for key in ('baseIdentity', 'baseObjectsSha256', 'acceptanceSha256', 'inventorySha256'):
            assert report[key] == positive[key]
        for run in report['runs']:
            assert run['returncode'] != 0 and fault in run['output']
            assert 'ARM failed owner complete:' not in run['output']
    regression = load('regression-core')
    assert len(regression['runs']) == 4 and not regression['instance']
    assert {(r['clock'], r['runTransaction']) for r in regression['runs']} == {
        (c, t) for c in ('legacy', 'rational') for t in (False, True)}
    for run in regression['runs']:
        assert run['returncode'] == 0
        assert all(run[k] for k in ('cpuFreed', 'graphFreed', 'backingFreed', 'runtimeFreed', 'mappingsFreed'))
        assert run['checks'] == (10356 if run['runTransaction'] else 10306)
        assert [tuple(map(int, m)) for m in re.findall(
            r'ARM core MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', run['output'])] == oracle
    instance = load('regression-instance')
    assert instance['instance'] and instance['rollbackEmpty'] and not instance['failedOwner']
    assert [r['clock'] for r in instance['runs']] == ['legacy', 'rational']
    for run in instance['runs']:
        assert run['returncode'] == 0 and run['instanceClosed'] and run['runtimeFreed'] and run['ownerFiberExited']
        assert 'ARM registered rollback: cpuFreed=1 cacheFreed=1 heldReader=1 grace=waited reservation=held sameRuntimeRetry=next' in run['output']
        assert 'ARM instance CPU timers: freed=5 callbacksDetached=1' in run['output']
        for stage in (1, 2, 3, 4):
            assert ('ARM empty rollback: stage=%d cpuCreated=%d pin=refused reservedUntilFree=1 '
                    'coreFreed=1 instanceFreed=1 nameReleased=1' % (stage, stage >= 3)) in run['output']
        assert [tuple(map(int, m)) for m in re.findall(
            r'ARM instance MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', run['output'])] == oracle
    preserved = json.loads(bind(args.preserved).read_text())
    assert len(preserved) == 5
    for entry in preserved:
        assert sha(bind(entry['path'])) == entry['sha256']
    result = dict(passed=True, positive_cases=2, negative_cases=8, regression_cases=6,
                  frozen_sources=len(positive['sourceBindings']), inputs=inputs,
                  scope='Terminal failed NVIC shutdown after realized CPU/AS/vCPU; later device shapes, public factory and recreation remain open')
    args.output.write_text(json.dumps(result, indent=2))
    print(json.dumps({k: v for k, v in result.items() if k != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
