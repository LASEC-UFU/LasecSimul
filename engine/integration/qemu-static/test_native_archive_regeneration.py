"""Regenerate the accepted ARM profile with automatically recorded source epochs.
Relinks protected objects for diagnosis; never claims another clean native build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime,timezone
import json
from pathlib import Path
import shutil
import subprocess
import sys
import time
from native_packet_sdk import packet,sdk_files,sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','native','sdk-root','accepted-packet','accepted-native','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    a=parser.parse_args();out=a.output.resolve();source=a.packet.resolve();sdk=a.sdk_root.resolve()
    original=packet(source);accepted=packet(a.accepted_packet.resolve());sdk_files(original,sdk)
    native=json.loads(a.native.read_text(encoding='utf-8'));built=json.loads(a.accepted_native.read_text(encoding='utf-8'));verify(native);verify(built)
    assert original['version']==2 and accepted['version']==3
    assert native['passed'] and native['recipeSha256']==sha(source/'recipe.json')
    assert built['passed'] and built['sourceUnits']==722 and not built['nativeObjectReuse']
    assert built['recipeSha256']==sha(a.accepted_packet/'recipe.json')
    out.mkdir(parents=True,exist_ok=False);commands=[];cases=[]
    inputs={str(p.resolve()):sha(p) for p in (a.native,a.accepted_native,a.accepted_packet/'recipe.json',source/'recipe.json')}
    for name in ('test_native_archive_regeneration.py','native_archive_profile.py','prepare_native_archive_profile.py','native_packet_sdk.py','test_context_retirement.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    def run(name,argv,marker,success=True,absent=None):
        wall=time.perf_counter();started=datetime.now(timezone.utc).isoformat()
        result=subprocess.run(list(map(str,argv)),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=600)
        log=out/(name+'.log');log.write_bytes(result.stdout)
        commands.append(dict(name=name,command=list(map(str,argv)),returncode=result.returncode,successExpected=success,
            startedUtc=started,elapsedSeconds=time.perf_counter()-wall,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert (result.returncode==0 if success else result.returncode!=0) and marker in result.stdout,(name,result.stdout.decode(errors='replace')[-2000:])
        if absent:assert not absent.exists(),name
        cases.append(dict(name=name,passed=True,outputAbsent=bool(absent)));save(out/'cases.json',cases)
    here=Path(__file__).parent;proof=out/'automatic proof'
    run('automatic-proof',[sys.executable,here/'native_archive_profile.py','--packet',source,'--native',a.native,'--sdk-root',sdk,'--output',proof],b'"passed": true')
    report=json.loads((proof/'report.json').read_text(encoding='utf-8'));aliases=json.loads((proof/'source-aliases.json').read_text(encoding='utf-8'))
    assert report['passed'] and report['nativeObjectReuse'] and report['usedForDiagnosisOnly'] and report['negativeControlLinkRefused']
    assert len(aliases)==3
    for name,row in aliases.items():assert row['sha256']==report['inputs'][name]==sha(row['snapshot'])
    def prepare(proof_file,target):
        return [sys.executable,here/'prepare_native_archive_profile.py','--packet',source,'--native',a.native,'--proof',proof_file,'--output',target]
    regenerated=out/'regenerated packet';run('regenerate',prepare(proof/'report.json',regenerated),b'"passed": true')
    recipe=packet(regenerated);assert recipe==accepted and sha(regenerated/'recipe.json')==built['recipeSha256']
    for name in (*recipe['files'],'replay.py','recipe.sha256','profile-parent-recipe.json','profile-parent-map.txt'):
        assert sha(regenerated/name)==sha(a.accepted_packet/name),name
    # Private metadata fixtures leave both accepted packets and the positive
    # proof intact; no negative case invokes a native compiler or linker.
    for name,marker in (('missing-aliases',b'source-aliases.json'),('missing-source',b'source epoch set changed'),
            ('snapshot-tamper',b'source epoch fingerprint changed'),('snapshot-escape',b'source epoch path changed'),
            ('alias-fingerprint',b'source epoch fingerprint changed')):
        directory=out/name;directory.mkdir();shutil.copy2(proof/'report.json',directory/'report.json')
        shutil.copytree(proof/'executed-source',directory/'executed-source',copy_function=shutil.copy2)
        rows=json.loads((proof/'source-aliases.json').read_text(encoding='utf-8'))
        for key,row in rows.items():row['snapshot']=str(directory/'executed-source'/Path(key).name)
        key=next(iter(rows))
        if name=='missing-source':rows.pop(key)
        elif name=='snapshot-tamper':
            file=Path(rows[key]['snapshot']);file.write_bytes(file.read_bytes()+b'\n# deliberate private fingerprint control\n')
        elif name=='snapshot-escape':rows[key]['snapshot']=key
        elif name=='alias-fingerprint':rows[key]['sha256']='0'*64
        if name!='missing-aliases':save(directory/'source-aliases.json',rows)
        target=out/(name+'-not-created');run(name,prepare(directory/'report.json',target),marker,False,target)
    for file,digest in inputs.items():assert sha(file)==digest,file
    verify(native);verify(built);packet(source);packet(a.accepted_packet.resolve())
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,cases=cases,negativeControls=5,automaticSnapshots=3,
        regeneratedRecipeSha256=sha(regenerated/'recipe.json'),acceptedRecipeSha256=built['recipeSha256'],recipeByteIdentical=True,
        sourceAndReplayBytesIdentical=True,acceptedProviderSha256=built['providerSha256'],diagnosticObjectReuse=True,
        nativeCompilationRepeated=False,freshNativeBuildRepeated=False,fullR02Complete=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,automaticSnapshots=3,recipeByteIdentical=True,negativeControls=5)))


if __name__=='__main__':main()
