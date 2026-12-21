"""Audit descriptor-owned ARM instances, retirement receipts and real frees.
SPDX-License-Identifier: GPL-3.0-or-later
"""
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
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    assert not args.output.exists()
    inputs = {}

    def bind(path):
        path = Path(path)
        inputs[str(path)] = sha(path)
        return path

    def load_case(label):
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
        return report

    positive = load_case('final')
    assert positive['passed'] and positive['instance'] and positive['ownedPtimer']
    assert positive['ownedMappings'] and positive['chipConfig'] and positive['releaseRuntime']
    assert [run['clock'] for run in positive['runs']] == ['legacy', 'rational']
    oracle = [(0, 1, 3, 250), (0, 0, 4, 312), (2, 1, 3, 812), (2, 0, 4, 875)]
    checks = {}
    for run in positive['runs']:
        assert run['passed'] and run['returncode'] == 0 and not run['timedOut']
        assert run['instanceClosed'] and run['runtimeFreed'] and run['ownerFiberExited']
        assert run['checks'] > 11000
        output = run['output']
        for marker in (
                'ARM instance created: descriptorCopied=1 preflightDiscard=1 hz=16000000 irqs=96 priority=4 board=0',
                'ARM instance exit: foreign=accepted zeroBudget=exit',
                'ARM instance owner: closed=1 late=10000 guest=15 mmio=4 reset=1',
                'ARM instance exit: afterCpuFree=1000 rejected=1',
                'ARM instance host: cpuFreed=1 mapPin=waited corePin=refused graphFreed=1 instanceFreed=1 buffersFreed=2'):
            assert marker in output
        mmio = [tuple(map(int, fields)) for fields in re.findall(
            r'ARM instance MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', output)]
        assert mmio == oracle
        assert 'type=lqemu-tcg-arm-core ref=3 expected=2' in output
        checks[run['clock']] = run['checks']
    for label, control, fault in (
            ('final-negative-map', 'instance-skip-map-receipt', 'lq_tcg_arm_instance_try_dispose(&instance)==-EAGAIN'),
            ('final-negative-cpu', 'instance-early-cpu-release', 'qatomic_read(&observed_free[0])==1')):
        report = load_case(label)
        assert report['passed'] and report['instance'] and report['control'] == control
        assert [run['clock'] for run in report['runs']] == ['legacy', 'rational']
        for key in ('baseIdentity', 'baseObjectsSha256', 'acceptanceSha256', 'inventorySha256'):
            assert report[key] == positive[key]
        for run in report['runs']:
            assert run['passed'] and run['returncode'] != 0 and not run['timedOut']
            assert fault in run['output'] and 'ARM instance host:' not in run['output']
    regression = load_case('final-regression')
    assert regression['passed'] and not regression['instance'] and regression['comparePrepared']
    assert len(regression['runs']) == 4
    assert {(r['clock'], r['runTransaction']) for r in regression['runs']} == {
        (clock, mode) for clock in ('legacy', 'rational') for mode in (False, True)}
    for run in regression['runs']:
        assert run['passed'] and run['returncode'] == 0 and not run['timedOut']
        assert all(run[key] for key in ('cpuFreed', 'graphFreed', 'backingFreed', 'runtimeFreed', 'mappingsFreed'))
        mmio = [tuple(map(int, fields)) for fields in re.findall(
            r'ARM core MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', run['output'])]
        assert mmio == oracle and 'guest=15 mmio=4 irq=1 reset=1 retained=0' in run['output']
        assert run['checks'] == (10356 if run['runTransaction'] else 10306)
    result = dict(passed=True, instance_cases=2, negative_cases=4, regression_cases=4,
                  checks=checks, frozen_sources=len(positive['sourceBindings']),
                  instructions_per_case=15, mmio=oracle, inputs=inputs,
                  scope='Private ARM instance success lifecycle; public factory, partial-realization rollback and runtime recreation remain open')
    args.output.write_text(json.dumps(result, indent=2))
    print(json.dumps({k: v for k, v in result.items() if k != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
