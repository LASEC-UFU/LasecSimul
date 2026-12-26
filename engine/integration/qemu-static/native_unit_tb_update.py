"""Closed unit-grant TB hint update over the numeric Cortex-M4 snapshot recipe.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import shutil
from zipfile import ZipFile
from native_packet_sdk import child, packet, sha, save
from native_checkpoint_update import apply
from native_cpu_numeric_update import load as parent_load, PROFILE_SHA256 as BASE_UPDATE

KIND = 'arm-unit-grant-tb-hint-v8'
PROFILE_SHA256 = 'ce512312dde02706808f97258223289e912bf17faa0674abdd86fc39236ede7d'
REFERENCE_PROVIDER = '88bd490715d66df75213bd0481388791dc3a39de055dfb27060ac16e1ad5ac8f'
EVIDENCE_SHA256 = '1262bf54f26fd36532cfcbc54691a7f661ae8b86a7f4015f8119c5bb3a0b8046'
NAME = 'fs/project/engine/cpu/tcg/arm_slice.c'


def load(root, recipe, manifest):
    assert sha(manifest) == PROFILE_SHA256, 'unreviewed unit TB profile'
    data = json.loads(manifest.read_text(encoding='utf-8'))
    assert set(data) == {'version', 'kind', 'baseRecipeSha256', 'baseUpdate', 'baseUpdateSha256',
                         'referenceProviderSha256', 'referenceEvidenceSha256', 'updates'}
    assert data['version'] == recipe['version'] == 8 and data['kind'] == KIND
    assert data['baseRecipeSha256'] == sha(root / 'recipe.json')
    assert data['referenceProviderSha256'] == REFERENCE_PROVIDER and data['referenceEvidenceSha256'] == EVIDENCE_SHA256
    parent = child(manifest.parent, data['baseUpdate'])
    assert sha(parent) == data['baseUpdateSha256'] == BASE_UPDATE
    inherited = parent_load(root, recipe, parent)
    assert inherited['data']['version'] == 7 and len(inherited['payloads']) == 37
    assert set(data['updates']) == {NAME}
    row = data['updates'][NAME]
    assert set(row) == {'beforeSha256', 'afterSha256', 'payload', 'payloadSha256'}
    original = inherited['payloads'][NAME]
    assert hashlib.sha256(original).hexdigest() == row['beforeSha256']
    payload = child(manifest.parent, row['payload'])
    assert sha(payload) == row['payloadSha256']
    updated = apply(original, json.loads(payload.read_text(encoding='utf-8')))
    assert hashlib.sha256(updated).hexdigest() == row['afterSha256']
    result = dict(inherited['payloads'])
    result[NAME] = updated
    inputs = dict(inherited['inputs'])
    inputs.update({str(manifest): sha(manifest), str(payload): sha(payload), str(Path(__file__).resolve()): sha(__file__)})
    return dict(data=data, payloads=result, inputs=inputs,
        identity=dict(kind=KIND, baseRecipeSha256=data['baseRecipeSha256'], ownedUpdateSha256=sha(manifest)))


def prepare(args):
    from publish_unit_tb_hint import verify
    from probe_unit_tb_hint import candidate
    root = args.packet.resolve()
    recipe = packet(root)
    base = args.base_update.resolve()
    assert sha(base) == BASE_UPDATE
    inherited = parent_load(root, recipe, base)
    assert sha(args.evidence / 'manifesto.json') == EVIDENCE_SHA256
    checked = verify(args.evidence)
    assert checked['functionalProcesses'] == 232 and checked['publicAbiProcesses'] == 8 and checked['measuredWindows'] == 112
    manifest = json.loads((args.evidence / 'manifesto.json').read_text())
    with ZipFile(args.evidence / manifest['archive']) as archive:
        measured = archive.read('candidate/arm_slice.c')
        assert archive.read('source/probe_unit_tb_hint.py') == Path(__file__).with_name('probe_unit_tb_hint.py').read_bytes()
    project = Path(__file__).resolve().parents[3]
    after = (project / Path(NAME).relative_to('fs/project')).read_bytes()
    before = inherited['payloads'][NAME]
    assert after == measured == candidate(before.decode()).encode(), 'product differs from measured unit hint'
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    destination = output / 'base'
    destination.mkdir()
    shutil.copy2(base, destination / 'owned-update.json')
    for file in inherited['inputs']:
        file = Path(file)
        if file == base or not file.is_relative_to(base.parent):
            continue
        target = child(destination, file.relative_to(base.parent))
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(file, target)
    first, second = before.decode(), after.decode()
    delta = dict(normalizeNewlines=False, edits=[[i, j, second[k:l]] for tag, i, j, k, l in
        difflib.SequenceMatcher(None, first, second, autojunk=False).get_opcodes() if tag != 'equal'])
    assert apply(before, delta) == after
    payload = output / 'delta-0.json'
    save(payload, delta)
    profile = output / 'owned-update.json'
    save(profile, dict(version=8, kind=KIND, baseRecipeSha256=sha(root / 'recipe.json'),
        baseUpdate='base/owned-update.json', baseUpdateSha256=BASE_UPDATE, referenceProviderSha256=REFERENCE_PROVIDER,
        referenceEvidenceSha256=EVIDENCE_SHA256, updates={NAME: dict(beforeSha256=hashlib.sha256(before).hexdigest(),
            afterSha256=hashlib.sha256(after).hexdigest(), payload=payload.name, payloadSha256=sha(payload))}))
    print(json.dumps(dict(passed=True, sha256=sha(profile), updates=1, totalPayloads=37)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('packet', 'base-update', 'evidence', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    prepare(parser.parse_args())
