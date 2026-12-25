"""Bind native notice triage and SDK member provenance to a measured ARM DLL.
Classification is not license compatibility or distribution approval.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter,defaultdict
import concurrent.futures
from functools import lru_cache
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
from native_packet_sdk import packet,sha,save,environment
from native_archive_profile import pe_image,selection
from test_context_retirement import verify
from reobtain_sdk_sources import binary_metadata


def map_members(text):
    assert text.startswith('Archive member included to satisfy reference by file (symbol)')
    boundaries=[text.find(marker) for marker in ('Allocating common symbols','Discarded input sections','Memory Configuration')]
    boundary=min(index for index in boundaries if index>=0)
    header=text[:boundary]
    rows=[(Path(archive.strip()).resolve(),member) for archive,member in
        re.findall(r'^([^\n]*?\.a)\(([^)\r\n]+)\)[ \t]*\r?$',header,re.M)]
    assert rows and len(rows)==len(set(rows)),'duplicate or missing archive selection rows'
    return rows


def unit_source(row):
    argv=row['command'];filename=argv[argv.index('-i' if row['resource'] else '-c')+1]
    path=Path(filename)
    if not path.is_absolute():path=Path(row['cwd'])/path
    return path.resolve()


def selected_listing(body,names):
    counts=Counter(body.decode('utf-8').splitlines())
    assert all(counts[name]==1 for name in names),'selected SDK member absent or ambiguous'


def extract_sdk_member(archive,member,sdk,output):
    assert member and member not in ('.','..') and not any(char in member for char in '/\\:')
    output.mkdir(parents=True,exist_ok=False)
    done=subprocess.run([str(sdk/'bin/ar.exe'),'x',str(archive),member],cwd=output,
        env=environment(sdk),capture_output=True)
    assert done.returncode==0,'SDK member file extraction failed'
    assert {path.name for path in output.iterdir()}=={member},'archive extraction produced unexpected files'
    path=output/member
    assert path.is_file() and not path.is_symlink()
    return path.read_bytes()


def coff_metadata(raw):
    result=dict(format='unclassified',sections=[])
    if len(raw)<20:return result
    if raw[:4]==b'\0\0\xff\xff':
        result['format']='short-import' if struct.unpack_from('<H',raw,4)[0]==0 else 'big-object-or-import-variant'
        return result
    machine,count=struct.unpack_from('<HH',raw,0)
    optional=struct.unpack_from('<H',raw,16)[0]
    if machine not in (0x8664,0x14c) or 20+optional+40*count>len(raw):return result
    result['format']='COFF'
    result['sections']=[raw[20+optional+40*i:28+optional+40*i].rstrip(b'\0').decode('ascii',errors='replace') for i in range(count)]
    return result


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    if sys.version_info<(3,14):raise SystemExit('Python 3.14+ with stdlib zstd is required')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','native','sdk-package','sdk-sources','sdk-source-verification','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    recipe=packet(args.packet.resolve())
    native=json.loads(args.native.read_text())
    assert recipe['version']==8 and native['passed'] and native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert native['recipeSha256']==sha(args.packet/'recipe.json')
    verify(native)
    sdk=Path(native['sdkRoot']).resolve();old=Path(native['provider']).resolve().parent
    source=old/'source'
    sdk_descriptor=args.sdk_package/'configuration-sdk.json'
    assert sha(sdk_descriptor)==(args.sdk_package/'configuration-sdk.sha256').read_text().strip()
    sdk_model=json.loads(sdk_descriptor.read_text());assert sdk_model['schema']==2
    source_report=json.loads((args.sdk_sources/'report.json').read_text())
    source_checked=json.loads(args.sdk_source_verification.read_text())
    assert source_report['passed'] and source_checked['passed'] and not source_checked['unresolved']
    assert source_checked['inputs'][str((args.sdk_sources/'report.json').resolve())]==sha(args.sdk_sources/'report.json')
    bindings={row['name']:row for row in source_report['binaries']}
    provenance={}
    owners={}
    for row in sdk_model['packages']:
        binding=bindings[row['name']]
        assert binding['version']==row['version'] and binding['archiveSha256']==row['archiveSha256']
        archive=args.sdk_package/row['archive'];assert sha(archive)==row['archiveSha256']
        metadata=binary_metadata(archive)
        assert metadata['.PKGINFO']['sha256']==binding['metadataSha256']['.PKGINFO']
        info=metadata['.PKGINFO']['fields']
        provenance[row['name']]=dict(name=row['name'],version=row['version'],sourceBase=binding['base'],
            sourceRecipeSha256=binding['recipeSha256'],binaryArchiveSha256=row['archiveSha256'],
            packageLicenseDeclarations=info.get('license',[]),roles=set(),archiveMembers=0,standaloneObjects=0,includedFiles=0,
            memberLicenseReviewed=False)
        for name,digest in row['selectedFiles'].items():
            assert name not in owners,'ambiguous SDK file ownership'
            owners[name]=(row['name'],digest)
    @lru_cache(maxsize=None)
    def sdk_owner(path):
        relative='ucrt64/'+path.resolve().relative_to(sdk).as_posix()
        assert relative in owners,('SDK link/input file lacks a package owner',relative)
        name,digest=owners[relative]
        assert sha(path)==digest,relative
        return provenance[name],relative
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False)
    tools=Path(__file__).resolve().parents[1]/'inproc/license_notices.py'
    spec=importlib.util.spec_from_file_location('bound_notice_classifier',tools)
    classifier=importlib.util.module_from_spec(spec);spec.loader.exec_module(classifier)
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),tools,args.packet/'recipe.json',args.native,
        sdk_descriptor,args.sdk_sources/'report.json',args.sdk_source_verification,
        Path(__file__).with_name('native_archive_profile.py'),Path(__file__).with_name('reobtain_sdk_sources.py'))}
    candidate=output/Path(native['provider']).name
    new_map=output/'provider.map'
    command=list(native['linkCommand'])
    at=command.index('-o');assert Path(command[at+1]).resolve()==Path(native['provider']).resolve()
    command[at+1]=str(candidate)
    mapped=[i for i,value in enumerate(command) if value.startswith('-Wl,-Map,')]
    assert len(mapped)==1
    command[mapped[0]]='-Wl,-Map,'+new_map.as_posix()
    assert not any('out-implib' in value or '--pdb' in value for value in command),'unhandled linker output'
    before=pe_image(native['provider'])
    done=subprocess.run(command,cwd=native['commands'][0]['cwd'],env=environment(sdk),capture_output=True)
    (output/'relink.stderr').write_bytes(done.stderr)
    assert done.returncode==0,'diagnostic relink failed'
    image,metadata=pe_image(candidate)
    assert image==before[0] and metadata['imageBase']==before[1]['imageBase'] and metadata['dllCharacteristics']==before[1]['dllCharacteristics'], 'relink image differs outside declared metadata'
    save(output/'relink.json',dict(passed=True,command=command,returncode=done.returncode,
        referenceProviderSha256=native['providerSha256'],candidateProviderSha256=sha(candidate),mapSha256=sha(new_map),
        normalizedImageSha256=hashlib.sha256(image).hexdigest(),metadataFields=metadata['metadataFields'],
        ignoredFields=['COFF timestamp','PE checksum','export timestamp'],originalImageUnchanged=True,
        nativeObjectReuse=True,sourceCompilationRepeated=False))
    text=new_map.read_text(errors='strict')
    load_hashes={}
    for line in text.splitlines():
        if not line.startswith('LOAD '):continue
        path=Path(line[5:].strip())
        if not path.is_absolute():path=Path(native['commands'][0]['cwd'])/path
        path=path.resolve()
        if path.is_file():load_hashes[str(path)]=sha(path)
    assert load_hashes==native['linkInputHashes'],'relink LOAD inputs differ from accepted artifact'
    archive_groups,selected=selection(recipe,text)
    assert selected==list(range(722)) and list(map(len,archive_groups))==[259,6]
    rows=map_members(text)
    native_members=[(archive,member) for archive,member in rows if archive.is_relative_to(old)]
    sdk_members=[(archive,member) for archive,member in rows if archive.is_relative_to(sdk)]
    assert len(native_members)==265 and len(native_members)+len(sdk_members)==len(rows)
    grouped=defaultdict(set)
    for archive,member in sdk_members:grouped[archive].add(member)
    for archive,names in grouped.items():
        assert native['linkInputHashes'][str(archive)]==sha(archive)
        body=subprocess.check_output([str(sdk/'bin/ar.exe'),'t',str(archive)],env=environment(sdk))
        selected_listing(body,names)
    def member_record(pair):
        index,(archive,member)=pair
        package,relative=sdk_owner(archive)
        raw=extract_sdk_member(archive,member,sdk,output/'sdk-objects'/('%04d'%index))
        assert raw
        info=coff_metadata(raw)
        return dict(archive=relative,member=member,bytes=len(raw),sha256=hashlib.sha256(raw).hexdigest(),
            package=package['name'],coff=info,hasImportSections=any(name.startswith('.idata') for name in info['sections']),
            hashMethod='binary file extracted with ar x',
            licenseSource='package declaration; individual member not reviewed')
    sdk_records=[]
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        for index,row in enumerate(pool.map(member_record,enumerate(sdk_members)),1):
            sdk_records.append(row)
            package=provenance[row['package']]
            package['roles'].add('link-selected-archive-members');package['archiveMembers']+=1
            if index%100==0:print('SDK archive members measured:',index,flush=True)
    standalone=[]
    for name,digest in native['linkInputHashes'].items():
        path=Path(name).resolve()
        if path.is_relative_to(sdk) and path.suffix!='.a':
            package,relative=sdk_owner(path);assert sha(path)==digest
            package['roles'].add('standalone-link-object');package['standaloneObjects']+=1
            standalone.append(dict(path=relative,sha256=digest,package=package['name'],coff=coff_metadata(path.read_bytes())))
    units=[]
    for index,row in enumerate(native['commands']):
        path=unit_source(row);assert sha(path)==native['sourceHashes'][str(path)]
        units.append(dict(index=index,source=path.relative_to(source).as_posix(),sha256=sha(path),
            objectSha256=native['objectHashes'][row['output']],resource=row['resource']))
    generation_file=old/'generation-report.json';configuration_file=old/'configuration-report.json'
    assert sha(generation_file)==native['generationReportSha256']
    assert sha(configuration_file)==native['configurationReportSha256']
    inputs[str(generation_file)]=sha(generation_file);inputs[str(configuration_file)]=sha(configuration_file)
    generated={**json.loads(generation_file.read_text())['generatedHashes'],
        **json.loads(configuration_file.read_text())['sourceHashes']}
    assert all(native['sourceHashes'][name]==digest for name,digest in generated.items())
    records=[]
    for name,digest in native['dependencyHashes'].items():
        path=Path(name).resolve();raw=path.read_bytes();assert hashlib.sha256(raw).hexdigest()==digest
        classified=classifier.classify(raw[:12000].decode('utf-8',errors='replace'))
        result={key:value for key,value in classified.items() if key not in ('notices','permissiveNotices')}
        if path.is_relative_to(sdk):
            package,relative=sdk_owner(path)
            package['roles'].add('compiler-included-file');package['includedFiles']+=1
            origin='sdk';package_name=package['name']
        else:
            assert path.is_relative_to(source),'unclassified native source root'
            relative=path.relative_to(source).as_posix();origin='native';package_name=None
        is_generated=str(path) in generated
        if is_generated and result['attention']=='inheritance-review':
            result=dict(license='generated-no-explicit-notice',attention='generated-review')
        records.append(dict(path=relative,origin=origin,package=package_name,sha256=digest,
            generatedByBoundRecipe=is_generated,scannedPrefixBytes=min(12000,len(raw)),**result))
    for row in provenance.values():
        row['roles']=sorted(row['roles']) or ['not-observed-in-measured-link-or-includes']
    resources=[unit for unit in units if unit['resource']]
    assert len(resources)==1 and any(row['origin']=='native' and row['path']==resources[0]['source'] and
        row['sha256']==resources[0]['sha256'] for row in records),'native resource source unresolved'
    for filename,value in (('sdk-members.json',sdk_records),('sdk-standalone.json',standalone),
        ('sdk-packages.json',list(provenance.values())),('native-units.json',units),('notice-inputs.json',records)):
        save(output/filename,value)
    for name,digest in inputs.items():assert sha(name)==digest,name
    verify(native)
    save(output/'report.json',dict(passed=True,inputs=inputs,nativeRecipeSha256=native['recipeSha256'],
        referenceProviderSha256=native['providerSha256'],relinkReportSha256=sha(output/'relink.json'),mapSha256=sha(new_map),
        nativeUnits=len(units),nativeResourceUnits=sum(row['resource'] for row in units),nativeArchiveMembers=len(native_members),
        sdkArchivesWithSelectedMembers=len(grouped),sdkArchiveMembers=len(sdk_records),sdkStandaloneObjects=len(standalone),
        measuredDependencyFiles=len(records),sdkFilesIncluded=sum(row['origin']=='sdk' for row in records),
        noticeAttention=dict(sorted(Counter(row['attention'] for row in records).items())),
        sdkPackagesWithLinkContributions=sum(row['archiveMembers']+row['standaloneObjects']>0 for row in provenance.values()),
        noUnresolvedNativeResourceObject=True,resource=resources[0],
        artifacts={name:sha(output/name) for name in ('sdk-members.json','sdk-standalone.json','sdk-packages.json','native-units.json','notice-inputs.json')},
        nativeObjectReuseForDiagnosticRelink=True,sourceCompilationRepeated=False,providerPromoted=False,
        fileNoticesIndividuallyReviewed=False,licenseApproval=False,distributionApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,nativeUnits=len(units),sdkMembers=len(sdk_records),noticeInputs=len(records))))


if __name__=='__main__':main()
