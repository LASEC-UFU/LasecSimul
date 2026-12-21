"""Audit checked instance operations on the owned ARM runtime.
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
    parser.add_argument('--preserved', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    assert not args.output.exists()
    inputs = {str(Path(__file__).resolve()): sha(__file__)}

    def bind(path):
        path = Path(path)
        inputs[str(path)] = sha(path)
        return path

    def load(label):
        folder = Path(str(args.prefix)+'-'+label)
        report = json.loads(bind(folder.with_suffix('.json')).read_text())
        manifest = json.loads(bind(folder/'prebuild-sources.json').read_text())
        members = json.loads(bind(folder/'prebuild-source-members.json').read_text())
        assert manifest == report['sourceBindings'] and set(manifest) == set(members)
        with zipfile.ZipFile(bind(folder/'prebuild-sources.zip')) as archive:
            assert set(archive.namelist()) == set(members.values())
            for name, digest in manifest.items():
                assert hashlib.sha256(archive.read(members[name])).hexdigest() == digest
                assert sha(name) == digest, name
        assert sha(bind(folder/'core-test.exe')) == report['executableSha256']
        assert sha(bind(folder/'core-test.map')) == report['linkMapSha256']
        link_map = (folder/'core-test.map').read_text()
        for name in ('gdbstub/gdbstub.c', 'target/arm/gdbstub.c'):
            assert report['nativeSources'][name]['object'] not in link_map
        assert report['passed'] and all(r['passed'] and not r['timedOut'] for r in report['runs'])
        return report

    oracle = [(0, 1, 3, 250), (0, 0, 4, 312), (2, 1, 3, 812), (2, 0, 4, 875)]

    def mmio(run, label):
        assert [tuple(map(int, m)) for m in re.findall(
            r'ARM '+label+r' MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', run['output'])] == oracle

    positive = load('final')
    no_assertions = load('no-assertions')
    assert not positive['runtimeNoAssertions'] and no_assertions['runtimeNoAssertions']
    receipt = ('ARM instance operations complete: guest=26 registers=1 memory=1 break=1 watch=1 '
               'invalidate=1 nativeRestore=1 coreRestore=1 refusals=1 rawPreserved=1 ramPreserved=1 nativeLoads=0')
    for report in (positive, no_assertions):
        assert report['runtimeOperations'] and report['runtimeBridge']
        assert [r['clock'] for r in report['runs']] == ['legacy', 'rational']
        for run in report['runs']:
            assert run['returncode'] == 0 and run['checks'] >= 200
            assert receipt in run['output']
            assert re.search(r'ARM runtime bridge complete: checks=\d+ guest=26 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2', run['output'])
            assert 'RCU recursive drain selftest callbacks=128' in run['output']
            mmio(run, 'instance')
    for label, control, fault in (
            ('negative-owner', 'ops-ignore-owner', 'lq_tcg_arm_instance_get_reg(opaque,0,&value,&bits)==-EPERM'),
            ('negative-watch', 'ops-skip-watch', 'count<=expected'),
            ('negative-invalidate', 'ops-skip-invalidate', 'ops_reg(0,32)==9'),
            ('negative-load', 'ops-skip-load', 'lq_tcg_arm_instance_load(in,bad,needed)==-EBADMSG && ops_reg(0,32)==0xaa')):
        report = load(label)
        assert report['control'] == control and report['runtimeOperations']
        assert [r['clock'] for r in report['runs']] == ['legacy', 'rational']
        for run in report['runs']:
            assert run['returncode'] != 0 and run['expectedFault'] == fault and fault in run['output']
            assert 'ARM instance operations complete:' not in run['output']
    bridge = load('regression-bridge')
    assert bridge['runtimeBridge'] and not bridge['runtimeOperations'] and len(bridge['runs']) == 2
    for run in bridge['runs']:
        assert run['returncode'] == 0 and 'guest=16 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2' in run['output']
        mmio(run, 'instance')
    failures = load('regression-failures')
    assert failures['runtimeFailures'] and len(failures['runs']) == 22
    assert {(r['clock'], r['failedStage']) for r in failures['runs']} == {
        (clock, stage) for clock in ('legacy', 'rational') for stage in range(1, 12)}
    for run in failures['runs']:
        assert run['returncode'] == 0 and 'ARM runtime failure complete:' in run['output']
        assert 'handleCleared=1 graphs=0 cpu=0 joined=1 codeFreed=1 guest=0' in run['output']
    core = load('regression-core')
    assert core['comparePrepared'] and len(core['runs']) == 4
    assert {(r['clock'], r['runTransaction']) for r in core['runs']} == {
        (clock, transaction) for clock in ('legacy', 'rational') for transaction in (False, True)}
    for run in core['runs']:
        assert run['returncode'] == 0
        assert all(run[k] for k in ('cpuFreed', 'graphFreed', 'backingFreed', 'runtimeFreed', 'mappingsFreed'))
        mmio(run, 'core')
    restore = load('regression-restore')
    assert restore['restoreCore'] and len(restore['runs']) == 2
    for run in restore['runs']:
        assert run['returncode'] == 0 and run['coreRestored'] and run['runtimeFreed']
    for report in (no_assertions, bridge, failures, core, restore):
        for key in ('baseIdentity', 'baseObjectsSha256', 'acceptanceSha256', 'inventorySha256'):
            assert report[key] == positive[key]
    preserved = json.loads(bind(args.preserved).read_text())
    assert len(preserved) == 5
    for entry in preserved:
        assert sha(bind(entry['path'])) == entry['sha256']
    result = dict(passed=True, positive_cases=4, negative_cases=8, regression_cases=30,
                  frozen_sources=len(positive['sourceBindings']), inputs=inputs,
                  scope='Checked instance register/debug/point/snapshot forwarding through the owned runtime; public factory/configuration and complete Core integration remain open')
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps({k: v for k, v in result.items() if k != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
