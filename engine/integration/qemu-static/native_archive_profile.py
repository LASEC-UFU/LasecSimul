"""Prove which native archive units are absent from a frozen ARM DLL.
Relink mode reuses protected objects for diagnosis, not a clean build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime,timezone
import hashlib
import json
from pathlib import Path
import re
import shlex
import shutil
import struct
import subprocess
import time
from native_packet_sdk import packet,sdk_files,sha,save,substitute,environment
from test_context_retirement import verify


def basename(value):return value.replace('\\','/').rsplit('/',1)[-1]
def selection(recipe,text):
    found={}
    for archive,member in re.findall(r'(native-\d+\.a)\(([^)]+)\)',text):found.setdefault(archive,set()).add(member)
    assert set(found)=={'native-%d.a'%i for i in range(len(recipe['archives']))}
    chosen=[]
    for i,members in enumerate(recipe['archives']):
        names={basename(recipe['units'][n]['output']):n for n in members};assert len(names)==len(members)
        assert found['native-%d.a'%i]<=set(names)
        chosen.append([n for n in members if basename(recipe['units'][n]['output']) in found['native-%d.a'%i]])
    explicit=recipe['explicit'];assert len(set(explicit))==len(explicit)
    selected=sorted(set(explicit).union(*(set(group) for group in chosen)))
    assert all(0<=n<len(recipe['units']) for n in selected)
    return chosen,selected


def pe_image(path):
    raw=bytearray(Path(path).read_bytes());assert raw[:2]==b'MZ';pe=struct.unpack_from('<I',raw,0x3c)[0]
    assert raw[pe:pe+4]==b'PE\0\0' and struct.unpack_from('<H',raw,pe+4)[0]==0x8664
    optional=pe+24;assert struct.unpack_from('<H',raw,optional)[0]==0x20b
    base=struct.unpack_from('<Q',raw,optional+24)[0];flags=struct.unpack_from('<H',raw,optional+70)[0]
    count=struct.unpack_from('<H',raw,pe+6)[0];size=struct.unpack_from('<H',raw,pe+20)[0];table=optional+size
    sections=[]
    for i in range(count):
        at=table+40*i;name=bytes(raw[at:at+8]).rstrip(b'\0').decode('ascii');virtual,address,length,offset=struct.unpack_from('<IIII',raw,at+8)
        assert offset+length<=len(raw);sections.append(dict(name=name,rva=address,virtualSize=virtual,rawSize=length,offset=offset))
    def file_offset(rva):
        matches=[s['offset']+rva-s['rva'] for s in sections if s['rva']<=rva<s['rva']+min(s['rawSize'],s['virtualSize'])]
        assert len(matches)==1;return matches[0]
    export=struct.unpack_from('<I',raw,optional+112)[0];assert export
    fields={}
    for name,offset in [('COFF timestamp',pe+8),('PE checksum',optional+64),('export timestamp',file_offset(export)+4)]:
        fields[name]=dict(offset=offset,value=struct.unpack_from('<I',raw,offset)[0]);raw[offset:offset+4]=b'\0'*4
    return bytes(raw),dict(imageBase=base,dllCharacteristics=flags,metadataFields=fields,sections=sections)


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','native','sdk-root','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();source=a.packet.resolve();sdk=a.sdk_root.resolve();out=a.output.resolve();recipe=packet(source);sdk_files(recipe,sdk)
    native=json.loads(a.native.read_text(encoding='utf-8'));assert native['passed'] and native['sourceUnits']==916 and not native['nativeObjectReuse'];verify(native)
    assert native['recipeSha256']==sha(source/'recipe.json') and len(recipe['units'])==916
    old=Path(native['provider']).parent;map_file=old/'provider.map';text=map_file.read_text(encoding='utf-8',errors='replace')
    archives,selected=selection(recipe,text);omitted=sorted(set(range(len(recipe['units'])))-set(selected))
    assert len(selected)==722 and len(omitted)==194 and list(map(len,archives))==[259,6]
    assert not any('whole-archive' in token for token in native['linkCommand'])
    baseline_image,baseline_pe=pe_image(native['provider']);assert baseline_pe['dllCharacteristics']&0x60==0x60
    out.mkdir(parents=True,exist_ok=False);commands=[];protected={};artifacts={};env=environment(sdk)
    inputs={str(Path(__file__).resolve()):sha(__file__),str(a.native.resolve()):sha(a.native),str(source/'recipe.json'):sha(source/'recipe.json'),str(map_file):sha(map_file)}
    for name in ('native_packet_sdk.py','test_context_retirement.py'):file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    snapshots=out/'executed-source';snapshots.mkdir();aliases={}
    for name,digest in inputs.items():
        if Path(name).suffix!='.py':continue
        snapshot=snapshots/Path(name).name;shutil.copy2(name,snapshot);assert sha(snapshot)==digest
        aliases[name]=dict(sha256=digest,snapshot=str(snapshot));artifacts[str(snapshot)]=digest
    save(out/'source-aliases.json',aliases);artifacts[str(out/'source-aliases.json')]=sha(out/'source-aliases.json')
    shutil.copytree(old/'source',out/'source',copy_function=shutil.copy2);objects={}
    for index in selected:
        original=native['commands'][index]['output'];old_file=Path(original);digest=native['objectHashes'][original];assert sha(old_file)==digest
        new=out/old_file.name;shutil.copy2(old_file,new);assert sha(new)==digest;objects[index]=new;protected[str(old_file)]=digest;artifacts[str(new)]=digest
    def run(name,argv,cwd,success=True):
        start=datetime.now(timezone.utc).isoformat();wall=time.perf_counter();result=subprocess.run(list(map(str,argv)),cwd=cwd,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=300)
        log=out/(name+'.log');log.write_bytes(result.stdout);commands.append(dict(name=name,command=list(map(str,argv)),cwd=str(cwd),returncode=result.returncode,
            successExpected=success,startedUtc=start,elapsedSeconds=time.perf_counter()-wall,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert (result.returncode==0 if success else result.returncode!=0),(name,result.stdout.decode(errors='replace')[-3000:]);return result.stdout
    def create_archives(directory,groups,label):
        directory.mkdir(exist_ok=True)
        for i,members in enumerate(groups):
            rsp=directory/('archive-%d.rsp'%i);rsp.write_text('\n'.join(shlex.quote(objects[n].as_posix()) for n in members)+'\n',encoding='utf-8')
            run(label+'-archive-'+str(i),[sdk/'bin/ar.exe','rcs',directory/('native-%d.a'%i),'@'+str(rsp)],directory)
        rsp=directory/'rebuilt.rsp';rsp.write_text('\n'.join(shlex.quote(objects[n].as_posix()) for n in recipe['explicit'])+'\n',encoding='utf-8')
    def link(directory,label,success=True):
        def change(value):
            value=substitute(value,old/'source',(out/'source').as_posix())
            return substitute(value,old,directory.as_posix())
        command=[change(token) for token in native['linkCommand']]
        assert not any('--image-base' in token for token in command)
        # Preferred base otherwise depends on the output pathname in this
        # linker. Keep the reference value; ASLR/high-entropy flags remain.
        command.insert(1,'-Wl,--image-base='+hex(baseline_pe['imageBase']))
        cwd=Path(change(native['commands'][0]['cwd']));return run(label,command,cwd,success)
    create_archives(out,archives,'selected');link(out,'selected-link')
    dll=out/Path(native['provider']).name;image,metadata=pe_image(dll)
    equal=image==baseline_image
    save(out/'image-comparison.json',dict(passed=equal,baseline=baseline_pe,candidate=metadata,normalizedSha256=hashlib.sha256(image).hexdigest(),
        baselineNormalizedSha256=hashlib.sha256(baseline_image).hexdigest(),onlyNormalizedFields=['COFF timestamp','PE checksum','export timestamp'],
        originalImagesModified=False,preferredBasePreserved=True,aslrFlagsPreserved=metadata['dllCharacteristics']==baseline_pe['dllCharacteristics']))
    assert equal and metadata['imageBase']==baseline_pe['imageBase'] and metadata['dllCharacteristics']==baseline_pe['dllCharacteristics'],'relink image changed outside declared metadata'
    assert selection(recipe,(out/'provider.map').read_text(encoding='utf-8',errors='replace'))==(archives,selected)
    # A map-selected member must not be mistaken for an unused build unit.
    first=re.search(r'native-0\.a\(([^)]+)\)',text)[1];removed=next(n for n in archives[0] if basename(recipe['units'][n]['output'])==first)
    negative=out/'missing used member';groups=[list(group) for group in archives];groups[0].remove(removed);create_archives(negative,groups,'negative')
    body=link(negative,'missing-used-member-link',False);assert b'undefined reference' in body or b'cannot export' in body
    for file,digest in {**inputs,**protected,**artifacts}.items():assert sha(file)==digest,file
    verify(native)
    identities=[dict(originalIndex=i,output=recipe['units'][i]['output'],command=recipe['units'][i]['command']) for i in selected]
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,
        sourcePacket=str(source),sourceRecipeSha256=sha(source/'recipe.json'),referenceNative=str(a.native.resolve()),referenceProviderSha256=native['providerSha256'],
        referenceMapSha256=sha(map_file),originalUnits=916,selectedUnits=722,omittedUnits=194,explicitUnits=457,originalArchiveMembers=[449,10],selectedArchiveMembers=[259,6],
        selectedOriginalIndices=selected,omittedOriginalIndices=omitted,selectedArchives=archives,unitIdentities=identities,provider=str(dll),providerSha256=sha(dll),
        imageEqualExceptDeclaredMetadata=True,negativeControlRemovedUsedIndex=removed,negativeControlLinkRefused=True,nativeObjectReuse=True,
        sourceCompilationRepeated=False,usedForDiagnosisOnly=True,freshReducedBuildAccepted=False,allArchitecturesAccepted=False,performanceGainMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,selectedUnits=722,omittedUnits=194,imageEqualExceptDeclaredMetadata=True,diagnosticObjectReuse=True)))


if __name__=='__main__':main()
