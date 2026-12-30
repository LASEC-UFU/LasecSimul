"""Build a private aggregate run receipt from two verified native owner units.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--native',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--corrupt-register',action='store_true',help='Negative control: alter sampled R7 without changing the guest')
    args=parser.parse_args();base=json.loads(args.native.read_text());verify(base)
    assert base['sourceUnits']==722
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=out/'source';source.mkdir()
    inputs={str(f.resolve()):sha(f) for f in (args.native,Path(__file__),
            Path(__file__).with_name('prepare_provider_resources.py'),Path(__file__).with_name('test_context_retirement.py'))}
    for name in ('irq_run_receipt.h','irq_run_receipt_instance.inc','irq_run_receipt_engine.inc'):
        file=Path(__file__).with_name(name);inputs[str(file.resolve())]=sha(file);shutil.copy2(file,source/name)
    if args.corrupt_register:
        file=source/'irq_run_receipt_engine.inc';text=file.read_text(encoding='utf-8')
        marker='    *out=next;return status;';assert text.count(marker)==1
        file.write_bytes(text.replace(marker,'    next.regs[7]^=1;\n'+marker).encode('utf-8'))
    rows=[row for row in base['commands'] if '-c' in row['command'] and
          Path(row['command'][row['command'].index('-c')+1]).name in ('arm_instance.c','arm_engine.c')]
    assert len(rows)==2
    env=dict(os.environ);env['PATH']=str(Path(rows[0]['command'][0]).parent)+';'+env['PATH']
    commands=[];closures={};replacements={};newRows=[];newSources={};artifacts={}
    def run(name,command,cwd):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=result.returncode,log=str(log),sha256=sha(log)))
        save(out/'commands.json',commands)
        assert not result.returncode,(name,log.read_text(errors='replace')[-2500:])
        return log.read_bytes()
    allowed={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in base[group].items()}
    for row in rows:
        original=Path(row['command'][row['command'].index('-c')+1]);name=original.name
        own=ROOT/'engine/cpu/tcg'/name
        # Use the complete composed source, including the reviewed checkpoint
        # insertions. Root's base file alone is not that native composition.
        assert sha(original)==allowed[original.resolve()],name
        inputs[str(own)]=sha(own)
        include='irq_run_receipt_instance.inc' if name=='arm_instance.c' else 'irq_run_receipt_engine.inc'
        target=source/name;target.write_bytes(original.read_bytes()+('\n#include "'+include+'"\n').encode())
        newSources[str(target)]=sha(target);artifacts[str(target)]=sha(target)
        obj=out/(name+'.obj');dep=out/(name+'.d');command=list(row['command'])
        command[command.index('-c')+1]=str(target);command.insert(1,'-I'+str(original.parent))
        for flag,value in (('-o',obj),('-MF',dep),('-MQ',obj)):
            if flag in command:command[command.index(flag)+1]=str(value)
        scan=[];skip=False
        for value in command:
            if skip:skip=False;continue
            if value in ('-o','-MF','-MQ','-MT'):skip=True;continue
            if value in ('-MD','-MMD'):continue
            if value=='-c':scan.extend(('-M','-MT','irq-receipt-deps'));continue
            scan.append(value)
        closure=dependencies(run('deps-'+name,scan,row['cwd']),Path(row['cwd']))
        local={file.resolve():sha(file) for file in source.iterdir() if file.is_file()}
        for file in closure:
            digest=local.get(file.resolve(),allowed.get(file.resolve()))
            assert digest and sha(file)==digest,file
            closures[str(file)]=digest
        run('compile-'+name,command,row['cwd'])
        replacements[row['output']]=str(obj);artifacts[str(obj)]=sha(obj)
        newRows.append(dict(row,command=command,dependencies=scan,output=str(obj)))
    link=list(base['linkCommand']);index=next(i for i,value in enumerate(link) if value.startswith('@'))
    oldRsp=Path(link[index][1:]);objects=shlex.split(oldRsp.read_text())
    assert all(objects.count(file)==1 for file in replacements)
    rsp=out/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(replacements.get(file,file)) for file in objects)+'\n',encoding='utf-8',newline='\n')
    link[index]='@'+str(rsp)
    definition=next(Path(file) for file in base['linkInputHashes'] if file.endswith('.def'))
    text=definition.read_text();ordinal=max(map(int,re.findall(r'@(\d+)',text)))+1
    newDef=source/'checked-arm.def';newDef.write_text(text+' lq_test_irq_run_receipt @'+str(ordinal)+'\n',encoding='utf-8',newline='\n')
    index=next(i for i,file in enumerate(link) if Path(file).resolve()==definition.resolve());link[index]=str(newDef)
    dll=out/'provider.dll';link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link]
    run('link',link,rows[0]['cwd'])
    native=copy.deepcopy(base)
    for row in rows:
        original=row['command'][row['command'].index('-c')+1]
        native['sourceHashes'].pop(original,None);native['dependencyHashes'].pop(original,None)
    native['sourceHashes'].update(newSources);native['dependencyHashes'].update(closures)
    for old,new in replacements.items():
        native['objectHashes'].pop(old);native['objectHashes'][new]=sha(new)
        native['linkInputHashes'].pop(old,None);native['linkInputHashes'][new]=sha(new)
    for old,new in ((oldRsp,rsp),(definition,newDef)):
        native['linkInputHashes'].pop(str(old),None);native['linkInputHashes'][str(new)]=sha(new)
    recipe=out/'build-recipe.json';save(recipe,dict(kind='irq-run-receipt-private-v1',parentNativeReportSha256=sha(args.native),inputs=inputs,sourceHashes=newSources))
    native.update(provider=str(dll),providerSha256=sha(dll),nativeObjectReuse=True,reusedObjects=720,recompiledUnits=2,
        fullNativeRebuild=False,parentNativeReportSha256=sha(args.native),recipeSha256=sha(recipe),executions=commands,
        commands=newRows,linkCommand=link,diagnosticHooks=True)
    verify(native);save(out/'native-report.json',native)
    for file in (dll,rsp,newDef,recipe,out/'native-report.json'):artifacts[str(file)]=sha(file)
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,closures=closures,commands=commands,
        nativeReport=str(out/'native-report.json'),provider=str(dll),providerSha256=sha(dll),
        recompiledUnits=2,reusedObjects=720,compilerJobs=1,privateExtraExports=1,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,provider=str(dll),providerSha256=sha(dll))))


if __name__=='__main__':main()
