# SPDX-License-Identifier: GPL-3.0-or-later
"""Reject bundle corruption and invalid destinations before native compilation."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from native_owned_bundle import inventory,sha,save


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('bundle','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();source=a.bundle.resolve();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    before=inventory(source);commands=[];cases=[]
    def run(name,root,arguments,negative=True,optimize=False):
        argv=[sys.executable,'-B',*(['-O'] if optimize else []),str(root/'rebuild.py'),*arguments]
        result=subprocess.run(argv,cwd=out,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
        log=out/(name+'.log');log.write_bytes(result.stdout)
        commands.append(dict(name=name,command=argv,returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands)
        assert (result.returncode!=0 if negative else result.returncode==0),(name,result.stdout[-1500:])
        if negative:
            if name in ('loader','payload','extra','checkpoint-loader','single-capture-loader','nvic-loader','numeric-loader','unit-tb-loader','view-loader'):assert b'bundle inventory changed' in result.stdout
            elif name=='schema':assert b"data['schema']==1" in result.stdout
            elif name.startswith('jobs-'):assert b'jobs must be between 1 and 2' in result.stdout
            elif name=='optimized':assert b'Python without -O' in result.stdout
            else:assert b'not output.exists() and not output.is_relative_to(root)' in result.stdout
            if '--output' in arguments:
                target=Path(arguments[arguments.index('--output')+1]);assert not target.with_name(target.name+'-bundle-execution.json').exists()
        if negative:cases.append(dict(name=name,rejected=True))
    run('positive',source,['verify'],negative=False)
    profile=json.loads((source/'update/owned-update.json').read_text())
    payload='update/'+next(iter(profile['updates'].values()))['payload'] if profile['version'] in (4,5,6,7,8,9) else 'update/payload/arm_slice.c'
    targets=[('loader','tools/native_owned_update.py'),('payload',payload),('extra',None),('schema','bundle.json')]
    if profile['version'] in (4,5,6,7,8,9):targets.append(('checkpoint-loader','tools/native_checkpoint_update.py'))
    if profile['version'] in (5,6,7,8,9):targets.append(('single-capture-loader','tools/native_single_capture_update.py'))
    if profile['version'] in (6,7,8,9):targets.append(('nvic-loader','tools/native_nvic_snapshot_update.py'))
    if profile['version'] in (7,8,9):targets.append(('numeric-loader','tools/native_cpu_numeric_update.py'))
    if profile['version'] in (8,9):targets.append(('unit-tb-loader','tools/native_unit_tb_update.py'))
    if profile['version']==9:targets.append(('view-loader','tools/native_snapshot_view_update.py'))
    for name,target in targets:
        destination=out/name;mutable={target} if target else set()
        if name=='schema':mutable.add('bundle.sha256')
        def copy(file,dest):
            if Path(file).relative_to(source).as_posix() in mutable:shutil.copy2(file,dest)
            else:
                try:os.link(file,dest)
                except OSError:shutil.copy2(file,dest)
            return dest
        shutil.copytree(source,destination,copy_function=copy)
        if name in ('loader','payload','checkpoint-loader','single-capture-loader','nvic-loader','numeric-loader','unit-tb-loader','view-loader'):
            file=destination/target;file.write_bytes(file.read_bytes()+b'\n# changed\n' if name=='loader' else file.read_bytes()+b'\n/* changed */\n')
        elif name=='extra':(destination/'unexpected.txt').write_text('unexpected\n')
        else:
            descriptor=json.loads((destination/'bundle.json').read_text());descriptor['schema']=2
            save(destination/'bundle.json',descriptor);(destination/'bundle.sha256').write_text(sha(destination/'bundle.json')+'\n')
        run(name,destination,['verify'])
    def args(output,work,jobs=2):
        result=['build','--output',str(output),'--jobs',str(jobs)]
        for name in ('sdk-root','generator-python','configuration-source-root','configuration-sdk-root','configuration-python'):
            result+=['--'+name,str(out/'unused')]
        return result+['--configuration-work-root',str(work)]
    for jobs in (0,3):
        output=out/('jobs-'+str(jobs));run('jobs-'+str(jobs),source,args(output,out/'configuration',jobs));assert not output.exists()
    output=out/'optimized';run('optimized',source,args(output,out/'configuration'),optimize=True);assert not output.exists()
    existing=out/'existing';existing.mkdir();sentinel=existing/'keep.txt';sentinel.write_text('keep\n')
    run('existing',source,args(existing,out/'configuration'));assert list(existing.iterdir())==[sentinel] and sentinel.read_text()=='keep\n'
    output=source/'unexpected-output';run('inside-output',source,args(output,out/'configuration'));assert not output.exists()
    output=out/'inside-work';run('inside-work',source,args(output,source/'unexpected-work'));assert not output.exists() and not (source/'unexpected-work').exists()
    assert inventory(source)==before,'accepted bundle was modified'
    save(out/'report.json',dict(passed=True,inputs={str(source/'bundle.json'):sha(source/'bundle.json'),str(Path(__file__).resolve()):sha(__file__),
        str(Path(__file__).with_name('native_owned_bundle.py').resolve()):sha(Path(__file__).with_name('native_owned_bundle.py'))},
        commands=commands,controls=cases,acceptedBundleUnchanged=True,compilerInvoked=False,unchangedDiagnosticFilesHardlinked=True))
    print(json.dumps(dict(passed=True,negativeControls=len(cases),acceptedBundleUnchanged=True)))


if __name__=='__main__':main()
