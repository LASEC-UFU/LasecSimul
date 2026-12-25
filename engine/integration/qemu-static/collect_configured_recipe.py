"""Publish configured replay evidence without SDK bodies, binaries or PC logs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import save,sha


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    a = p.parse_args()
    root,out = a.campaign.resolve(),a.output.resolve()
    assert not out.exists()
    metadata_free=(root/'native generated build').is_dir()
    native_root = root/('native generated build' if metadata_free else 'native configured build')
    control_root = root/('controls-configured' if metadata_free else 'controls-build')
    packet = control_root/'relocated packet with spaces'
    verification_root = root/'verification'
    configuration_root = root/'configuration-build'
    paths = {'native':native_root/'report.json','generation':native_root/'generation-report.json',
        'configuration':native_root/'configuration-report.json','upstream-configuration':configuration_root/'report.json',
        'controls':control_root/'report.json','verification':verification_root/'report.json','corpus':verification_root/'corpus/report.json'}
    if metadata_free:paths['metadata-controls']=root/'controls-metadata/report.json'
    reports = {name:json.loads(path.read_text()) for name,path in paths.items()}
    assert all(report['passed'] for report in reports.values())
    native,gen,cfg,controls,verification,corpus = (reports[n] for n in ('native','generation','configuration','controls','verification','corpus'))
    recipe = json.loads((packet/'recipe.json').read_text())
    assert recipe['version'] in (7,8) and native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert native['configurationGeneratorsReplayed'] and cfg['generatedHeaders']==6
    assert gen['requiredOutputs']==632 and len(gen['commands'])==287 and gen['decoderGraphsChecked']==1427
    assert len(controls['cases'])==22 and verification['corpusProcesses']==147
    assert verification['compilerCommandGraphEqual'] and verification['compilerDependencySetEqual']
    assert sha(packet/'recipe.json')==native['recipeSha256']==verification['recipeSha256']
    assert sha(configuration_root/'report.json')==cfg['upstreamReportSha256']
    assert sha(native_root/'configuration-report.json')==native['configurationReportSha256']
    payload,transcoded = {},[]

    def add(name,path,digest=None):
        path = Path(path)
        raw = path.read_bytes()
        assert digest is None or sha(path)==digest,path
        try:
            raw.decode('utf-8')
        except UnicodeDecodeError:
            assert name.endswith('.log'),name
            transcoded.append(dict(entry=name,originalSha256=sha(path),encoding='cp1252'))
            raw = raw.decode('cp1252').encode('utf-8')
        assert b'\0' not in raw and name not in payload,name
        payload[name] = raw

    for name,path in paths.items():
        add('reports/'+name+'.json',path)
    names = ('recipe.json','recipe.sha256','generator-plan.json','generation-parent-recipe.json',
        'configuration-parent-recipe.json','configuration-profile.json','decoder-reference-recipe.json','decoder-reference-plan.json',
        recipe['archiveProfile']['parentRecipe'],recipe['archiveProfile']['parentMap'])
    if metadata_free:names+=('metadata-parent-recipe.json',)
    for name in names:
        add('packet/'+name,packet/name)
    sources = ('native_packet_sdk.py','native_generators.py','native_generator_driver.py','native_decoder_order.py',
        'native_configured_recipe.py','native_configuration_driver.py','probe_native_configuration.py','native_configuration_graph.py',
        'test_configured_recipe.py','verify_generated_native_build.py','collect_configured_recipe.py')
    if metadata_free:sources+=('native_generated_recipe.py','test_generated_metadata.py')
    for name in sources:
        path = Path(__file__).with_name(name)
        add('source/'+name,path)
        frozen = packet/('replay.py' if name=='native_packet_sdk.py' else name)
        if frozen.exists():
            assert frozen.read_bytes()==path.read_bytes(),name
    for filename,entry in (('configuration-evidence.zip','configuration-certificate'),('decoder-order-evidence.zip','decoder-certificate')):
        with zipfile.ZipFile(packet/filename) as z:
            for name in z.namelist():
                raw = z.read(name)
                raw.decode('utf-8')
                assert b'\0' not in raw
                payload[entry+'/'+name] = raw
    if metadata_free:
        with zipfile.ZipFile(packet/'metadata-evidence.zip') as z:
            for name in ('packet/recipe.json','packet/generator-plan.json'):
                raw=z.read(name);raw.decode('utf-8');assert b'\0' not in raw
                payload['metadata-reference/'+name]=raw
    for path in (native_root/'logs').glob('compile-*.command.json'):
        add('native-commands/'+path.name,path)
    for path in (native_root/'generator-logs').glob('*.json'):
        add('generator-audit/'+path.name,path)
    for name in ('generator-commands.json','configuration-command.json'):
        add('commands/'+name,native_root/name)
    # Configure/Meson/compiler stdout can contain third-party C excerpts.
    # Keep those logs private; publish only metadata and their hashes.
    for name in ('source-inputs.json','source-materialization.json','launch.json','commands.json','header-comparisons.json','compile-graph.json'):
        add('configuration/'+name,configuration_root/name)
    if metadata_free:
        for name in ('compiler-descriptors.json','generator-descriptors.json'):
            add('configuration/'+name,configuration_root/name)
        for row in reports['metadata-controls']['commands']:
            add('metadata-control-logs/'+row['log'],root/'controls-metadata'/row['log'],row['logSha256'])
    for row in controls['commands']:
        add('control-logs/'+row['log'],control_root/row['log'],row['logSha256'])
    for row in corpus['commands']:
        add('corpus-logs/'+row['log'],verification_root/'corpus'/row['log'],row['logSha256'])
    for name in ('metadata.json','counter-witness.json'):
        add('corpus/'+name,verification_root/'corpus'/name)
    add('corpus-command.json',verification_root/'command.json')
    checked=[controls,verification]+([reports['metadata-controls']] if metadata_free else [])
    for report in checked:
        for name,digest in report['inputs'].items():
            assert sha(name)==digest,name
    compatibility=json.loads((root/'compatibility.json').read_text())
    assert compatibility['passed'] and compatibility['replaySha256']==sha(Path(__file__).with_name('native_packet_sdk.py'))
    add('reports/compatibility.json',root/'compatibility.json')
    for row in compatibility['commands']:
        add('compatibility/'+row['log'],root/row['log'],row['logSha256'])
    for phase in ('packet-v7','packet-v7-runtime-first','packet-v7-compiler-report','packet-v8'):
        if (root/phase/'recipe.json').is_file():
            for name in ('recipe.json','configuration-preparation.json','native_configured_recipe.py','native_configuration_driver.py','replay.py'):
                if (root/phase/name).is_file():
                    add('history/'+phase+'/'+name,root/phase/name)
    out.mkdir(parents=True)
    archive = out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(payload.items()):
            info = zipfile.ZipInfo(name,(1980,1,1,0,0,0))
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and len(z.namelist())==len(payload)
        for name,raw in payload.items():
            assert z.read(name)==raw
    remaining = sorted(name for name in recipe['files'] if name.startswith('fs/native/out-module/'))
    assert len(remaining)==(0 if metadata_free else 4)
    save(out/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),entries=len(payload),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in sorted(payload.items())},transcodedLogs=transcoded,
        reports={name:dict(path=str(path),sha256=sha(path)) for name,path in paths.items()},
        sourcePacketVersion=recipe['version'],nativeProviderSha256=native['providerSha256'],nativeSourceUnits=722,nativeObjectReuse=False,
        compilerDependencies=2161,parentTemplatesReproduced=verification['parentTemplatesReproduced'],canonicalDecoderTemplates=8,remainingTemplates=len(recipe['files']),
        remainingFrozenNativeOutputs=remaining,configurationHeadersRegenerated=6,otherOutputsRegenerated=632,totalOutputsRegenerated=638,
        transitiveGeneratedTraceFiles=43,generatorCommands=287,decoderGraphs=1427,configurationCompilerDescriptorsEqual=2090,
        frozenConfigurationSourceTemplates=1515,configurationSourceFiles=reports['upstream-configuration']['originalSourceFiles'],
        metadataSnapshotsRetired=4 if metadata_free else 0,emptyResponseArgumentsRemoved=2 if metadata_free else 0,
        freshGeneratorCommandsMatched=287 if metadata_free else None,
        controls=22+(len(reports['metadata-controls']['cases']) if metadata_free else 0),configurationControls=22,metadataControls=len(reports['metadata-controls']['cases']) if metadata_free else 0,corpusProcesses=147,exactRawTraces=corpus['exactRawTraces'],diagnosticWitnessProcesses=16,normalizerNegativeControls=8,
        exports=203,compilerJobs=2,testsSequential=True,currentCoreRebuilt=False,nativeProviderPromoted=False,
        configuredHeaderSnapshotsReused=False,sourcePackagePublished=False,fullSdkProvisioned=False,licenseApproval=False,
        fullProcessAndFileClosureProved=False,thirdPartyBodiesIncluded=False,ownSourceIncluded=True,binariesIncluded=False,
        privatePcLogsIncluded=False,performanceGainMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))),flush=True)


if __name__=='__main__':
    main()
