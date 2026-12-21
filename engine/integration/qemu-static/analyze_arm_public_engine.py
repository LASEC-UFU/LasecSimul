"""Audit the experimental public checked ARM provider and its native clock.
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
    parser.add_argument('--portable', type=Path, required=True)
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
        assert report['passed'] and all(r['passed'] and not r['timedOut'] for r in report['runs'])
        return report

    positive = load('final')
    no_assertions = load('no-assertions')
    fractional = load('fractional')
    assert fractional['publicHz'] == 168000000 and fractional['publicRational']
    assert len(fractional['runs']) == 1 and fractional['runs'][0]['clock'] == 'rational'
    assert not positive['runtimeNoAssertions'] and no_assertions['runtimeNoAssertions']
    for report in (positive, no_assertions, fractional):
        assert report['publicEngine'] and not report['publicFailures']
        assert [r['clock'] for r in report['runs']] == (['rational'] if report is fractional else ['legacy', 'rational'])
        for run in report['runs']:
            assert run['returncode'] == 0 and run['checks'] >= 200
            assert re.search(r'ARM public engine complete: checks=\d+ api=2 guest=39 mmio=2 service=explicit systick=1 idleInstructions=0 handleFreed=1 graphFreed=1 joined=1 codeFreed=1', run['output'])
            assert re.findall(r'ARM public MMIO: write=(\d) cycle=(\d+) value=(\d+)',run['output']) == [('1','6','42'),('0','7','99')]
            assert 'RCU recursive drain selftest callbacks=128' in run['output']
    failures = load('failures')
    assert failures['publicFailures'] and len(failures['runs']) == 22
    assert {(r['clock'],r['failedStage']) for r in failures['runs']} == {
        (clock,stage) for clock in ('legacy','rational') for stage in range(1,12)}
    for run in failures['runs']:
        assert run['returncode'] == 0
        assert f"ARM public failure complete: stage={run['failedStage']} handleCleared=1 graphs=0 cpu=0 joined=1 guest=0" in run['output']
    for label, control, fault in (
            ('negative-version','api-version','!lq_cpu_engine("tcg-arm") && !lq_cpu_engine_checked("tcg-arm",1)'),
            ('negative-service','api-service','public_api->run(public_cpu,1,&service)==LQ_CPU_RUN_SERVICE && !service.has_stop'),
            ('negative-close','api-close','public_cpu && (status==-EAGAIN || status==-EBUSY)'),
            ('negative-idle','api-idle-counter','public_cycles()==cycles+bounded.cycles && (uint64_t)icount_get_raw()==raw_before'),
            ('negative-kick','api-kick','idle_status==0 && idle.cycles<=64 && idle.cycles && idle.wakeup'),
            ('negative-stop','api-stop','public_api->idle(public_cpu,64,&stopped)==-EAGAIN && stopped.cycles==123 && stopped.wakeup')):
        report = load(label)
        assert report['control'] == control and report['publicEngine']
        assert [r['clock'] for r in report['runs']] == ['legacy','rational']
        for run in report['runs']:
            assert run['returncode'] != 0 and run['expectedFault'] == fault and fault in run['output']
            assert 'ARM public engine complete:' not in run['output']
    for label,control,fault in (
            ('negative-ceil','api-ceil','public_api->idle(public_cpu,2,&bounded)==0 && bounded.cycles==2 && !bounded.wakeup'),
            ('negative-phase','api-no-publish','lq_clock_compare(&phase.own,&phase.global)==0')):
        report = load(label)
        assert report['control'] == control and report['publicHz'] == 168000000 and report['publicRational']
        assert len(report['runs']) == 1 and report['runs'][0]['clock'] == 'rational'
        run = report['runs'][0]
        assert run['returncode'] != 0 and run['expectedFault'] == fault and fault in run['output']
    ops = load('regression-ops')
    assert ops['runtimeOperations'] and len(ops['runs']) == 2
    for run in ops['runs']:
        assert run['returncode'] == 0
        assert 'rawPreserved=1 ramPreserved=1 nativeLoads=0' in run['output']
        assert 'guest=26 cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2' in run['output']
    core = load('regression-core')
    assert core['comparePrepared'] and len(core['runs']) == 4
    assert {(r['clock'],r['runTransaction']) for r in core['runs']} == {
        (clock,transaction) for clock in ('legacy','rational') for transaction in (False,True)}
    oracle = [('0','1','3','250'),('0','0','4','312'),('2','1','3','812'),('2','0','4','875')]
    for run in core['runs']:
        assert run['returncode'] == 0 and run['runtimeFreed']
        assert re.findall(r'ARM core MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)',run['output']) == oracle
    restore = load('regression-restore')
    assert restore['restoreCore'] and len(restore['runs']) == 2
    for run in restore['runs']:
        assert run['returncode'] == 0 and run['coreRestored'] and run['runtimeFreed']
    for report in (no_assertions,fractional,failures,ops,core,restore):
        for key in ('baseIdentity','baseObjectsSha256','acceptanceSha256','inventorySha256'):
            assert report[key] == positive[key]
    portable = json.loads(bind(args.portable/'result.json').read_text())
    manifest = json.loads(bind(args.portable/'prebuild-sources.json').read_text())
    assert portable['passed'] and not portable['returncode'] and manifest == portable['sourceBindings']
    with zipfile.ZipFile(bind(args.portable/'prebuild-sources.zip')) as archive:
        for index,(name,digest) in enumerate(manifest.items()):
            assert hashlib.sha256(archive.read(str(index))).hexdigest() == digest and sha(name) == digest
    assert sha(bind(portable['executable'])) == portable['executableSha256']
    assert b'cpu_api_test: ok' in bind(args.portable/'run.log').read_bytes()
    preserved = json.loads(bind(args.preserved).read_text())
    assert len(preserved) == 5
    for entry in preserved:
        assert sha(bind(entry['path'])) == entry['sha256']
    result = dict(passed=True,positive_cases=27,negative_cases=14,regression_cases=8,portable_cases=1,
                  frozen_sources=len(positive['sourceBindings']),inputs=inputs,
                  scope='Experimental checked API v2 ARM provider, exclusive native time/idle/SysTick and terminal closure; production Core/owned queue/multiple runtimes/licensing and global stage acceptance remain open')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k!='inputs'},indent=2))


if __name__ == '__main__':
    main()
