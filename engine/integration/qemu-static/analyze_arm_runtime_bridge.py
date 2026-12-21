"""Verify the owned ARM runtime bridge against frozen native evidence.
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

    oracle = [(0, 1, 3, 250), (0, 0, 4, 312), (2, 1, 3, 812), (2, 0, 4, 875)]

    def mmio(run, label):
        assert [tuple(map(int, m)) for m in re.findall(
            r'ARM '+label+r' MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', run['output'])] == oracle

    positive = load('final')
    assert positive['runtimeBridge'] and not positive['runtimeFailures']
    assert [r['clock'] for r in positive['runs']] == ['legacy', 'rational']
    for run in positive['runs']:
        assert run['returncode'] == 0
        mmio(run, 'instance')
        assert re.search(r'ARM runtime bridge complete: checks=\d+ guest=16 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2', run['output'])
        assert 'descriptorCopied=1 ownerCalls=1 foreignExit=1 reentry=refused' in run['output']
        assert 'ARM runtime bridge: ' in run['output'] and 'awake=1' in run['output']
        assert 'RCU recursive drain selftest callbacks=128' in run['output']

    failures = load('failures')
    assert failures['runtimeFailures'] and len(failures['runs']) == 22
    assert {(r['clock'], r['failedStage']) for r in failures['runs']} == {
        (clock, stage) for clock in ('legacy', 'rational') for stage in range(1, 12)}
    for run in failures['runs']:
        assert run['returncode'] == 0
        assert re.search(r'ARM runtime failure complete: checks=\d+ stage='+str(run['failedStage'])+
            r' handleCleared=1 graphs=0 cpu=0 joined=1 codeFreed=1 guest=0', run['output'])
        assert 'RCU recursive drain selftest callbacks=128' in run['output']
        if run['failedStage'] <= 4:
            assert 'Empty I/O cleanup synchronized; no CPU owner created' in run['output']
        else:
            assert 'vcpu fiber exited; RCU reader detached' in run['output']

    without_assertions = load('no-assertions')
    failed_without_assertions = load('no-assertions-failures')
    for report, original in ((without_assertions, positive), (failed_without_assertions, failures)):
        assert report['runtimeNoAssertions'] and report['runtimeBridge']
        assert report['runtimeFailures'] == original['runtimeFailures']
        assert len(report['runs']) == len(original['runs'])
        for run, reference in zip(report['runs'], original['runs']):
            assert (run['clock'], run['failedStage']) == (reference['clock'], reference['failedStage'])
            assert run['returncode'] == 0
            if report['runtimeFailures']:
                assert 'ARM runtime failure complete:' in run['output'] and 'guest=0' in run['output']
            else:
                mmio(run, 'instance')
                assert 'guest=16 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2' in run['output']

    for label, control, fault in (
            ('negative-owner', 'bridge-owner', '(intptr_t)qemu_thread_join(&foreign)==-EPERM'),
            ('negative-reentry', 'bridge-reentry', 'lq_tcg_arm_runtime_call(r,runtime_never_call,NULL)==-EBUSY'),
            ('negative-copy', 'bridge-copy', 'lq_tcg_arm_runtime_start(r)==0 && !bql_locked()')):
        report = load(label)
        assert report['runtimeBridge'] and report['control'] == control
        assert [r['clock'] for r in report['runs']] == ['legacy', 'rational']
        for run in report['runs']:
            assert run['returncode'] != 0 and run['expectedFault'] == fault and fault in run['output']
            assert 'ARM runtime bridge complete:' not in run['output']

    cpu = load('regression-cpu')
    assert cpu['failedMatrix'] and len(cpu['runs']) == 14
    assert {(r['clock'], r['failedStage']) for r in cpu['runs']} == {
        (clock, stage) for clock in ('legacy', 'rational') for stage in range(5, 12)}
    for run in cpu['runs']:
        assert run['returncode'] == 0 and run['runtimeFreed'] and run['ownerFiberExited']
        assert 'ARM failed owner: cpuFreed=1 graphFreed=1 instanceFreed=1 corePin=refused' in run['output']
    empty = load('regression-empty')
    assert empty['emptyMatrix'] and len(empty['runs']) == 4
    assert {(r['clock'], r['emptyRetries']) for r in empty['runs']} == {
        (clock, retry) for clock in ('legacy', 'rational') for retry in (False, True)}
    for run in empty['runs']:
        assert run['returncode'] == 0 and 'ARM empty runtime complete:' in run['output']
    instance = load('regression-instance')
    assert instance['rollbackEmpty'] and len(instance['runs']) == 2
    for run in instance['runs']:
        assert run['returncode'] == 0 and run['instanceClosed'] and run['runtimeFreed']
        assert 'ARM instance CPU timers: freed=5 callbacksDetached=1' in run['output']
        mmio(run, 'instance')
    core = load('regression-core')
    assert core['comparePrepared'] and len(core['runs']) == 4
    assert {(r['clock'], r['runTransaction']) for r in core['runs']} == {
        (clock, transaction) for clock in ('legacy', 'rational') for transaction in (False, True)}
    for run in core['runs']:
        assert run['returncode'] == 0
        assert all(run[k] for k in ('cpuFreed', 'graphFreed', 'backingFreed', 'runtimeFreed', 'mappingsFreed'))
        mmio(run, 'core')
    for report in (failures, without_assertions, failed_without_assertions, cpu, empty, instance, core):
        for key in ('baseIdentity', 'baseObjectsSha256', 'acceptanceSha256', 'inventorySha256'):
            assert report[key] == positive[key]
    preserved = json.loads(bind(args.preserved).read_text())
    assert len(preserved) == 5
    for entry in preserved:
        assert sha(bind(entry['path'])) == entry['sha256']
    result = dict(passed=True, positive_cases=48, negative_cases=6, regression_cases=24,
                  frozen_sources=len(positive['sourceBindings']), inputs=inputs,
                  scope='Private native IO/CPU-owner bridge and terminal cleanup; public vtable, recreation, module unload and complete Core integration remain open')
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps({k: v for k, v in result.items() if k != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
