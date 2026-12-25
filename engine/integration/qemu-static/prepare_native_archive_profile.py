"""Derive a frozen 722-unit ARM recipe from a verified 916-unit link map.
Sources and capability scope stay unchanged; fresh compilation is required.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import shutil
from native_packet_sdk import packet,sha,save
from native_archive_profile import selection,pe_image
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','native','proof','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();source=a.packet.resolve();out=a.output.resolve();old=packet(source)
    native=json.loads(a.native.read_text(encoding='utf-8'));proof=json.loads(a.proof.read_text(encoding='utf-8'));verify(native)
    assert old['version']==2 and len(old['units'])==916 and native['sourceUnits']==916 and native['passed'] and not native['nativeObjectReuse']
    assert sha(source/'recipe.json')==native['recipeSha256']==proof['sourceRecipeSha256']
    assert proof['passed'] and proof['nativeObjectReuse'] and proof['usedForDiagnosisOnly'] and not proof['freshReducedBuildAccepted']
    assert proof['imageEqualExceptDeclaredMetadata'] and proof['negativeControlLinkRefused'] and proof['referenceProviderSha256']==native['providerSha256']
    aliases=json.loads((a.proof.parent/'source-aliases.json').read_text(encoding='utf-8'));used_aliases={}
    expected={name:digest for name,digest in proof['inputs'].items() if Path(name).suffix=='.py'}
    assert set(aliases)==set(expected),'source epoch set changed'
    for name,digest in expected.items():
        alias=aliases[name];snapshot=Path(alias['snapshot']).resolve()
        assert snapshot==(a.proof.parent/'executed-source'/Path(name).name).resolve(),'source epoch path changed'
        assert alias['sha256']==digest and sha(snapshot)==digest,'source epoch fingerprint changed'
    for group in ('inputs','protected','artifacts'):
        for name,digest in proof[group].items():
            if sha(name)==digest:continue
            assert Path(name).name=='native_packet_sdk.py' and name in aliases and aliases[name]['sha256']==digest
            snapshot=Path(aliases[name]['snapshot']);assert sha(snapshot)==digest;used_aliases[name]=aliases[name]
    for row in proof['commands']:assert sha(a.proof.parent/row['log'])==row['logSha256']
    assert sha(proof['provider'])==proof['providerSha256']
    parent_image,metadata=pe_image(native['provider']);candidate_image,_=pe_image(proof['provider']);assert parent_image==candidate_image
    map_file=Path(native['provider']).parent/'provider.map';assert sha(map_file)==proof['referenceMapSha256']
    groups,selected=selection(old,map_file.read_text(encoding='utf-8',errors='replace'))
    assert selected==proof['selectedOriginalIndices'] and groups==proof['selectedArchives'] and len(selected)==722
    index={old:new for new,old in enumerate(selected)};recipe=copy.deepcopy(old);recipe['version']=3
    recipe['units']=[old['units'][i] for i in selected];recipe['explicit']=[index[i] for i in old['explicit']]
    recipe['archives']=[[index[i] for i in group] for group in groups]
    assert not any('--image-base' in value for value in recipe['link']);recipe['link'].insert(1,'-Wl,--image-base='+hex(metadata['imageBase']))
    recipe['archiveProfile']=dict(kind='frozen ARM link-map closure',parentRecipe='profile-parent-recipe.json',parentMap='profile-parent-map.txt',
        parentRecipeSha256=sha(source/'recipe.json'),parentMapSha256=sha(map_file),parentProviderSha256=native['providerSha256'],
        selectedOriginalIndices=selected,preferredImageBase=metadata['imageBase'],originalUnits=916,compiledUnits=722)
    recipe['scope']='Frozen ARM DLL: compile only the 722 units selected by its accepted link map, retaining all 457 explicit units, unchanged sources/SDK and preferred base/ASLR flags. No removal from other variants, runtime speed claim, licensing or full audit acceptance.'
    out.mkdir(parents=True,exist_ok=False)
    for name,row in recipe['files'].items():
        dest=out/name;dest.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(source/name,dest);assert sha(dest)==row['templateSha256']
    shutil.copy2(source/'recipe.json',out/'profile-parent-recipe.json');shutil.copy2(map_file,out/'profile-parent-map.txt')
    replay=Path(__file__).with_name('native_packet_sdk.py');shutil.copy2(replay,out/'replay.py');recipe['replaySha256']=sha(out/'replay.py')
    save(out/'recipe.json',recipe);(out/'recipe.sha256').write_text(sha(out/'recipe.json')+'\n',encoding='utf-8');packet(out)
    inputs={str(Path(__file__).resolve()):sha(__file__),str(replay.resolve()):sha(replay),str(a.native.resolve()):sha(a.native),str(a.proof.resolve()):sha(a.proof)}
    for name in ('native_archive_profile.py','test_context_retirement.py'):file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    save(out/'archive-profile-change.json',dict(passed=True,inputs=inputs,inputAliases=used_aliases,sourcePacket=str(source),sourceRecipeSha256=sha(source/'recipe.json'),
        referenceNative=str(a.native.resolve()),referenceProviderSha256=native['providerSha256'],proofReport=str(a.proof.resolve()),proofSha256=sha(a.proof),
        recipeSha256=sha(out/'recipe.json'),sourceFiles=len(recipe['files']),sourceBodiesUnchanged=recipe['files']==old['files'],sdkRequirementsUnchanged=recipe['sdkFiles']==old['sdkFiles'],
        explicitUnitsUnchanged=len(recipe['explicit'])==457,originalUnits=916,compiledUnits=722,omittedUnits=194,selectedArchiveMembers=list(map(len,groups)),
        selectedOriginalIndices=selected,preferredImageBase=metadata['imageBase'],dllCharacteristics=metadata['dllCharacteristics'],runtimeCapabilitiesRemoved=False,
        freshReducedBuildAccepted=False,performanceGainMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,compiledUnits=722,omittedUnits=194,sourceBodiesUnchanged=True,output=str(out))))


if __name__=='__main__':main()
