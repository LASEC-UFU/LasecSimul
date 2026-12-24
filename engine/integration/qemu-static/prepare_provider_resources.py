"""Replace the upstream application's PE resource in a private native source packet.
No accepted object, packet, source or DLL is edited. This is not license approval.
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
from test_service_api import ROOT,sha,save


def dependencies(raw,cwd):
    body=raw.decode().replace('\r\n','\n').replace('\\\n',' ').split(':',1)[1]
    result=[]
    for name in re.findall(r'(?:\\[ \t#]|[^\s])+',body):
        p=Path(re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$'))
        result.append(p.resolve() if p.is_absolute() else (cwd/p).resolve())
    return result


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','baseline','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();packet=args.packet.resolve();out=args.output.resolve()
    old=json.loads((packet/'recipe.json').read_text(encoding='utf-8'));baseline=json.loads(args.baseline.read_text(encoding='utf-8'))
    assert baseline['passed'] and not baseline['nativeObjectReuse'] and baseline['sourceUnits']==916
    assert sha(baseline['provider'])==baseline['providerSha256']
    assert sha(packet/'recipe.json')==baseline['recipeSha256']==(packet/'recipe.sha256').read_text().strip()
    assert sha(packet/'replay.py')==old['replaySha256']
    for name,record in old['files'].items():assert sha(packet/name)==record['templateSha256'],name
    for name,digest in old['external'].items():assert sha(name)==digest,name
    assert len(old['units'])==916
    resource_indices=[i for i,r in enumerate(old['units']) if r['resource']];assert len(resource_indices)==1
    index=resource_indices[0];resource=ROOT/'engine/cpu/platform/windows/provider_version.rc'
    key='fs/project/'+resource.relative_to(ROOT).as_posix();rc='@@SOURCE@@/'+key[len('fs/'):]
    removed=('fs/native/src-module/version.rc','fs/native/src-module/pc-bios/qemu-nsis.ico')
    assert all(name in old['files'] for name in removed)
    compiler=Path(old['link'][0]);sdk=compiler.parent.parent.resolve();windres=compiler.with_name('windres.exe')
    assert compiler.is_file() and windres.is_file() and str(windres) in old['external']
    env=dict(os.environ);env['PATH']=str(compiler.parent)+';'+env['PATH']
    scan=[str(compiler),'-DRC_INVOKED','-M','-MT','lqdeps','-x','c',str(resource)]
    p=subprocess.run(scan,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True)
    extra={}
    for path in dependencies(p.stdout,ROOT):
        if path==resource:continue
        assert path.is_relative_to(sdk),('resource dependency outside owned source/SDK',str(path))
        extra[str(path)]=sha(path)
    assert extra
    recipe=copy.deepcopy(old);recipe['files']={n:r for n,r in old['files'].items() if n not in removed}
    recipe['files'][key]=dict(origin=str(resource),originSha256=sha(resource),templateSha256=sha(resource))
    recipe['external'].update(extra)
    output=old['units'][index]['output']
    recipe['units'][index]=dict(resource=True,cwd='@@SOURCE@@/project',output=output,
        command=[str(windres),'--input-format=rc','--output-format=coff','--target=pe-x86-64','--preprocessor='+str(compiler),
            '--preprocessor-arg=-E','--preprocessor-arg=-xc','--preprocessor-arg=-DRC_INVOKED','-i',rc,'-o',output],
        dependencies=[str(compiler),'-DRC_INVOKED','-M','-MT','lqdeps','-x','c',rc])
    recipe['referenceProviderSha256']=baseline['providerSha256']
    recipe['scope']='Frozen native CPU implementation with owned DLL VERSIONINFO resource, no upstream application icon; SDK/configuration generators/licensing and full lifecycle remain separate gates.'
    replay=(packet/'replay.py').read_bytes()
    assert replay.count(b"default=8)")==1 and replay.count(b"assert 1<=a.jobs<=32")==1
    assert replay.count(b"def main():\n")==1
    replay=replay.replace(b"default=8)",b"default=2)")
    replay=replay.replace(b"def main():\n", b"def main():\n    if not __debug__:raise SystemExit('verification requires Python without -O')\n")
    replay=replay.replace(b"else:assert 1<=a.jobs<=32;build(a)",b"else:\n        if not 1<=a.jobs<=2:raise SystemExit('jobs must be between 1 and 2')\n        build(a)")
    recipe['replaySha256']=hashlib.sha256(replay).hexdigest()
    assert all(recipe['units'][i]==old['units'][i] for i in range(len(old['units'])) if i!=index)
    out.mkdir(parents=True,exist_ok=False)
    for name,record in recipe['files'].items():
        dest=out/name;dest.parent.mkdir(parents=True,exist_ok=True)
        shutil.copy2(resource if name==key else packet/name,dest)
        assert sha(dest)==record['templateSha256']
    (out/'replay.py').write_bytes(replay)
    save(out/'recipe.json',recipe);(out/'recipe.sha256').write_text(sha(out/'recipe.json')+'\n')
    save(out/'resource-change.json',dict(passed=True,baselineReport=str(args.baseline.resolve()),baselineReportSha256=sha(args.baseline),
        baselinePacket=str(packet),baselineRecipeSha256=sha(packet/'recipe.json'),baselineProviderSha256=baseline['providerSha256'],
        recipeSha256=sha(out/'recipe.json'),resourceIndex=index,ownedResource=str(resource),ownedResourceSha256=sha(resource),
        removed={name:old['files'][name] for name in removed},changedUnits=1,unchangedUnits=915,sourceUnits=916,
        sourceFiles=len(recipe['files']),extraSdkHeaders=extra,scanCommand=scan,scanStdout=p.stdout.decode(),
        replayJobLimit=2,replayChangesOnlyJobDefaultAndCap=False,replayChangesOnlyEntryGuardsAndJobLimit=True,baselineReplaySha256=old['replaySha256'],
        inputs={str(Path(__file__).resolve()):sha(__file__),str(ROOT/'engine/integration/qemu-static/test_service_api.py'):sha(ROOT/'engine/integration/qemu-static/test_service_api.py')},
        fullAuditComplete=False,licenseApproval=False))
    print(json.dumps(dict(passed=True,packet=str(out),changedUnits=1,unchangedUnits=915,sourceFiles=len(recipe['files']))))


if __name__=='__main__':main()
