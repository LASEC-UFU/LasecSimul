"""Version-seven native configuration stage, bound to published source proof.
Source/SDK provisioning and full process/file closure remain open.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import zipfile

EVIDENCE_SHA256 = '0ab6b22c4186e9e98dc1d5d87988508b2cbe9a3130a39cd417049a32a440839d'
HEADERS = ('config-host.h','arm-softmmu-config-target.h','arm-softmmu-config-devices.h',
    'config-poison.h','qemu-version.h','qemu-options.def')
TOOLS = ('native_configured_recipe.py','native_configuration_driver.py','probe_native_configuration.py','native_configuration_graph.py')
METADATA_EVIDENCE_SHA256 = 'ab002526e4f2869a73bfacc9863d95c2a2caa7509602691fb7e2b7e0d038c132'
COMPILER_SIGNATURE = '8000d657451d7daa6c25889f356dbc9319ce3e030230a2d91319b098482c704f'
ARCHIVE_SDK_DESCRIPTOR = '0641a9aa0d38a9b09615f6fde55991bc130f4d507e89dfcfc2d0682ee41c913b'
ARCHIVE_RUNTIME_PROFILE = dict(schema=1, kind='msys2-archive-configuration-sdk-v2',
    descriptor='configuration-sdk.json', descriptorSha256=ARCHIVE_SDK_DESCRIPTOR)


def validate_metadata(packet,recipe):
    evidence=packet/'metadata-evidence.zip'
    assert sha(evidence)==METADATA_EVIDENCE_SHA256,'metadata evidence fingerprint changed'
    parent_file=packet/'metadata-parent-recipe.json'
    with zipfile.ZipFile(evidence) as z:
        assert parent_file.read_bytes()==z.read('packet/recipe.json'),'metadata parent changed'
        published_plan=json.loads(z.read('packet/generator-plan.json'))
        signature=hashlib.sha256(json.dumps(published_plan['commands'],sort_keys=True,separators=(',',':')).encode()).hexdigest()
        assert recipe['metadata']['generatorCommandsSignature']==signature,'generator signature changed'
    parent=json.loads(parent_file.read_text())
    assert parent['version']==7 and sha(parent_file)==recipe['metadata']['parentRecipeSha256']
    names=('compile_commands.json','build.ninja','block.syms','qemu.syms')
    removed={'fs/native/out-module/'+name:parent['files']['fs/native/out-module/'+name] for name in names}
    assert recipe['metadata']['removed']==removed
    assert all(not (packet/name).exists() and name not in recipe['files'] for name in removed),'generated metadata snapshot present'
    assert not any(name.startswith('fs/native/out-module/') for name in recipe['files'])
    signature=recipe['metadata']['compilerSignature']
    assert signature==dict(schema=1,entries=2090,normalizedSha256=COMPILER_SIGNATURE,
        sourceTemplateSha256=removed['fs/native/out-module/compile_commands.json']['templateSha256']),'compiler signature changed'
    empty=hashlib.sha256(b'').hexdigest()
    assert all(removed['fs/native/out-module/'+name]['templateSha256']==empty for name in ('block.syms','qemu.syms'))
    assert recipe['files']=={name:row for name,row in parent['files'].items() if name not in removed}
    assert recipe['link']==[value for value in parent['link'] if value not in ('@block.syms','@qemu.syms')]
    for field in ('units','archives','explicit','sdkFiles','sdkToolObservations','archiveProfile'):
        assert recipe[field]==parent[field],('metadata removal changed build',field)


def sha(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for chunk in iter(lambda:stream.read(1024*1024),b''):
            value.update(chunk)
    return value.hexdigest()


def save(path,value):
    Path(path).write_text(json.dumps(value,indent=2)+'\n',encoding='utf-8',newline='\n')


def archive_runtime_profile(packet,recipe,sdk=None,python=None):
    profile=recipe['configuration'].get('runtimeProfile')
    if profile is None:return None
    assert profile==ARCHIVE_RUNTIME_PROFILE,'unreviewed configuration runtime profile'
    descriptor=packet/profile['descriptor']
    assert sha(descriptor)==ARCHIVE_SDK_DESCRIPTOR,'archive SDK descriptor fingerprint changed'
    model=json.loads(descriptor.read_text(encoding='utf-8'))
    assert model['schema']==2 and model['localFiles']=={} and len(model['files'])==17970 and len(model['packages'])==61
    assert 'localArchive' not in model and 'localArchiveSha256' not in model
    declared={}
    for row in model['packages']:
        assert row['source']=='cached-package' and row['archivedFiles']==row['selectedFiles']
        for name,digest in row['selectedFiles'].items():
            assert name not in declared
            declared[name]=digest
    assert declared==model['files']
    for name in declared:
        assert name and not name.startswith('/') and '\\' not in name and ':' not in name
        assert all(part not in ('','.','..') for part in name.split('/')),'archive SDK path escapes root'
    if sdk is not None:
        root=sdk.resolve().parent
        assert sdk.resolve()==root/'ucrt64','archive configuration SDK requires its ucrt64 layout'
        actual={}
        for file in root.rglob('*'):
            if not file.is_file():continue
            assert file.resolve().is_relative_to(root),'archive SDK file link escapes root'
            actual[file.relative_to(root).as_posix()]=sha(file)
        assert actual==declared,'archive configuration SDK inventory changed'
        assert python is not None and python.resolve()==root/'ucrt64/bin/python.exe','configuration Python is outside archive SDK'
    return model


def validate(packet,recipe):
    spec = recipe['configuration']
    parent_file = packet/'configuration-parent-recipe.json'
    assert sha(parent_file)==spec['parentRecipeSha256'],'configuration parent fingerprint changed'
    parent = json.loads(parent_file.read_text())
    assert parent['version']==6 and len(parent['units'])==722
    for field in ('units','archives','explicit','link','sdkFiles','sdkToolObservations','archiveProfile'):
        expected=[value for value in parent[field] if value not in ('@block.syms','@qemu.syms')] if field=='link' and recipe['version']==8 else parent[field]
        assert recipe[field]==expected,('configuration changed frozen build',field)
    targets = {'fs/native/out-module/'+name:parent['files']['fs/native/out-module/'+name] for name in HEADERS}
    assert spec['headers']==targets
    assert all(name not in recipe['files'] and not (packet/name).exists() for name in targets),'configuration snapshot present'
    expected={name:row for name,row in parent['files'].items() if name not in targets}
    if recipe['version']==8:
        validate_metadata(packet,recipe)
        expected={name:row for name,row in expected.items() if name not in recipe['metadata']['removed']}
    assert recipe['files']==expected
    evidence = packet/'configuration-evidence.zip'
    assert sha(evidence)==EVIDENCE_SHA256,'configuration evidence fingerprint changed'
    with zipfile.ZipFile(evidence) as z:
        report = json.loads(z.read('reports/configuration.json'))
        assert report['passed'] and report['allSixHeaderTemplatesEqual'] and report['allMesonCompilerCommandsEqual']
        assert report['explicitConfigurationProfile'] and not report['configurationRecipeOriginsDereferenced']
        profile = json.loads(z.read('configuration/profile.json'))
        assert profile['nativeRecipeSha256']==spec['parentRecipeSha256']
        assert (packet/'configuration-profile.json').read_bytes()==z.read('configuration/profile.json'),'configuration profile fingerprint changed'
        inventory = json.loads(z.read('configuration/source-materialization.json'))['files']
    for filename,digest in spec['tools'].items():
        assert filename in TOOLS and sha(packet/filename)==digest,('configuration tool fingerprint changed',filename)
    assert set(spec['tools'])==set(TOOLS)
    for row in report['comparisons']:
        assert targets['fs/native/out-module/'+row['name']]['templateSha256']==row['expectedTemplateSha256']
    archive_runtime_profile(packet,recipe)
    return dict(parent=parent,headers=targets,inventory=inventory,evidenceReport=report)


def preflight(packet,recipe,args):
    data = validate(packet,recipe)
    for name in ('configuration_source_root','configuration_sdk_root','configuration_python','configuration_work_root'):
        assert getattr(args,name,None) is not None,'configured replay requires '+name.replace('_','-')
    work = args.configuration_work_root.resolve()
    assert not work.exists(),'configuration work root already exists'
    assert not any(c.isspace() for c in str(work)),'upstream configure requires a work root without whitespace'
    sdk = args.configuration_sdk_root.resolve()
    archive_sdk=archive_runtime_profile(packet,recipe,sdk,args.configuration_python)
    for name,digest in recipe['sdkFiles'].items():
        assert sha(sdk/name)==digest,('configuration SDK prerequisite changed',name)
    evidence = data['evidenceReport']['inputs']
    runtime = {'bash.exe':sdk.parent/'usr/bin/bash.exe','ninja.exe':sdk/'bin/ninja.exe','python.exe':args.configuration_python.resolve()}
    runtime_hashes = {}
    for basename,path in runtime.items():
        candidates = ([archive_sdk['files']['ucrt64/bin/python.exe']] if basename=='python.exe' and archive_sdk else
            [digest for name,digest in evidence.items() if Path(name).name==basename])
        assert len(candidates)==1 and sha(path)==candidates[0],('configuration runtime fingerprint changed',basename)
        runtime_hashes[str(path)] = candidates[0]
    source = args.configuration_source_root.resolve()
    actual = {}
    for path in source.rglob('*'):
        relative = path.relative_to(source)
        if '.git' in relative.parts or '__pycache__' in relative.parts or path.suffix=='.pyc':
            continue
        if path.is_file():
            assert path.resolve().is_relative_to(source),'configuration source link escapes root'
            actual[relative.as_posix()] = sha(path)
    assert actual==data['inventory'],'configuration source inventory changed'
    return dict(sourceFiles=len(actual),sourceInventorySha256=hashlib.sha256(json.dumps(actual,sort_keys=True).encode()).hexdigest(),runtimeHashes=runtime_hashes,
        archiveRuntimeProfile=recipe['configuration'].get('runtimeProfile'),archiveSdkFilesVerified=len(archive_sdk['files']) if archive_sdk else 0)


def header_templates(report_root,recipe,configuration_sdk):
    report = json.loads((report_root/'report.json').read_text())
    assert report['passed'] and report['allSixHeaderTemplatesEqual'] and report['allMesonCompilerCommandsEqual']
    assert report['explicitConfigurationProfile'] and not report['configurationRecipeOriginsDereferenced']
    graph = Path(report['compileGraph'])
    assert sha(graph)==report['compileGraphSha256']
    info = json.loads(graph.read_text())
    assert info['allCommandsEqual'] and info['matchingCommands']==2090 and not info['compilerFlagsDropped']
    if recipe['version']==8:
        assert report['freshGeneratorCommandsMatched']==287
        assert sha(report['generatorDescriptors'])==report['generatorDescriptorsSha256']
        records=json.loads(Path(report['generatorDescriptors']).read_text())
        signature=hashlib.sha256(json.dumps(records,sort_keys=True,separators=(',',':')).encode()).hexdigest()
        assert signature==recipe['metadata']['generatorCommandsSignature'],'fresh generator signature differs'
        assert info['normalizedSha256']==recipe['metadata']['compilerSignature']['normalizedSha256'],'fresh compiler signature differs'
    launch = json.loads((report_root/'launch.json').read_text())
    source,build = Path(launch['source']),Path(launch['build'])
    result = {}
    for name in HEADERS:
        raw = (build/name).read_bytes()
        for root,token in ((source,'@@SOURCE@@/native/src-module'),(build,'@@SOURCE@@/native/out-module'),(configuration_sdk,'@@SDK@@')):
            for prefix in (str(root).replace('\\','\\\\'),str(root),root.as_posix()):
                raw = re.sub(re.escape(prefix.encode()),lambda _:token.encode(),raw,flags=re.I)
        key = 'fs/native/out-module/'+name
        assert hashlib.sha256(raw).hexdigest()==recipe['configuration']['headers'][key]['templateSha256'],('configured header differs',name)
        result[key] = raw
    return result


def run(packet,recipe,args,source,output,sdk):
    command = [str(args.generator_python),'-I','-S','-B',str(packet/'native_configuration_driver.py'),
        '--packet',str(packet),'--source-root',str(args.configuration_source_root),'--sdk-root',str(args.configuration_sdk_root),
        '--python',str(args.configuration_python),'--output',str(args.configuration_work_root),'--jobs',str(args.jobs)]
    log = output/'configuration.log'
    with log.open('wb') as stream:
        done = subprocess.run(command,stdout=stream,stderr=subprocess.STDOUT)
    save(output/'configuration-command.json',dict(command=command,returncode=done.returncode,log=log.name,logSha256=sha(log)))
    assert done.returncode==0,('configuration stage failed; private log',str(log))
    work = args.configuration_work_root.resolve()
    templates = header_templates(work,recipe,args.configuration_sdk_root.resolve())
    archive_sdk=archive_runtime_profile(packet,recipe,args.configuration_sdk_root,args.configuration_python)
    hashes = {}
    for name,raw in templates.items():
        path = source/name[3:]
        assert not path.exists(),'configured header seeded in build tree'
        path.parent.mkdir(parents=True,exist_ok=True)
        for token,value in ((b'@@SOURCE@@',source.as_posix()),(b'@@OUTPUT@@',output.as_posix()),(b'@@SDK@@',sdk.as_posix())):
            raw = raw.replace(token,value.encode())
        path.write_bytes(raw)
        hashes[str(path)] = sha(path)
    save(output/'configuration-report.json',dict(passed=True,generatedHeaders=6,sourceHashes=hashes,
        upstreamReport=str(work/'report.json'),upstreamReportSha256=sha(work/'report.json'),
        evidenceSha256=EVIDENCE_SHA256,compilerDescriptorsEqual=2090,configuredHeaderSnapshotsReused=False,
        freshGeneratorCommandsMatched=287 if recipe['version']==8 else None,generatedMetadataSnapshotsReused=False if recipe['version']==8 else None,
        archiveRuntimeProfile=recipe['configuration'].get('runtimeProfile'),archiveSdkFilesVerified=len(archive_sdk['files']) if archive_sdk else 0,
        fullSdkProvisioned=False,processAndFileClosureProved=False,fullAuditComplete=False))
    return hashes


def prepare(args):
    from native_packet_sdk import packet
    parent_dir = args.packet.resolve()
    parent = packet(parent_dir)
    assert parent['version']==6
    out = args.output.resolve()
    assert not out.exists()
    out.mkdir(parents=True)
    excluded = {'fs/native/out-module/'+name for name in HEADERS}
    recipe = copy.deepcopy(parent)
    recipe['version'] = 7
    recipe['files'] = {name:row for name,row in parent['files'].items() if name not in excluded}
    for path in parent_dir.rglob('*'):
        relative = path.relative_to(parent_dir)
        if '__pycache__' in relative.parts or relative.as_posix() in excluded:
            continue
        if path.is_file():
            target = out/relative
            target.parent.mkdir(parents=True,exist_ok=True)
            shutil.copy2(path,target)
    shutil.copy2(parent_dir/'recipe.json',out/'configuration-parent-recipe.json')
    shutil.copy2(args.evidence,out/'configuration-evidence.zip')
    with zipfile.ZipFile(out/'configuration-evidence.zip') as z:
        (out/'configuration-profile.json').write_bytes(z.read('configuration/profile.json'))
    directory = Path(__file__).resolve().parent
    for filename in ('native_packet_sdk.py','native_generators.py','native_generator_driver.py',*TOOLS):
        shutil.copy2(directory/filename,out/('replay.py' if filename=='native_packet_sdk.py' else filename))
    recipe['configuration'] = dict(parentRecipeSha256=sha(out/'configuration-parent-recipe.json'),
        headers={name:parent['files'][name] for name in excluded},tools={name:sha(out/name) for name in TOOLS})
    recipe['generation']['moduleSha256'] = sha(out/'native_generators.py')
    recipe['generation']['driverSha256'] = sha(out/'native_generator_driver.py')
    recipe['replaySha256'] = sha(out/'replay.py')
    recipe['scope'] = 'Frozen 722-unit ARM profile with source-based configuration and bound generators; four build metadata snapshots, source/SDK provisioning, distribution and full audit remain open.'
    save(out/'recipe.json',recipe)
    (out/'recipe.sha256').write_text(sha(out/'recipe.json')+'\n')
    packet(out)
    save(out/'configuration-preparation.json',dict(passed=True,parentPacket=str(parent_dir),recipeSha256=sha(out/'recipe.json'),
        configuredHeaderSnapshotsRemoved=6,remainingTemplates=len(recipe['files']),sourceBodiesPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,version=7,headerSnapshotsRemoved=6,remainingTemplates=len(recipe['files']))),flush=True)


if __name__=='__main__':
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('packet','evidence','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    prepare(parser.parse_args())
