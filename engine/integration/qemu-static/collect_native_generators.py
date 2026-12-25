"""Publish source-generation evidence without third-party source or binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import sha, save


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    a = p.parse_args()
    root, out = a.campaign.resolve(), a.output.resolve()
    assert not out.exists()
    native_dir = root/'native regenerated build'
    controls_dir = root/'controls-separated'
    verification_dir = root/'verification'
    packet = controls_dir/'relocated packet with spaces'
    native = json.loads((native_dir/'report.json').read_text())
    controls = json.loads((controls_dir/'report.json').read_text())
    verification = json.loads((verification_dir/'report.json').read_text())
    corpus = json.loads((verification_dir/'corpus/report.json').read_text())
    generation = json.loads((native_dir/'generation-report.json').read_text())
    recipe = json.loads((packet/'recipe.json').read_text())
    assert all(r['passed'] for r in (native, controls, verification, corpus, generation))
    assert native['sourceUnits'] == 722 and not native['nativeObjectReuse'] and native['qapiAndTraceRegenerated']
    plan = json.loads((packet/'generator-plan.json').read_text())
    remaining_native = sorted(n for n in recipe['files'] if n.startswith('fs/native/out-module/'))
    extended = recipe['version'] >= 5
    decoders = recipe['version']==6
    outputs, commands, cases = (632,287,18) if decoders else (624, 279, 14) if extended else (604, 259, 12)
    assert generation['requiredOutputs'] == outputs and len(generation['commands']) == commands
    assert len(controls['cases']) == cases and verification['corpusProcesses'] == 147
    assert verification['compilerCommandGraphEqual'] and verification['compilerDependencySetEqual']
    assert sha(packet/'recipe.json') == native['recipeSha256'] == verification['recipeSha256']
    payload, transcoded = {}, []

    def add(name, path, digest=None):
        path = Path(path)
        raw = path.read_bytes()
        if digest:
            assert sha(path) == digest, path
        try:
            raw.decode('utf-8')
        except UnicodeDecodeError:
            assert name.endswith('.log'), name
            transcoded.append(dict(entry=name, originalSha256=sha(path), encoding='cp1252'))
            raw = raw.decode('cp1252').encode('utf-8')
        assert b'\0' not in raw and name not in payload, name
        payload[name] = raw

    for name, path in (('native', native_dir/'report.json'), ('generation', native_dir/'generation-report.json'),
                       ('controls', controls_dir/'report.json'), ('verification', verification_dir/'report.json'),
                       ('corpus', verification_dir/'corpus/report.json')):
        add('reports/'+name+'.json', path)
    for name in ('recipe.json', 'recipe.sha256', 'generator-plan.json', 'generation-parent-recipe.json',
                 recipe['archiveProfile']['parentRecipe'], recipe['archiveProfile']['parentMap']):
        add('packet/'+name, packet/name)
    source_names = ['native_packet_sdk.py','native_generators.py','native_generator_driver.py',
        'test_native_generators.py','verify_generated_native_build.py','collect_native_generators.py']
    if decoders:
        source_names.append('native_decoder_order.py')
        for name in ('decoder-reference-recipe.json','decoder-reference-plan.json'):
            add('packet/'+name,packet/name)
        assert sha(packet/'decoder-order-evidence.zip')==generation['decoderCertificateSha256']
        with zipfile.ZipFile(packet/'decoder-order-evidence.zip') as certificate:
            for name in certificate.namelist():
                raw = certificate.read(name)
                raw.decode('utf-8')
                assert b'\0' not in raw
                payload['decoder-certificate/'+name] = raw
    for name in source_names:
        path = Path(__file__).with_name(name)
        add('source/'+name, path)
        if name in ('native_packet_sdk.py', 'native_generators.py', 'native_generator_driver.py','native_decoder_order.py'):
            frozen = packet/('replay.py' if name == 'native_packet_sdk.py' else name)
            assert frozen.read_bytes() == path.read_bytes(), name
    for path in (native_dir/'logs').glob('*.command.json'):
        add('native-commands/'+path.name, path)
    for path in (native_dir/'generator-logs').glob('*.json'):
        add('generator-audit/'+path.name, path)
    add('generator-commands.json', native_dir/'generator-commands.json')
    for row in controls['commands']:
        add('control-logs/'+row['log'], controls_dir/row['log'], row['logSha256'])
    for path in (controls_dir/'audit-probes').glob('*.json'):
        add('audit-probes/'+path.name, path)
    for row in corpus['commands']:
        add('corpus-logs/'+row['log'], verification_dir/'corpus'/row['log'], row['logSha256'])
    for name in ('metadata.json', 'counter-witness.json'):
        add('corpus/'+name, verification_dir/'corpus'/name)
    add('corpus-command.json', verification_dir/'command.json')
    # Private failed packets retain raw SDK bodies locally. Only their own
    # replay scripts, metadata and structured audit reports are published.
    for phase in ('packet-v4', 'packet-v4-buffer-fixed', 'packet-v4-final', 'packet-v5', 'packet-v5-exit-fixed'):
        directory = root/phase
        for name in ('recipe.json', 'generator-plan.json', 'replay.py', 'native_generators.py', 'native_generator_driver.py'):
            if (directory/name).exists():
                add('history/'+phase+'/'+name, directory/name)
    if (root/'compatibility.json').exists():
        compatibility = json.loads((root/'compatibility.json').read_text())
        assert compatibility['passed']
        assert compatibility['replaySha256']==sha(Path(__file__).with_name('native_packet_sdk.py'))
        add('reports/compatibility.json',root/'compatibility.json')
        for row in compatibility['commands']:
            add('compatibility/'+row['log'],root/row['log'],row['logSha256'])
    for name in ('prototype-commands.json', 'prototype-retry-commands.json', 'prototype-complete-report.json',
                 'preflight-order-stop.json', 'launch.json', 'decoder-comparison.json'):
        if (root/name).exists():
            add('history/'+name, root/name)
    for phase in ('packet-v4-preparation-validation', 'packet-v4-buffer-fixed-preparation-validation',
                  'packet-v4-final-preparation-validation', 'packet-v5-preparation-validation',
                  'packet-v5-exit-fixed-preparation-validation'):
        directory = root/phase
        for name in ('generation-report.json', 'generator-commands.json'):
            if (directory/name).exists():
                add('history/'+phase+'/'+name, directory/name)
        if phase == 'packet-v5-preparation-validation':
            failure = directory/'generator-logs/279.json'
            if failure.exists():
                add('history/'+phase+'/failed-generator-audit.json', failure)
    for name, digest in verification['inputs'].items():
        assert sha(name) == digest, name
    for name, digest in controls['inputs'].items():
        assert sha(name) == digest, name
    out.mkdir(parents=True)
    archive = out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, raw in sorted(payload.items()):
            info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and len(z.namelist()) == len(payload)
        for name, raw in payload.items():
            assert z.read(name) == raw
    save(out/'manifesto.json', dict(passed=True, archive=archive.name, archiveSha256=sha(archive), entries=len(payload),
        entrySha256={name: hashlib.sha256(raw).hexdigest() for name, raw in sorted(payload.items())}, transcodedLogs=transcoded,
        reports={name:dict(path=str(path), sha256=sha(path)) for name, path in
            (('native', native_dir/'report.json'), ('verification', verification_dir/'report.json'), ('controls', controls_dir/'report.json'))},
        sourcePacketVersion=recipe['version'], nativeProviderSha256=native['providerSha256'], nativeSourceUnits=722, nativeObjectReuse=False,
        compilerDependencies=2161, originalTemplates=2099, remainingTemplates=len(recipe['files']), generatorInputsAdded=len(plan['addedInputs']),
        outputsRegenerated=outputs, auxiliaryOutputsRegenerated=20 if extended else 0,decoderOutputsRegenerated=8 if decoders else 0,
        parentTemplatesReproduced=verification['parentTemplatesReproduced'],decoderHistoricalTemplatesChanged=8 if decoders else 0,
        remainingFrozenNativeOutputs=remaining_native, generatorCommands=commands, transitiveGeneratedTraceFiles=len(generation['generatedHashes'])-outputs,
        pythonRuntimeFiles=len(generation['pythonRuntime']['files']), controls=cases, corpusProcesses=147,
        diagnosticWitnessProcesses=16, normalizerNegativeControls=8, exports=203, compilerJobs=2, testsSequential=True,
        thirdPartySourceAndSdkBodiesIncluded=False, ownReplaySourceBodiesIncluded=True, binariesIncluded=False, privatePcLogsIncluded=False,
        sourcePacketPublished=False, auxiliaryGeneratorsReplayed=extended, decoderGeneratorsReplayed=decoders,decoderCertificateSha256=generation.get('decoderCertificateSha256'), configurationGeneratorsReplayed=False, fullSdkProvisioned=False, currentCoreRebuilt=False,
        licenseApproval=False, performanceGainMeasured=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, entries=len(payload), archiveSha256=sha(archive))), flush=True)


if __name__ == '__main__':
    main()
