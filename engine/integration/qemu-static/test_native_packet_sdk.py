"""Reject altered SDK/source identities, escaping paths and unsafe build modes.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
from datetime import datetime,timezone
import time
from native_packet_sdk import packet,sdk_files,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','sdk-root','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();original=a.packet.resolve();sdk=a.sdk_root.resolve();out=a.output.resolve()
    recipe=packet(original);bound=sdk_files(recipe,sdk);out.mkdir(parents=True,exist_ok=False);commands=[];cases=[]
    inputs={str(Path(__file__).resolve()):sha(__file__),str(original/'replay.py'):sha(original/'replay.py'),str(original/'recipe.json'):sha(original/'recipe.json')}
    helper=Path(__file__).resolve().with_name('native_packet_sdk.py');inputs[str(helper)]=sha(helper)
    def run(name,argv,expected,marker,absent=None):
        started=datetime.now(timezone.utc).isoformat();wall=time.perf_counter();r=subprocess.run(list(map(str,argv)),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
        log=out/(name+'.log');log.write_bytes(r.stdout)
        row=dict(name=name,command=list(map(str,argv)),returncode=r.returncode,expected=expected,startedUtc=started,elapsedSeconds=time.perf_counter()-wall,log=log.name,logSha256=sha(log))
        commands.append(row);save(out/'commands.json',commands)
        assert (r.returncode==0 if expected==0 else r.returncode!=0) and marker in r.stdout,(name,r.stdout.decode(errors='replace'))
        if absent:assert not absent.exists(),name
        cases.append(dict(name=name,passed=True,outputAbsent=bool(absent)));save(out/'cases.json',cases)
    def build_args(path=original,root=sdk,name='unused'):
        target=out/(name+'-not-created')
        return [sys.executable,path/'replay.py','build','--packet',path,'--sdk-root',root,'--output',target],target
    run('positive-verify',[sys.executable,original/'replay.py','verify','--packet',original,'--sdk-root',sdk],0,b'packet and SDK verified')
    argv,target=build_args(name='optimized');argv.insert(1,'-O');run('optimized-python',argv,1,b'verification requires Python without -O',target)
    for jobs in (0,3):
        argv,target=build_args(name='jobs-'+str(jobs));run('jobs-'+str(jobs),argv+['--jobs',jobs],1,b'jobs must be between 1 and 2',target)
    # A full copy keeps every other SDK input present. The actual private
    # header is changed, rather than changing the expected digest alone.
    bad=sdk.parent/(out.name+'-altered-sdk')
    run('clone-for-tamper',[sys.executable,original/'replay.py','clone-sdk','--packet',original,'--sdk-root',sdk,'--output',bad],0,b'"passed": true')
    header=bad/'include/stdint.h';before=sha(header);header.write_bytes(header.read_bytes()+b'\n/* deliberate fingerprint control */\n')
    argv,target=build_args(root=bad,name='altered-sdk');run('altered-sdk-header',argv,1,b'SDK prerequisite',target)
    mutations=[dict(kind='SDK header fingerprint',file=str(header),beforeSha256=before,afterSha256=sha(header))]
    for name,group,key in (('sdk-path-escape','sdkFiles','../escape.h'),('source-path-escape','files','../escape.c')):
        clone=out/name;shutil.copytree(original,clone,copy_function=shutil.copy2);r=json.loads((clone/'recipe.json').read_text(encoding='utf-8'))
        r[group]={key:next(iter(r[group].values())),**r[group]};save(clone/'recipe.json',r);(clone/'recipe.sha256').write_text(sha(clone/'recipe.json')+'\n',encoding='utf-8')
        argv,target=build_args(path=clone,name=name);run(name,argv,1,b'path escapes root',target)
    clone=out/'altered-template';shutil.copytree(original,clone,copy_function=shutil.copy2);key='fs/project/engine/cpu/platform/windows/provider_version.rc'
    file=clone/key;before=sha(file);file.write_bytes(file.read_bytes()+b'\n/* deliberate source fingerprint control */\n')
    argv,target=build_args(path=clone,name='altered-template');run('altered-template',argv,1,b'provider_version.rc',target)
    mutations.append(dict(kind='source template fingerprint',file=str(file),beforeSha256=before,afterSha256=sha(file)))
    if recipe['version']==3:
        for name,marker in (('profile-unit',b'archive profile units changed'),('profile-explicit',b'archive profile explicit set changed'),
                ('profile-archive',b'archive profile archive set changed'),('profile-map',b'archive profile parent map changed')):
            clone=out/name;shutil.copytree(original,clone,copy_function=shutil.copy2);r=json.loads((clone/'recipe.json').read_text(encoding='utf-8'))
            if name=='profile-unit':r['units'].pop()
            elif name=='profile-explicit':r['explicit'].pop()
            elif name=='profile-archive':r['archives'][0].pop()
            else:
                file=clone/r['archiveProfile']['parentMap'];file.write_bytes(file.read_bytes()+b'\nchanged map control\n')
            save(clone/'recipe.json',r);(clone/'recipe.sha256').write_text(sha(clone/'recipe.json')+'\n',encoding='utf-8')
            argv,target=build_args(path=clone,name=name);run(name,argv,1,marker,target)
    empty=out/'incomplete-sdk';empty.mkdir();argv,target=build_args(root=empty,name='incomplete-sdk');run('incomplete-sdk',argv,1,b'SDK prerequisite',target)
    run('positive-verify-after',[sys.executable,original/'replay.py','verify','--packet',original,'--sdk-root',sdk],0,b'packet and SDK verified')
    for f,h in {**inputs,**bound}.items():assert sha(f)==h,f
    assert sha(original/'recipe.json')==inputs[str(original/'recipe.json')]
    negative=sum(row['expected']!=0 for row in commands);assert negative==(12 if recipe['version']==3 else 8)
    save(out/'report.json',dict(passed=True,inputs=inputs,external=bound,commands=commands,cases=cases,negativeControls=negative,mutations=mutations,
        protectedPacket=str(original),protectedRecipeSha256=sha(original/'recipe.json'),sdkRoot=str(sdk),nativeCompilersInvoked=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=negative,cases=len(cases))))


if __name__=='__main__':main()
