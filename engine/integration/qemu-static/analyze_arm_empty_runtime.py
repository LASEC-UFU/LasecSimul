"""Audit empty-owner runtime cleanup, graph guards, RCU and actual code retirement. SPDX-License-Identifier: GPL-3.0-or-later."""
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
    assert positive['emptyRuntime'] and positive['emptyMatrix']
    assert len(positive['runs']) == 4
    assert {(r['clock'], r['emptyRetries']) for r in positive['runs']} == {
        (c, retry) for c in ('legacy', 'rational') for retry in (False, True)}
    for run in positive['runs']:
        assert run['returncode'] == 0
        retry = int(run['emptyRetries'])
        assert f'ARM empty runtime: graphs=0 cpu=0 owner=0 retries={retry}' in run['output']
        assert re.search(r'ARM empty runtime complete: checks=\d+ retries='+str(retry)+
            r' io=1 foreign=refused joined=1 codeFreed=1 contextsFreed=1 repeat=1 newCore=refused guest=0', run['output'])
        assert 'TCG contexts released contexts=0' in run['output']
        assert 'RCU recursive drain selftest callbacks=128' in run['output']
        assert 'Empty I/O cleanup synchronized; no CPU owner created' in run['output']
        if retry:
            assert 'ARM registered rollback: cpuFreed=1 cacheFreed=1 heldReader=1 grace=waited reservation=held sameRuntimeRetry=next' in run['output']
    history = load('started-owner')
    assert history['emptyRejectStarted'] and not history['emptyRuntime']
    assert [r['clock'] for r in history['runs']] == ['legacy', 'rational']
    for run in history['runs']:
        assert run['returncode'] == 0 and run['runtimeFreed'] and run['ownerFiberExited']
        assert 'ARM empty runtime history: pendingCpu=refused startedOwner=refused graphs=0 cpu=0' in run['output']
    for label, control, fault in (
            ('negative-graph', 'no-owner-graph', 'lq_tcg_empty_io_cleanup_begin()==-EBUSY && !lq_tcg_runtime_closing()'),
            ('negative-thread', 'no-owner-thread', '(intptr_t)foreign_result==-EPERM && !lqemu_inproc_io_cleanup_synchronized()'),
            ('negative-history', 'no-owner-history', 'lq_tcg_empty_io_cleanup_begin()==-EBUSY')):
        report = load(label)
        assert report['control'] == control
        assert [r['clock'] for r in report['runs']] == ['legacy', 'rational']
        for key in ('baseIdentity', 'baseObjectsSha256', 'acceptanceSha256', 'inventorySha256'):
            assert report[key] == positive[key]
        for run in report['runs']:
            assert run['returncode'] != 0 and fault in run['output']
    cpu = load('regression-cpu')
    assert cpu['failedMatrix'] and len(cpu['runs']) == 14
    assert {(r['clock'], r['failedStage']) for r in cpu['runs']} == {
        (c, stage) for c in ('legacy', 'rational') for stage in range(5, 12)}
    for run in cpu['runs']:
        assert run['returncode'] == 0 and run['runtimeFreed'] and run['ownerFiberExited']
        assert 'ARM failed owner: awakeParked=1 nativeInstructions=0 hostMmio=0' in run['output']
        assert 'ARM failed owner: cpuFreed=1 graphFreed=1 instanceFreed=1 corePin=refused' in run['output']
        if run['failedStage']==11:
            assert 'ARM failed CPU: vmstate=0 cacheFreed=1 list=0 cpuPin=refused mpuRetained=96' in run['output']
    oracle = [(0, 1, 3, 250), (0, 0, 4, 312), (2, 1, 3, 812), (2, 0, 4, 875)]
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
    result = dict(passed=True, positive_cases=6, negative_cases=6, regression_cases=20,
                  frozen_sources=len(positive['sourceBindings']), inputs=inputs,
                  scope='Empty-owner terminal IO/RCU/TCG retirement; module unload, public factory and recreation remain open')
    args.output.write_text(json.dumps(result, indent=2))
    print(json.dumps({k: v for k, v in result.items() if k != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
