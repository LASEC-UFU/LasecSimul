# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish own profile sources and text evidence for the clean admission rebuild."""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from native_owned_bundle import inventory
from native_packet_sdk import sha,save
from native_owned_update import ADMISSION_KIND
from test_context_retirement import verify


def preflight(directory,output):
    bundle=directory/'relocated bundle with spaces';descriptor=json.loads((bundle/'bundle.json').read_text());payload={}
    assert len(descriptor['files'])==1694
    assert inventory(bundle)=={**descriptor['files'],'bundle.json':sha(bundle/'bundle.json'),'bundle.sha256':sha(bundle/'bundle.sha256')}
    def add(name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name;payload[name]=data
    reports={}
    for name,relative,count in (('legacy','legacy-profile-controls/report.json',13),('profile','profile-controls/report.json',21),('bundle','bundle-controls/report.json',10)):
        path=directory/relative;report=json.loads(path.read_text());assert report['passed'] and len(report['controls'])==count
        reports[name]=report;add('reports/'+name+'.json',path)
        for row in report.get('commands',[]):
            log=path.parent/row['log'];assert sha(log)==row['logSha256'];add('logs/'+log.name,log)
    profile=bundle/'update';spec=json.loads((profile/'owned-update.json').read_text());assert spec['version']==3 and len(spec['updates'])==14
    assert reports['profile']['updateSha256']==sha(profile/'owned-update.json')
    assert reports['profile']['validatorSha256']==reports['legacy']['validatorSha256']==sha(bundle/'tools/native_owned_update.py')
    report=json.loads((directory/'reviewed profile/report.json').read_text());assert report['passed']
    for file,digest in report['inputs'].items():assert sha(file)==digest,file
    add('reports/preparation.json',directory/'reviewed profile/report.json')
    add('reports/bundle-preparation.json',directory/'original bundle-preparation.json')
    for name in ('bundle.json','bundle.sha256','rebuild.py'):add('bundle/'+name,bundle/name)
    for file in (bundle/'tools').iterdir():add('bundle/tools/'+file.name,file)
    add('bundle/update/owned-update.json',profile/'owned-update.json')
    for row in spec['updates'].values():
        for key in ('payload','referencePayload'):
            if row[key] is not None:add('bundle/update/'+row[key],profile/row[key])
    frozen=directory/'fresh native build/prebuild.json';data=json.loads(frozen.read_text())
    assert len(data['units'])==722 and len(data['dependencies'])==2165
    for file,digest in data['dependencies'].items():assert sha(file)==digest,file
    add('reports/dependency-prebuild.json',frozen)
    add('tools/publish_admission_bundle.py',__file__)
    output.mkdir(parents=True,exist_ok=False);archive=output/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as stream:
        for name,body in sorted(payload.items()):stream.writestr(name,body)
    save(output/'manifesto.json',dict(passed=True,scope='Closed profile, relocation, pre-compilation controls and dependency scan only',
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),entrySha256={name:hashlib.sha256(body).hexdigest() for name,body in payload.items()},
        ownedPayloads=14,bundleFiles=1694,negativeControls=44,sourceUnitsScanned=722,dependencies=2165,
        bundleManifestSha256=sha(bundle/'bundle.json'),nativeBuildAccepted=False,functionalReplayAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive),nativeBuildAccepted=False)))


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--preflight',action='store_true',help='Publish only completed profile/control/dependency evidence, without accepting the running build')
    a=p.parse_args();directory=a.campaign.resolve();bundle=directory/'relocated bundle with spaces';build=directory/'fresh native build';payload={};checked=set();reports={}
    if a.preflight:preflight(directory,a.output.resolve());return
    native=json.loads((build/'report.json').read_text());verify(native)
    assert not native['nativeObjectReuse'] and native['sourceUnits']==722 and len(native['objectHashes'])==722
    assert native['ownedUpdate']['kind']==ADMISSION_KIND
    descriptor=json.loads((bundle/'bundle.json').read_text());assert len(descriptor['files'])==1694
    assert inventory(bundle)=={**descriptor['files'],'bundle.json':sha(bundle/'bundle.json'),'bundle.sha256':sha(bundle/'bundle.sha256')}
    assert (directory/'original bundle/bundle.json').read_bytes()==(bundle/'bundle.json').read_bytes()
    def add(name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name
        payload[name]=data
    paths={'profile':'reviewed profile/report.json','legacy-controls':'legacy-profile-controls/report.json','profile-controls':'profile-controls-final/report.json',
        'bundle-controls':'bundle-controls/report.json','verification':'verification/report.json','public':'public/report.json','core':'core/report.json',
        'scheduler':'scheduler/report.json','corpus':'corpus/report.json','editor':'editor/report.json',
        'preparation':'original bundle-preparation.json','execution':'fresh native build-bundle-execution.json'}
    for name,relative in paths.items():
        path=directory/relative;report=json.loads(path.read_text());assert report['passed'],name;reports[name]=report
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():
                key=(file,digest)
                if key not in checked:assert sha(file)==digest,file;checked.add(key)
        add('reports/'+name+'.json',path)
        for row in report.get('commands',[]):
            log=path.parent/row['log'];assert sha(log)==row['logSha256'],log
            if row['name'].startswith(('compile','link','binary','legacy-link')) or name=='verification':continue
            add('logs/'+name+'/'+log.name,log)
    assert len(reports['legacy-controls']['controls'])==13 and len(reports['profile-controls']['controls'])==21
    assert len(reports['bundle-controls']['controls'])==10 and reports['bundle-controls']['acceptedBundleUnchanged']
    assert reports['public']['processes']==96 and reports['core']['normalProcesses']==11 and reports['core']['badAbiProcesses']==12
    assert reports['scheduler']['processes']==432 and len(reports['corpus']['runs'])==147 and reports['editor']['editorEpochs']==28
    assert reports['verification']['ownedSourceUpdates']==14 and len(reports['verification']['exports']['rebuilt'])==204
    assert reports['execution']['reportSha256']==sha(build/'report.json') and not reports['execution']['bundleChanged']
    assert reports['execution']['bundleManifestSha256']==sha(bundle/'bundle.json')==reports['preparation']['bundleManifestSha256']
    assert native['buildDriverSha256']==sha(bundle/'tools/native_packet_sdk.py')
    workspace=Path(__file__).resolve().parents[3]
    assert not any(Path(file).resolve().is_relative_to(workspace) for file in native['dependencyHashes'])
    for name in ('bundle.json','bundle.sha256','rebuild.py'):add('bundle/'+name,bundle/name)
    for name in ('native_packet_sdk.py','native_owned_update.py'):add('bundle/tools/'+name,bundle/'tools'/name)
    profile=bundle/'update';spec=json.loads((profile/'owned-update.json').read_text());assert spec['version']==3 and len(spec['updates'])==14
    add('bundle/update/owned-update.json',profile/'owned-update.json')
    for row in spec['updates'].values():
        for key in ('payload','referencePayload'):
            if row[key] is not None:add('bundle/update/'+row[key],profile/row[key])
    for name in ('report.json','build-recipe.json','configuration-report.json','configuration-command.json','generation-report.json','generator-commands.json','commands.json'):
        add('build/'+name,build/name)
    add('verification/native-with-legacy-report.json',directory/'verification/native-with-legacy-report.json')
    for name in ('launch.json','launch-result.json'):add(name,directory/name)
    for rate in ('0','1','1.5','2','2.5','3','switch'):add('editor-histories/'+rate+'.json',directory/'editor'/('history-'+rate+'.json'))
    for binding in reports['corpus']['historicalSourceBindings']:add('historical/corpus-'+Path(binding['snapshot']).name,Path(binding['snapshot']))
    for i,binding in enumerate(reports['core'].get('historicalSourceBindings',[])):add('historical/core-'+str(i)+'-'+Path(binding['snapshot']).name,Path(binding['snapshot']))
    for name in ('native_owned_update.py','native_packet_sdk.py','native_owned_bundle.py','verify_native_owned_build.py','test_tcg_arm_core.py',
        'test_core_io_admission.py','test_native_owned_update.py','test_native_owned_bundle.py','publish_admission_bundle.py'):
        add('tools/'+name,Path(__file__).with_name(name))
    add('source/arm_checked_admission.def',workspace/'engine/cpu/tcg/arm_checked_admission.def')
    output=a.output.resolve();output.mkdir(parents=True,exist_ok=False);archive=output/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as stream:
        for name,data in sorted(payload.items()):stream.writestr(name,data)
    save(output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in payload.items()},bundleManifestSha256=sha(bundle/'bundle.json'),
        nativeProviderSha256=native['providerSha256'],nativeRecipeSha256=native['recipeSha256'],sourceUnits=722,nativeObjectReuse=False,
        ownedPayloads=14,bundleFiles=1694,dependencies=len(native['dependencyHashes']),materializedSources=len(native['sourceHashes']),
        publicProcesses=96,coreProcesses=23,schedulerProcesses=432,corpusProcesses=147,editorProcesses=8,editorEpochs=28,
        fullNativeRebuild=True,compilerJobs=2,sdkIncluded=False,configurationSourcesIncluded=False,cleanCiProved=False,licenseApproval=False,
        continuousLookaheadIntegrated=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
