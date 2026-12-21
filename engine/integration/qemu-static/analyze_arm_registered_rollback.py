"""Audit registered pre-AS CPU rollback, RCU readers and five CPU timer frees. SPDX-License-Identifier: GPL-3.0-or-later."""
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
    assert positive['rollbackEmpty'] and positive['instance'] and positive['ownedPtimer']
    assert positive['ownedMappings'] and positive['releaseRuntime'] and positive['chipConfig']
    assert [r['clock'] for r in positive['runs']] == ['legacy', 'rational']
    oracle = [(0, 1, 3, 250), (0, 0, 4, 312), (2, 1, 3, 812), (2, 0, 4, 875)]
    for run in positive['runs']:
        assert run['returncode'] == 0 and run['instanceClosed'] and run['runtimeFreed'] and run['ownerFiberExited']
        for stage in (1, 2, 3, 4):
            assert ('ARM empty rollback: stage=%d cpuCreated=%d pin=refused reservedUntilFree=1 '
                    'coreFreed=1 instanceFreed=1 nameReleased=1' % (stage, stage >= 3)) in run['output']
        for marker in (
                'ARM unstarted rollback: cpuFreed=1 cpuPin=refused realizationMarker=refused sameRuntimeRetry=next',
                'ARM registered rollback: retired=1 vmstate=0 cache=0 timersFreed=5 cpuRetained=1',
                'ARM registered rollback: cpuFreed=1 cacheFreed=1 heldReader=1 grace=waited reservation=held sameRuntimeRetry=next',
                'ARM instance CPU timers: freed=5 callbacksDetached=1',
                'ARM instance exit: foreign=accepted zeroBudget=exit',
                'ARM instance owner: closed=1 late=10000 guest=15 mmio=4 reset=1',
                'ARM instance exit: afterCpuFree=1000 rejected=1',
                'ARM instance host: cpuFreed=1 mapPin=waited corePin=refused graphFreed=1 instanceFreed=1 buffersFreed=2'):
            assert marker in run['output']
        assert [tuple(map(int, m)) for m in re.findall(
            r'ARM instance MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', run['output'])] == oracle
    for label, control, fault in (
            ('negative-grace', 'registered-early-receipt', 'lq_tcg_arm_instance_rollback_registered(&failed)==-EAGAIN && failed'),
            ('negative-unregister', 'registered-skip-unregister', '!first_cpu && !cpu->tb_jmp_cache && !lqemu_vmstate_opaque_entries(cpu)'),
            ('negative-timers', 'registered-keep-timers', '!system->cpu->gt_timer[i] && qatomic_read(&observed_free[19+i])==1'),
            ('negative-normal-timers', 'registered-keep-normal-timers', 'qatomic_read(&observed_free[19+i])==(empty_rollback_mode?2:1)')):
        report = load(label)
        assert report['control'] == control and report['rollbackEmpty']
        assert [r['clock'] for r in report['runs']] == ['legacy', 'rational']
        for key in ('baseIdentity', 'baseObjectsSha256', 'acceptanceSha256', 'inventorySha256'):
            assert report[key] == positive[key]
        for run in report['runs']:
            assert run['returncode'] != 0 and fault in run['output']
            assert 'ARM instance host:' not in run['output']
    regression = load('regression')
    assert len(regression['runs']) == 4 and not regression['instance']
    assert {(r['clock'], r['runTransaction']) for r in regression['runs']} == {
        (c, t) for c in ('legacy', 'rational') for t in (False, True)}
    for run in regression['runs']:
        assert run['returncode'] == 0
        assert all(run[k] for k in ('cpuFreed', 'graphFreed', 'backingFreed', 'runtimeFreed', 'mappingsFreed'))
        assert run['checks'] == (10356 if run['runTransaction'] else 10306)
        assert [tuple(map(int, m)) for m in re.findall(
            r'ARM core MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', run['output'])] == oracle
    preserved = json.loads(bind(args.preserved).read_text())
    assert len(preserved) == 5
    for entry in preserved:
        assert sha(bind(entry['path'])) == entry['sha256']
    result = dict(passed=True, positive_cases=2, negative_cases=8, regression_cases=4,
                  frozen_sources=len(positive['sourceBindings']), inputs=inputs,
                  scope='Registered TCG CPU before AS/vCPU creation; later failures and runtime recreation remain open')
    args.output.write_text(json.dumps(result, indent=2))
    print(json.dumps({k: v for k, v in result.items() if k != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
