"""Collect owned-resource reconstruction evidence without native/SDK bodies or binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED,ZipFile
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('tests','native','packet','baseline','first-attempt','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    for name in ('tests','native','packet','baseline','first_attempt','output'):setattr(args,name,getattr(args,name).resolve())
    tests,native,baseline=[json.loads(getattr(args,k).read_text(encoding='utf-8')) for k in ('tests','native','baseline')]
    recipe=json.loads((args.packet/'recipe.json').read_text());change=json.loads((args.packet/'resource-change.json').read_text())
    assert tests['passed'] and native['passed'] and baseline['passed']
    assert native['sourceUnits']==916 and not native['nativeObjectReuse'] and native['sourceTreeRelocated']
    assert sha(args.packet/'recipe.json')==native['recipeSha256']==change['recipeSha256']
    assert len(recipe['units'])==916 and len(recipe['files'])==2099 and change['replayJobLimit']==2 and change['replayChangesOnlyEntryGuardsAndJobLimit']
    original_packet=Path(change['baselinePacket'])
    original=json.loads((original_packet/'recipe.json').read_text(encoding='utf-8'))
    assert sha(original_packet/'recipe.json')==change['baselineRecipeSha256']
    old_replay=(original_packet/'replay.py').read_bytes()
    assert sha(original_packet/'replay.py')==change['baselineReplaySha256']==original['replaySha256']
    expected_replay=old_replay.replace(b'default=8)',b'default=2)')
    expected_replay=expected_replay.replace(b'def main():\n',b"def main():\n    if not __debug__:raise SystemExit('verification requires Python without -O')\n")
    expected_replay=expected_replay.replace(b'else:assert 1<=a.jobs<=32;build(a)',b"else:\n        if not 1<=a.jobs<=2:raise SystemExit('jobs must be between 1 and 2')\n        build(a)")
    assert (args.packet/'replay.py').read_bytes()==expected_replay
    assert sha(args.packet/'replay.py')==recipe['replaySha256']
    assert [i for i in range(916) if original['units'][i]!=recipe['units'][i]]==[change['resourceIndex']]
    for name,digest in change['inputs'].items():assert sha(name)==digest,name
    assert not any(p.endswith(('.ico','.rc')) for p in recipe['files'] if p!='fs/project/engine/cpu/platform/windows/provider_version.rc')
    assert tests['fullGccNativeRebuild'] and not tests['msvcNativeProviderRebuild'] and tests['msvcResourceOnly']
    assert not tests['fullLicenseApproval'] and not tests['fullR02Complete'] and not tests['fullAuditComplete']
    clients=[r for r in tests['runs'] if r['kind']=='client'];arduino=[r for r in tests['runs'] if r['kind']=='arduino']
    assert len(clients)==40 and len(arduino)==16 and sum(r['epochs'] for r in arduino)==32 and all(r['passed'] for r in tests['runs'])
    assert {(r['provider'],r['compiler'],r['clock'],r['mode']) for r in clients}=={
        (p,c,t,m) for p in ('gcc','msvc-resource') for c in ('gcc','msvc') for t in ('legacy','rational') for m in ('normal','frontier','throw','abi','idle-query')}
    assert {(r['provider'],r['factor'],r['mode'],r['idle']) for r in arduino}=={
        (p,f,m,i) for p in ('gcc','msvc-resource') for f in ('0','3') for m in ('exclusive','service') for i in ('0','1')}
    for record,groups in ((tests,('inputs','protected','artifacts','tools')),(native,('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'))):
        for group in groups:
            for name,digest in record[group].items():assert sha(name)==digest,name
    assert sha(baseline['provider'])==baseline['providerSha256']==tests['baselineProviderSha256']
    assert sha(native['provider'])==native['providerSha256']==tests['providerSha256']
    resource=next(r for r in native['commands'] if r['resource']);preview=args.packet.parent/'resource preview'
    assert sha(preview/'unit-0915.obj')==sha(resource['output'])
    sdk=Path(native['linkCommand'][0]).parent.parent.resolve()
    assert all(Path(p).resolve().is_relative_to(sdk) for p in native['externalHashes'])
    source_root=(args.native.parent/'source').resolve()
    assert all(Path(p).resolve().is_relative_to(source_root) or Path(p).resolve().is_relative_to(sdk) for p in native['dependencyHashes'])
    payload={}
    def add(name,path):
        raw=Path(path).read_bytes();raw.decode('utf-8');assert bytes([0]) not in raw and name not in payload,name;payload[name]=raw
    for key in ('tests','native','baseline'):add('reports/'+key+'.json',getattr(args,key))
    prebuild_path=args.native.parent/'prebuild.json'
    prebuild=json.loads(prebuild_path.read_text(encoding='utf-8'))
    assert prebuild['recipeSha256']==native['recipeSha256'] and prebuild['sourceHashes']==native['sourceHashes']
    assert prebuild['dependencies']==native['dependencyHashes'] and prebuild['units']==native['commands']
    add('reports/prebuild.json',prebuild_path)
    for name in ('recipe.json','recipe.sha256','resource-change.json','replay.py'):add('packet/'+name,args.packet/name)
    add('reports/resources.json',args.tests.parent/'resources.json')
    for command in tests['commands']:
        source=args.tests.parent/command['log'];assert sha(source)==command['logSha256']
        assert command['returncode']==command['expectedReturncode'];add('logs/tests/'+command['log'],source)
    rejected=[c for c in tests['commands'] if c['returncode']]
    assert {c['name'] for c in rejected}=={'reject-jobs3','reject-optimized','reject-changed-source','reject-outside-include'}
    logs=args.native.parent/'logs';assert len(list(logs.glob('compile-*.log')))==916 and len(list(logs.glob('deps-*.log')))==916
    for path in logs.glob('*.log'):add('logs/native/'+path.name,path)
    add('logs/native-driver.log',args.packet.parent/'build-driver.log')
    for path in preview.iterdir():
        if path.suffix in ('.json','.log'):add('logs/preview/'+path.name,path)
    for name in tests['inputs']:
        path=Path(name);assert path.is_relative_to(ROOT);add('source/'+path.relative_to(ROOT).as_posix(),path)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(),__file__)
    # Preserve the failed driver configuration, never its partial object files.
    first=args.first_attempt
    for name in ('resource preview/compile.log','resource preview/command.json','prepare-before-preprocessor-fix.py'):
        add('diagnostic/'+Path(name).name,first/name)
    assert 'WinMain' in (first/'resource preview/compile.log').read_text(encoding='utf-8')
    resource_root=args.packet.parent
    add('diagnostic/test-before-response-fix.py',resource_root/'test-before-response-fix.py')
    for name in ('commands.json','msvc-resource-link.log'):add('diagnostic/response-link-'+name,resource_root/'metadata and clients'/name)
    assert 'multiple definition' in (resource_root/'metadata and clients/msvc-resource-link.log').read_text(encoding='utf-8')
    for name in ('prepare_provider_resources.py','test_provider_resources.py','commands-before-timeout.json','observed.json'):
        add('diagnostic/optimized-'+name,resource_root/'optimized-diagnostic'/name)
    optimized_failure=json.loads((resource_root/'optimized-diagnostic/observed.json').read_text())
    assert not optimized_failure['accepted'] and optimized_failure['outputDirectoryCreated'] and not optimized_failure['reportCreated']
    assert not optimized_failure['prebuildCreated'] and optimized_failure['objects']==0
    add('diagnostic/missing-sdk-path-driver.log',resource_root/'missing-sdk-path-driver.log')
    # Negative resource-only recipes and controlled outside header are owned text.
    for name in tests['artifacts']:
        path=Path(name)
        if path.is_relative_to(args.tests.parent) and path.suffix in ('.json','.sha256','.py','.rc','.h'):
            add('controls/'+path.relative_to(args.tests.parent).as_posix(),path)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    save(out/'manifesto.json',dict(passed=True,scope='Relocated 916-unit ARM rebuild with owned DLL VERSIONINFO and no upstream icon; GNU/MSVC resource interoperability, exports, native clients and real Arduino traces',
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),resourceOriginOwned=True,sourceUnits=916,unchangedNonResourceUnits=915,
        nativeObjectReuse=False,sourcePacketFiles=2099,compilerDependencyCount=len(native['dependencyHashes']),resourceObjectReproducibleAcrossPaths=True,
        nativeProviderSha256=tests['providerSha256'],msvcResourceProviderSha256=tests['msvcResourceProviderSha256'],baselineProviderSha256=baseline['providerSha256'],
        exports=len(tests['exportedNames']),exportNamesAndOrderUnchanged=True,clientCases=40,arduinoCases=16,arduinoEpochs=32,negativeControls=4,
        gccFullNativeRebuild=True,msvcResourceOnly=True,msvcFullNativeRebuild=False,upstreamIconRemoved=True,replayDefaultAndMaximumJobs=2,replayRejectsOptimizedPythonBeforeOutput=True,
        nativeSdkSourcesBundled=False,binaryPayloads=False,fullLicenseApproval=False,fullR02Complete=False,fullNativeRestartUnloadAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),output=str(out))))


if __name__=='__main__':main()
