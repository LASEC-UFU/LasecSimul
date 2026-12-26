"""Publish configuration-SDK/native rebuild metadata and own sources only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from native_owned_bundle import inventory
from native_packet_sdk import sha, save
from test_context_retirement import verify


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('campaign','output'):
        p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args()
    root,out=a.campaign.resolve(),a.output.resolve()
    bundle=root/'runtime bundle with spaces'
    native_root=root/'native-campaign/native build with spaces'
    native=json.loads((native_root/'report.json').read_text(encoding='utf-8'))
    verify(native)
    assert native['sourceUnits']==722 and not native['nativeObjectReuse']
    workspace=Path(__file__).resolve().parents[3]
    forbidden=(workspace.as_posix().lower(),(workspace.parent/'tools/msys64').as_posix().lower())
    for row in native['executions']:
        for value in row.get('command',[]):
            assert not any(prefix in value.replace('\\','/').lower() for prefix in forbidden),'old runtime path in native command'
    assert not any(Path(f).resolve().is_relative_to(workspace) for f in native['dependencyHashes'])
    descriptor=json.loads((bundle/'bundle.json').read_text(encoding='utf-8'))
    assert len(descriptor['files'])==1695
    assert inventory(bundle)=={**descriptor['files'],'bundle.json':sha(bundle/'bundle.json'),'bundle.sha256':sha(bundle/'bundle.sha256')}
    payload,reports,checked={},{},set()

    def add(name,file,expected=None):
        file=Path(file)
        if expected:assert sha(file)==expected,file
        body=file.read_bytes()
        body.decode('utf-8')
        assert b'\0' not in body and name not in payload,name
        payload[name]=body

    paths={'runtime-controls':'runtime-controls/report.json','bundle-controls':'bundle-controls/report.json',
        'restoration':'msys64-restoration.json','signatures':'msys64-signatures/report.json',
        'preparation':'runtime bundle with spaces-preparation.json','native-campaign':'native-campaign/report.json',
        'configuration':'native-campaign/configuration/report.json','verification':'verification/report.json',
        'corpus':'corpus/report.json','replay':'replay/report.json'}
    for label,relative in paths.items():
        file=root/relative
        report=json.loads(file.read_text(encoding='utf-8'))
        assert report['passed'],label
        reports[label]=report
        for group in ('inputs','protected','artifacts','configurationSourceInputs'):
            for f,h in report.get(group,{}).items():
                if (f,h) not in checked:
                    assert sha(f)==h,f
                    checked.add((f,h))
        add('reports/'+label+'.json',file)
        if label not in ('corpus','replay'):continue
        for row in report['commands']:
            add('logs/'+label+'/'+row['log'],file.parent/row['log'],row['logSha256'])
    assert len(reports['runtime-controls']['negativeControls'])==10 and len(reports['bundle-controls']['controls'])==10
    assert reports['restoration']['cachedArchives']==61 and reports['restoration']['localFiles']==0
    assert reports['restoration']['files']==17970 and reports['signatures']['verifiedPackages']==61
    assert reports['native-campaign']['configurationRuntimeOutsideWorkspace'] and reports['native-campaign']['sdkUnchanged']
    assert reports['verification']['ownedSourceUpdates']==14 and len(reports['verification']['exports']['rebuilt'])==204
    assert len(reports['corpus']['runs'])==147 and reports['replay']['processes']==559 and reports['replay']['editorEpochs']==28
    for name in ('report.json','build-recipe.json','configuration-report.json','configuration-command.json','generation-report.json',
        'generator-commands.json','commands.json','prebuild.json'):
        add('build/'+name,native_root/name)
    for name in ('runtime.json','runtime_probe.py','launch.json','commands.json','configuration-inputs.json'):
        add('campaign/'+name,root/'native-campaign'/name)
    add('verification/native-with-legacy-report.json',root/'verification/native-with-legacy-report.json')
    for name in ('bundle.json','bundle.sha256','rebuild.py','packet/recipe.json','packet/configuration-sdk.json','packet/native_configured_recipe.py','update/owned-update.json'):
        add('bundle/'+name,bundle/name)
    for file in (root/'replay').glob('history-*.json'):
        add('histories/'+file.name,file)
    before=root/'before/engine/integration/qemu-static/native_configured_recipe.py'
    add('source/before-native_configured_recipe.py',before)
    for name in ('native_configured_recipe.py','configure_archive_sdk_profile.py','test_configuration_archive_runtime.py',
        'run_archive_sdk_native.py','replay_archive_sdk_native.py','publish_archive_sdk_native.py'):
        add('source/'+name,Path(__file__).with_name(name))
    out.mkdir(parents=True,exist_ok=False)
    archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,body in sorted(payload.items()):
            z.writestr(name,body)
    save(out/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},bundleManifestSha256=sha(bundle/'bundle.json'),
        nativeProviderSha256=native['providerSha256'],nativeReportSha256=sha(native_root/'report.json'),nativeUnits=722,nativeObjectReuse=False,
        sdkPackages=61,sdkFiles=17970,configurationRuntimeOutsideWorkspace=True,compilerRuntimeOutsideWorkspace=True,
        workspaceCompilerDependencies=False,oldRuntimeCommandReferences=False,
        negativeControls=20,functionalProcesses=706,editorEpochs=28,generatorPythonExternal=True,signatureBootstrapExternal=True,
        syscallClosureProved=False,sdkRebuiltFromSources=False,cleanCiProved=False,licenseApproval=False,
        sdkBodiesPublished=False,nativeBinariesPublished=False,pcTelemetryPublished=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':
    main()
