"""Bind a generator-based native build to the frozen ARM/Core corpus.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
from native_packet_sdk import packet, sha, save
from native_generators import substitute
from test_context_retirement import verify


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('packet', 'native', 'parent-native', 'reference-equivalence', 'output'):
        p.add_argument('--'+name, type=Path, required=True)
    a = p.parse_args()
    out = a.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    recipe = packet(a.packet.resolve())
    new = json.loads(a.native.read_text())
    old = json.loads(a.parent_native.read_text())
    reference = json.loads(a.reference_equivalence.read_text())
    root = Path(__file__).resolve().parents[3]
    manifest_file = root/'docs/auditoria/execucao/r02-perfil-link-arm/manifesto.json'
    manifest = json.loads(manifest_file.read_text())
    assert sha(a.reference_equivalence) == manifest['entrySha256']['reports/equivalence.json']
    assert sha(a.parent_native) == manifest['entrySha256']['reports/native.json']
    assert new['passed'] and old['passed'] and reference['passed'] and recipe['version'] in (4,5,6,7,8)
    assert not new['nativeObjectReuse'] and new['sourceUnits'] == len(new['objectHashes']) == 722
    assert new['qapiAndTraceRegenerated'] and new['configurationGeneratorsReplayed']==(recipe['version'] in (7,8))
    assert new['recipeSha256'] == sha(a.packet/'recipe.json')
    verify(old)
    verify(new)
    old_output, new_output = a.parent_native.resolve().parent, a.native.resolve().parent
    old_source, new_source = old_output/'source', new_output/'source'
    old_sdk, new_sdk = Path(old['sdkRoot']), Path(new['sdkRoot'])
    old_dependencies = {substitute(name.encode(), old_source, old_output, old_sdk).decode() for name in old['dependencyHashes']}
    new_dependencies = {substitute(name.encode(), new_source, new_output, new_sdk).decode() for name in new['dependencyHashes']}
    assert old_dependencies == new_dependencies and len(new_dependencies) == 2161
    for before, after in zip(old['commands'], new['commands'], strict=True):
        normalize = lambda row, source, output, sdk: {k: [substitute(v.encode(), source, output, sdk).decode() for v in value] if isinstance(value, list)
            else substitute(value.encode(), source, output, sdk).decode() if isinstance(value, str) else value for k, value in row.items()}
        assert normalize(before, old_source, old_output, old_sdk) == normalize(after, new_source, new_output, new_sdk)
    compiled = [row for row in new['executions'] if row['name'].startswith('compile-')]
    assert len(compiled) == 722 and len({row['name'] for row in compiled}) == 722
    assert all(Path(name).resolve().is_relative_to(new_output) for name in new['objectHashes'])
    if recipe['version'] in (7,8):
        assert sha(new_output/'configuration-report.json')==new['configurationReportSha256']
        configuration=json.loads((new_output/'configuration-report.json').read_text())
        assert configuration['passed'] and configuration['generatedHeaders']==6 and configuration['compilerDescriptorsEqual']==2090
        assert sha(configuration['upstreamReport'])==configuration['upstreamReportSha256']
    generation_file = new_output/'generation-report.json'
    generation = json.loads(generation_file.read_text())
    target_count = 632 if recipe['version'] in (6,7,8) else 624 if recipe['version']==5 else 604
    assert generation['passed'] and generation['requiredOutputs'] == target_count and not generation['generatedSnapshotsReused']
    assert sha(generation_file) == new['generationReportSha256']
    parent_recipe = json.loads((a.packet/recipe['generation']['parentRecipe']).read_text())
    from native_generators import decoder,validate
    plan = validate(a.packet.resolve(),recipe)
    for name, row in parent_recipe['files'].items():
        if recipe['version']==8 and name in recipe['metadata']['removed']:
            assert not (new_source/name[3:]).exists()
            continue
        file = new_source/name[3:]
        assert sha(file) == new['sourceHashes'][str(file)]
        assert __import__('hashlib').sha256(substitute(file.read_bytes(), new_source, new_output, new_sdk)).hexdigest() == (plan['targets'][name] if recipe['version'] in (6,7,8) and decoder(name) else row['templateSha256']), name
    removed_responses=0
    if recipe['version']==8:
        old_link=list(old['linkCommand'])
        for name in ('block.syms','qemu.syms'):
            assert (old_source/'native/out-module'/name).read_bytes()==b''
            assert old_link.count('@'+name)==1
            old_link.remove('@'+name)
            removed_responses+=1
        normal=lambda values,source,output,sdk:[substitute(v.encode(),source,output,sdk).decode() for v in values]
        assert normal(old_link,old_source,old_output,old_sdk)==normal(new['linkCommand'],new_source,new_output,new_sdk),'link response expansion differs'
    selected = {}
    for name, digest in reference['inputs'].items():
        path = Path(name)
        if path.suffix not in ('.json', '.zip'):
            continue
        assert sha(path) == digest, path
        if path.suffix == '.zip':
            selected['baseline-archive'] = path
        else:
            data = json.loads(path.read_text())
            if data.get('sourceUnits') == 916:
                selected['parent-native'] = path
            elif data.get('providerSha256') == reference['parentProviderSha256'] and 'runs' in data:
                selected['core-baseline'] = path
    assert set(selected) == {'baseline-archive', 'parent-native', 'core-baseline'}
    script = Path(__file__).with_name('test_native_sdk_equivalence.py')
    command = [sys.executable, script, '--native', a.native.resolve(), '--sdk-root', new_sdk, '--output', out/'corpus']
    for key, value in selected.items():
        command += ['--'+key, value]
    log = out/'corpus.log'
    with log.open('wb') as stream:
        result = subprocess.run(list(map(str, command)), stdout=stream, stderr=subprocess.STDOUT, timeout=1800)
    save(out/'command.json', dict(command=list(map(str, command)), returncode=result.returncode, log=log.name, logSha256=sha(log)))
    assert result.returncode == 0, log.read_text(errors='replace')[-4000:]
    corpus = json.loads((out/'corpus/report.json').read_text())
    assert corpus['passed'] and corpus['clientProcesses'] == 20 and corpus['schedulerProcesses'] == 12
    assert corpus['arduinoProcesses'] == 48 and corpus['halProcesses'] == 67
    inputs = {str(path.resolve()): sha(path) for path in (Path(__file__), script, a.native, a.parent_native, a.reference_equivalence,
        a.packet/'recipe.json', generation_file, manifest_file)}
    save(out/'report.json', dict(passed=True, inputs=inputs, recipeSha256=sha(a.packet/'recipe.json'),
        nativeProviderSha256=new['providerSha256'], generationReportSha256=sha(generation_file),
        nativeUnitsFreshlyCompiled=722, compilerCommandGraphEqual=True, compilerDependencySetEqual=True,
        parentTemplatesReproduced=len(parent_recipe['files'])-(8 if recipe['version'] in (6,7,8) else 0)-(4 if recipe['version']==8 else 0),
        parentDecoderTemplatesChanged=8 if recipe['version'] in (6,7,8) else 0,decoderCertificateMatched=recipe['version'] in (6,7,8), generatedOutputs=target_count, qapiTraceOutputsRegenerated=604,
        auxiliaryOutputsRegenerated=20 if recipe['version']>=5 else 0,decoderOutputsRegenerated=8 if recipe['version'] in (6,7,8) else 0,
        corpusReport=str(out/'corpus/report.json'), corpusReportSha256=sha(out/'corpus/report.json'),
        corpusProcesses=147, diagnosticWitnessProcesses=16, normalizerNegativeControls=8,
        configurationHeadersRegenerated=6 if recipe['version'] in (7,8) else 0,
        emptyResponseArgumentsRemoved=removed_responses,linkResponseExpansionEqual=recipe['version']==8,generatedMetadataInputsRetired=4 if recipe['version']==8 else 0,
        currentCoreRebuilt=False, allBuildVariantsAccepted=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, nativeUnits=722, corpusProcesses=147)), flush=True)


if __name__ == '__main__':
    main()
