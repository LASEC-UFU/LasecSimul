# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish metadata and own sources for a relocated five-source native rebuild."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();bundle=root/'relocated bundle with spaces';build=root/'fresh native build'
    native=json.loads((build/'report.json').read_text());verify(native)
    workspace=Path(__file__).resolve().parents[3]
    assert not any(Path(file).resolve().is_relative_to(workspace) for file in native['dependencyHashes'])
    reports={name:json.loads((root/file).read_text()) for name,file in {
        'preparation':'original bundle-preparation.json','controls':'controls-v3/report.json','verification':'verification/report.json',
        'corpus':'corpus/report.json','execution':'fresh native build-bundle-execution.json'}.items()}
    assert all(report['passed'] for report in reports.values())
    assert native['sourceUnits']==722 and not native['nativeObjectReuse'] and len(native['objectHashes'])==722
    assert reports['verification']['ownedSourceUpdates']==5 and len(reports['corpus']['runs'])==147
    assert reports['verification']['providerSha256']==native['providerSha256']
    assert reports['verification']['nativeReportSha256']==sha(build/'report.json')
    assert len(reports['controls']['controls'])==10 and reports['controls']['acceptedBundleUnchanged']
    descriptor=json.loads((bundle/'bundle.json').read_text());digest=sha(bundle/'bundle.json')
    assert (root/'original bundle/bundle.json').read_bytes()==(bundle/'bundle.json').read_bytes()
    assert reports['preparation']['bundleManifestSha256']==reports['execution']['bundleManifestSha256']==digest
    assert reports['execution']['reportSha256']==sha(build/'report.json') and not reports['execution']['bundleChanged']
    assert reports['execution']['cwd']==str(root) and reports['execution']['command'][2]==str(bundle/'tools/native_packet_sdk.py')
    assert native['buildDriverSha256']==sha(bundle/'tools/native_packet_sdk.py')
    assert native['ownedUpdate']['ownedUpdateSha256']==descriptor['ownedUpdateSha256']
    assert reports['corpus']['providerSha256']==native['providerSha256']
    for report in reports.values():
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    prebuild=json.loads((build/'prebuild.json').read_text())
    assert prebuild['recipeSha256']==native['recipeSha256'] and prebuild['baseRecipeSha256']==native['baseRecipeSha256']
    payloads={}
    def add(name,file):payloads[name]=file.read_bytes()
    for name in ('bundle.json','bundle.sha256','rebuild.py'):add('bundle/'+name,bundle/name)
    for file in (bundle/'tools').iterdir():add('bundle/tools/'+file.name,file)
    profile=bundle/'update';spec=json.loads((profile/'owned-update.json').read_text());add('bundle/update/owned-update.json',profile/'owned-update.json')
    assert len(spec['updates'])==5
    for row in spec['updates'].values():
        for field in ('payload','referencePayload'):add('bundle/update/'+row[field],profile/row[field])
    for name in ('report.json','build-recipe.json','configuration-report.json','configuration-command.json','generation-report.json','generator-commands.json','commands.json'):
        add('build/'+name,build/name)
    payloads['build/prebuild-summary.json']=(json.dumps(dict(privateReportSha256=sha(build/'prebuild.json'),recipeSha256=prebuild['recipeSha256'],
        baseRecipeSha256=prebuild['baseRecipeSha256'],units=len(prebuild['units']),dependencies=len(prebuild['dependencies']),sourceFiles=len(prebuild['sourceHashes'])),indent=2)+'\n').encode()
    for name,file in (('preparation.json','original bundle-preparation.json'),('execution.json','fresh native build-bundle-execution.json'),
        ('verification.json','verification/report.json'),('launch.json','launch.json'),('controls/report.json','controls-v3/report.json'),('controls/commands.json','controls-v3/commands.json')):
        add(name,root/file)
    for file in (root/'controls-v3').glob('*.log'):add('controls/'+file.name,file)
    for name in ('report.json','commands.json','runs.json'):add('corpus/'+name,root/'corpus'/name)
    for file in (root/'corpus').glob('*.log'):add('corpus/'+file.name,file)
    for binding in reports['corpus']['historicalSourceBindings']:add('historical/'+Path(binding['snapshot']).name,Path(binding['snapshot']))
    for file in (root/'executed-tools').iterdir():add('executed-tools/'+file.name,file)
    for name in ('native_owned_bundle.py','test_native_owned_bundle.py','native_packet_sdk.py','native_owned_update.py','verify_native_owned_build.py','publish_owned_bundle.py'):
        add('after/'+name,Path(__file__).with_name(name))
    for name,data in payloads.items():
        assert b'\0' not in data,name
        data.decode('utf-8')
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as target:
        for name,data in sorted(payloads.items()):target.writestr(name,data)
    save(a.output/'manifesto.json',dict(passed=True,archiveSha256=sha(archive),entries={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payloads.items())},
        bundleManifestSha256=sha(bundle/'bundle.json'),bundleFiles=len(descriptor['files']),providerSha256=native['providerSha256'],
        sourceUnits=722,nativeObjectReuse=False,ownedSourceUpdates=5,corpusProcesses=147,bundleNegativeControls=10,compilerDependenciesInsideOriginalWorktree=0,
        installedProviderReplaced=False,fullAuditComplete=False,
        limits=['Base packet, third-party bodies, SDK, binaries, compiler stdout and PC telemetry are not published.',
                'SDK/configuration source/runtimes remain explicit external inputs; no independent clean-machine or legal/CI approval.',
                'Existing Core clients replayed; no full Core application rebuild, new failure-injection matrix or throughput measurement.',
                'Native restart/unload, all platforms/hardware/fidelity, IRQ100k real time and global factors/long soak remain open.']))
    print(json.dumps(dict(passed=True,entries=len(payloads),archiveSha256=sha(archive))))


if __name__=='__main__':main()
