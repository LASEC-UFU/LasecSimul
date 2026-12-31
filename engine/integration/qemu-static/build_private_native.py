"""Compile declared private source substitutions against an immutable Native graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess
from native_packet_sdk import environment,sha,save
from prepare_provider_resources import dependencies
from provider_resource_info import inspect
from test_context_retirement import verify


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','plan','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();native=json.loads(args.native.read_text());plan=json.loads(args.plan.read_text());verify(native)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    trusted={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in native[group].items()}
    generated={str(Path(file).resolve()):digest for file,digest in plan['files'].items()}
    for file,digest in generated.items():assert sha(file)==digest,file
    allowed={**trusted,**{Path(file):digest for file,digest in generated.items()}}
    inputs={str(file.resolve()):sha(file) for file in (args.native,args.plan,Path(__file__))}
    env=environment(Path(native['sdkRoot']));commands=[];artifacts={};providers={};metadata={};counts={}
    def run(name,command,cwd):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=240)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=result.returncode,log=str(log)))
        save(out/'commands.json',commands);assert not result.returncode,log
        return log.read_text(encoding='utf-8',errors='replace')
    base_link=list(native['linkCommand'])
    extra=plan.get('privateExtraExports',[])
    if extra:
        definition=Path(plan['linkDefinition']).resolve();assert str(definition) in generated
        original=next(Path(file).resolve() for file in native['linkInputHashes'] if file.endswith('.def'))
        index=next(i for i,file in enumerate(base_link) if Path(file).resolve()==original);base_link[index]=str(definition)
        expected=original.read_text()+''.join(' '+row['name']+' @'+str(row['ordinal'])+'\n' for row in extra)
        assert definition.read_text()==expected
        assert len({row['name'] for row in extra})==len(extra) and all(re.fullmatch('lq_test_[a-z_]+',row['name']) for row in extra)
        assert [row['ordinal'] for row in extra]==list(range(max(map(int,re.findall(r'@(\d+)',original.read_text())))+1,max(map(int,re.findall(r'@(\d+)',original.read_text())))+1+len(extra)))
    response_index=next(i for i,value in enumerate(base_link) if value.startswith('@'))
    original_objects=shlex.split(Path(base_link[response_index][1:]).read_text())
    for variant,substitutions in plan['variants'].items():
        assert re.fullmatch('[a-z][a-z0-9-]*',variant) and substitutions
        folder=out/variant;folder.mkdir();objects=original_objects.copy();changed={};closure_hashes={}
        source_hashes=dict(native['sourceHashes'])
        for index,item in enumerate(substitutions):
            original=Path(item['original']).resolve();source=Path(item['source']).resolve()
            assert original in trusted and str(source) in generated
            def compiled_source(row):
                source=Path(row['command'][row['command'].index('-c')+1])
                return source.resolve() if source.is_absolute() else (Path(row['cwd'])/source).resolve()
            row=next(row for row in native['commands'] if '-c' in row['command'] and compiled_source(row)==original)
            assert objects.count(row['output'])==1
            scan=list(row['dependencies']);operand=next(i for i,value in enumerate(scan) if value.endswith(original.name));scan[operand]=str(source)
            scan[1:1]=['-I'+str(original.parent)]
            closure=dependencies(run(f'{variant}-{index}-dependencies',scan,row['cwd']).encode(),Path(row['cwd']))
            for file in closure:assert file in allowed and sha(file)==allowed[file],file;closure_hashes[str(file)]=sha(file)
            command=list(row['command']);command[command.index('-c')+1]=str(source);command[1:1]=['-I'+str(original.parent)]
            obj=folder/(str(index)+'.obj')
            for flag,value in (('-o',obj),('-MF',folder/(str(index)+'.d')),('-MQ',obj)):command[command.index(flag)+1]=str(value)
            run(f'{variant}-{index}-compile',command,row['cwd']);artifacts[str(obj)]=sha(obj)
            objects[objects.index(row['output'])]=str(obj);changed[row['output']]=str(obj);source_hashes[str(source)]=sha(source)
        response=folder/'objects.rsp';response.write_bytes(('\n'.join(shlex.quote(value) for value in objects)+'\n').encode());generated[str(response)]=sha(response)
        command=base_link.copy();command[response_index]='@'+str(response);dll=folder/'provider.dll';command[command.index('-o')+1]=str(dll)
        command=[('-Wl,-Map,'+str(folder/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in command]
        run(variant+'-link',command,native['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);providers[variant]=str(dll);counts[variant]=len(changed)
        derived={group:dict(native[group]) for group in ('dependencyHashes','externalHashes','objectHashes','linkInputHashes')}
        derived['dependencyHashes'].update(closure_hashes);derived['linkInputHashes'][str(response)]=sha(response)
        if extra:derived['linkInputHashes'][str(definition)]=sha(definition)
        for old,new in changed.items():derived['objectHashes'].pop(old);derived['objectHashes'][new]=sha(new)
        receipt=dict(passed=True,sourceHashes=source_hashes,**derived,provider=str(dll),providerSha256=sha(dll),sdkRoot=native['sdkRoot'],
            nativeReport=str(args.native.resolve()),parentNativeReportSha256=sha(args.native),sourceUnits=native['sourceUnits'],nativeObjectReuse=True,
            nativeUnitsRebuilt=len(changed),nativeUnitsReused=native['sourceUnits']-len(changed),privateCandidate=True,
            productionProviderPromoted=False,inputs=inputs,artifacts={str(dll):sha(dll)},compilerJobs=1,fullAuditComplete=False)
        save(folder/'report.json',receipt);verify(receipt)
    tool=Path(native['sdkRoot'])/'bin/objdump.exe';inputs[str(tool)]=sha(tool)
    for name,dll in {'reference':native['provider'],**providers}.items():
        text=run(name+'-metadata',[tool,'-p',dll],out);section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        metadata[name]=dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M),
            imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text))),resource={key:value for key,value in inspect(dll).items() if key!='path'})
    assert metadata['reference']['exports']
    for name,value in metadata.items():
        expected=metadata['reference']['exports']+([(str(row['ordinal']-1),str(row['ordinal']),row['name']) for row in extra] if name!='reference' else [])
        assert sorted(value['exports'])==sorted(expected) and value['imports']==metadata['reference']['imports'] and value['resource']==metadata['reference']['resource']
    if plan.get('diagnosticMarker'):assert plan['diagnosticMarker'].encode() not in Path(providers['fast']).read_bytes()
    for group in (inputs,generated,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,
        providers=providers,metadata=metadata,nativeReport=str(args.native.resolve()),rebuiltUnitsPerVariant=counts,
        nativeObjectReuse=True,productionProviderPromoted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,rebuiltUnitsPerVariant=counts)))


if __name__=='__main__':main()
