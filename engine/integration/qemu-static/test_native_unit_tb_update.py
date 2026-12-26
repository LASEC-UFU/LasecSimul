"""Refuse altered v8 unit-TB profiles before invoking a compiler.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
from native_packet_sdk import packet, sha, save
from native_owned_update import load
from native_owned_bundle import inventory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('packet', 'update', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    root, manifest = args.packet.resolve(), args.update.resolve()
    recipe = packet(root)
    accepted = load(root, recipe, manifest)
    assert accepted['data']['version'] in (8,9)
    expected_payloads=40 if accepted['data']['version']==9 else 37
    assert len(accepted['payloads']) == expected_payloads
    before = inventory(manifest.parent)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    inputs = {str(file): sha(file) for file in (root / 'recipe.json', manifest, Path(__file__).resolve())}
    cases = []
    for kind in ('manifest', 'patch', 'base-manifest', 'base-payload', 'escape', 'rehashed-patch', 'kind', 'extra-field'):
        directory = out / kind
        shutil.copytree(manifest.parent, directory)
        file = directory / 'owned-update.json'
        data = json.loads(file.read_text())
        row = next(iter(data['updates'].values()))
        if kind == 'manifest':
            data['referenceProviderSha256'] = '0' * 64
            save(file, data)
        elif kind == 'patch':
            payload = directory / row['payload']
            payload.write_bytes(payload.read_bytes() + b' ')
        elif kind == 'base-manifest':
            parent = directory / data['baseUpdate']
            parent.write_bytes(parent.read_bytes() + b' ')
        elif kind == 'base-payload':
            parent = directory / data['baseUpdate']
            ancestor = json.loads(parent.read_text())
            payload = parent.parent / next(iter(ancestor['updates'].values()))['payload']
            payload.write_bytes(payload.read_bytes() + b' ')
        elif kind == 'escape':
            row['payload'] = '../outside.json'
            save(file, data)
        elif kind == 'kind':
            data['kind'] = 'arm-public-checkpoint-cpu-numeric-v7'
            save(file, data)
        elif kind == 'extra-field':
            data['unexpected'] = True
            save(file, data)
        else:
            payload = directory / row['payload']
            save(payload, dict(normalizeNewlines=False, edits=[[0, 0, '/* unreviewed */\n']]))
            row['payloadSha256'] = sha(payload)
            row['afterSha256'] = hashlib.sha256(b'changed').hexdigest()
            save(file, data)
        try:
            load(root, recipe, file)
        except AssertionError as error:
            cases.append(dict(name=kind, rejected=True, reason=str(error) or 'integrity assertion'))
        else:
            raise AssertionError('altered profile accepted: ' + kind)
    assert len(cases) == 8 and inventory(manifest.parent) == before
    assert len(load(root, recipe, manifest)['payloads']) == expected_payloads
    for file, digest in inputs.items():
        assert sha(file) == digest
    save(out / 'report.json', dict(passed=True, inputs=inputs, cases=cases, negativeControls=8,
        compilerInvoked=False, acceptedProfileUnchanged=True))
    print(json.dumps(dict(passed=True, negativeControls=8, compilerInvoked=False)))


if __name__ == '__main__':
    main()
