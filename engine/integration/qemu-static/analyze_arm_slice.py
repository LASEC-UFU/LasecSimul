"""Audit complete ARM slice transactions against prepared execution and controls.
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
        path = Path(str(args.prefix) + '-' + label + '.json')
        report = json.loads(bind(path).read_text())
        folder = path.with_suffix('')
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
    assert positive['passed'] and positive['runTransaction'] and positive['comparePrepared']
    assert positive['ownedMappings'] and positive['ownedPtimer'] and positive['chipConfig']
    assert positive['releaseRuntime'] and len(positive['runs']) == 4
    assert {(r['clock'], r['runTransaction']) for r in positive['runs']} == {
        (clock, mode) for clock in ('legacy', 'rational') for mode in (False, True)}
    slices = {}
    mmio_oracle = [(0, 1, 3, 250), (0, 0, 4, 312), (2, 1, 3, 812), (2, 0, 4, 875)]
    for run in positive['runs']:
        assert run['passed'] and run['returncode'] == 0 and not run['timedOut']
        assert all(run[name] for name in ('devicesRetired', 'addressSpacesRetired', 'ownerFiberExited',
                   'cpuFreed', 'graphFreed', 'backingFreed', 'runtimeFreed', 'mappingsFreed'))
        output = run['output']
        assert 'guest=15 mmio=4 irq=1 reset=1 retained=0' in output
        assert 'format=3 hz=16000000 irqs=96 priority=4 board=0' in output
        actual = [tuple(map(int, fields)) for fields in re.findall(
            r'ARM core MMIO: phase=(\d+) write=(\d+) cycle=(\d+) ns=(\d+)', output)]
        assert actual == mmio_oracle
        receipt = re.search(r'ARM owned slices: count=(\d+) balanced=1 guest=15', output)
        if run['runTransaction']:
            assert receipt and int(receipt[1]) >= 9
            slices[run['clock']] = int(receipt[1])
            assert 'ARM slice entry: refused=7 zero=1 service=1 balanced=1' in output
            assert 'ARM slice CPU work: processed=1 beforeExecute=1' in output
            assert 'ARM slice breakpoint: stopped=1 instructions=0' in output
            assert output.count('ARM slice sleeping: zero=1 balanced=1') == 2
            contexts = re.findall(r'ARM slice MMIO context: .*active=(\d+) owner=(\d+) running=(\d+) canIo=(\d+) access=(\d+)', output)
            assert contexts == [('1', '1', '1', '1', '3')] * 4
        else:
            assert receipt is None and 'ARM slice entry:' not in output
    for label, control, fault in (
            ('final-negative-finish', 'slice-skip-process', 'pair_prepares==prepared+1 && pair_finishes==finished+1'),
            ('final-negative-work', 'slice-skip-work', 'slice_work==1')):
        negative = load_case(label)
        assert negative['passed'] and negative['control'] == control and len(negative['runs']) == 2
        for key in ('baseIdentity', 'baseObjectsSha256', 'inventorySha256', 'acceptanceSha256'):
            assert negative[key] == positive[key]
        for run in negative['runs']:
            assert run['passed'] and run['returncode'] != 0 and not run['timedOut']
            assert fault in run['output'] and 'ARM owned slices:' not in run['output']
    result = dict(passed=True, positive_cases=4, negative_cases=4, owned_slices=slices,
                  instructions_per_case=15, mmio=mmio_oracle, inputs=inputs,
                  scope='Private ARM transaction, owned mappings and full terminal teardown; public CPU factory and runtime recreation remain open')
    args.output.write_text(json.dumps(result, indent=2))
    print(json.dumps({k: v for k, v in result.items() if k != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
