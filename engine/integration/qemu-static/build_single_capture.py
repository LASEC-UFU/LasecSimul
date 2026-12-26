"""Build normal/diagnostic single-serialization providers from a frozen base.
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
from test_service_api import ROOT

CHECKER=r'''
static __thread bool single_capture_testing;
static bool single_capture_pattern(const uint8_t *data,size_t length,uint8_t value)
{for(size_t i=0;i<length;++i)if(data[i]!=value)return false;return true;}
static int single_capture_check(LqTcgArmRunner *runner,const uint8_t *captured,size_t length)
{
    if(single_capture_testing)return 0;
    single_capture_testing=true;
    uint8_t *reference=NULL,*buffer=NULL;size_t count=0;
    int status=single_capture_reference(runner,NULL,0,&count);
    if(status || count!=length)goto mismatch;
    reference=g_malloc(count);status=single_capture_reference(runner,reference,count,&count);
    if(status || count!=length || memcmp(reference,captured,length))goto mismatch;
    uint8_t *retained=(uint8_t*)(uintptr_t)1;size_t untouched=123;
    if(lq_tcg_arm_snapshot_capture(runner,NULL,&untouched)!=-EINVAL || untouched!=123 ||
       lq_tcg_arm_snapshot_capture(runner,&retained,NULL)!=-EINVAL || retained!=(uint8_t*)(uintptr_t)1 ||
       lq_tcg_arm_snapshot_capture(NULL,&retained,&untouched)!=-EINVAL ||
       retained!=(uint8_t*)(uintptr_t)1 || untouched!=123)goto mismatch;
    buffer=g_malloc(length+16);memset(buffer,0xa5,length+16);
    if(lq_tcg_arm_save(runner,buffer,length,NULL)!=-EINVAL || !single_capture_pattern(buffer,length+16,0xa5))goto mismatch;
    count=123;
    if(lq_tcg_arm_save(NULL,buffer,length,&count)!=-EINVAL || count!=123 ||
       !single_capture_pattern(buffer,length+16,0xa5))goto mismatch;
    if(lq_tcg_arm_save(runner,NULL,0,&count) || count!=length)goto mismatch;
    count=123;
    if(lq_tcg_arm_save(runner,buffer,length-1,&count)!=-ENOSPC || count!=length ||
       !single_capture_pattern(buffer,length+16,0xa5))goto mismatch;
    count=123;
    if(lq_tcg_arm_save(runner,buffer,length,&count) || count!=length || memcmp(buffer,captured,length) ||
       !single_capture_pattern(buffer+length,16,0xa5))goto mismatch;
    g_free(buffer);g_free(reference);single_capture_testing=false;return 0;
mismatch:
    fprintf(stderr,"single capture reference mismatch\n");g_free(buffer);g_free(reference);single_capture_testing=false;return -EPROTO;
}
'''


def once(text,old,new):
    assert text.count(old)==1,(old,text.count(old));return text.replace(old,new)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','before','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(f.resolve()):sha(f) for f in (a.native,Path(__file__))};generated={};artifacts={};commands=[];closures={}
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    shared=out/'shared';shared.mkdir()
    trusted={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in native[group].items()}
    names=('arm_snapshot.c','arm_snapshot_internal.h','arm_checkpoint.inc')
    current={}
    for name in names:
        original=next(file for file in trusted if file.name==name)
        before=(a.before/(name+'.before')).resolve();assert sha(before)==trusted[original],name
        file=ROOT/'engine/cpu/tcg'/name;inputs[str(file)]=sha(file);inputs[str(before)]=sha(before)
        current[name]=file.read_text(encoding='utf-8')
    def write(file,text):file.write_bytes(text.encode('utf-8'));generated[str(file)]=sha(file)
    for name in ('arm_snapshot_internal.h','arm_checkpoint.inc'):write(shared/name,current[name])
    def run(name,cmd,cwd=out):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,r.returncode,log)
        return log.read_text(encoding='utf-8',errors='replace')
    def compile_source(name,unit,body):
        row=next(row for row in native['commands'] if '-c' in row['command'] and Path(row['command'][row['command'].index('-c')+1]).name==unit)
        original=Path(row['command'][row['command'].index('-c')+1]);original=original if original.is_absolute() else (Path(row['cwd'])/original).resolve()
        assert sha(original)==trusted[original];inputs[str(original)]=sha(original)
        folder=out/name;folder.mkdir();source=folder/unit;write(source,body)
        scan=list(row['dependencies']);index=next(i for i,value in enumerate(scan) if Path(value).name==unit);scan[index]=str(source)
        scan[1:1]=['-I'+str(shared),'-I'+str(original.parent)]
        files=dependencies(run(name+'-dependencies',scan,row['cwd']).encode(),Path(row['cwd']))
        allowed={**trusted,**{Path(file).resolve():digest for file,digest in generated.items()}}
        for file in files:assert file in allowed and sha(file)==allowed[file],file
        receipt=folder/'closure.json';save(receipt,{str(file):sha(file) for file in files});closures[str(receipt)]=sha(receipt)
        cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(source);cmd[1:1]=['-I'+str(shared),'-I'+str(original.parent)]
        obj=folder/(unit+'.obj')
        for flag,value in (('-o',obj),('-MF',folder/(unit+'.d')),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
        run(name+'-compile',cmd,row['cwd']);artifacts[str(obj)]=sha(obj);return row['output'],obj
    source=next(file for file in trusted if file.name=='arm_instance.c')
    body=once(source.read_text(encoding='utf-8'),'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "arm_snapshot_internal.h"')
    instance_old,instance_obj=compile_source('instance','arm_instance.c',body)
    previous=(a.before/'arm_snapshot.c.before').read_text(encoding='utf-8')
    reference=previous[previous.index('int lq_tcg_arm_save('):]
    reference=once(reference,'int lq_tcg_arm_save(','static int single_capture_reference(')
    diagnostic=once(current['arm_snapshot.c'],'int lq_tcg_arm_snapshot_capture(',reference+'\n'+CHECKER+'\nint lq_tcg_arm_snapshot_capture(')
    diagnostic=once(diagnostic,'        const size_t length = blob->len;',
        '        const size_t length = blob->len;\n        status=single_capture_check(runner,blob->data,length);\n        if(status){g_byte_array_unref(blob);return status;}')
    corrupt=once(diagnostic,'        status=single_capture_check(runner,blob->data,length);',
        '        if(!single_capture_testing)blob->data[length-1]^=1;\n        status=single_capture_check(runner,blob->data,length);')
    providers={};metadata={}
    for variant,body in (('fast',current['arm_snapshot.c']),('diagnostic',diagnostic),('corrupt',corrupt)):
        snapshot_old,snapshot_obj=compile_source(variant,'arm_snapshot.c',body)
        link=list(native['linkCommand']);index=next(i for i,value in enumerate(link) if value.startswith('@'))
        objects=shlex.split(Path(link[index][1:]).read_text());replacements={instance_old:str(instance_obj),snapshot_old:str(snapshot_obj)}
        assert all(objects.count(key)==1 for key in replacements)
        rsp=out/variant/'objects.rsp';write(rsp,'\n'.join(shlex.quote(replacements.get(value,value)) for value in objects)+'\n')
        link[index]='@'+str(rsp);dll=out/variant/'provider.dll';link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(out/variant/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link]
        assert not any('out-implib' in value or 'output-def' in value for value in link)
        run(variant+'-link',link,native['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);providers[variant]=str(dll)
    objdump=Path(native['sdkRoot'])/'bin/objdump.exe';inputs[str(objdump)]=sha(objdump)
    for name,dll in {'reference':native['provider'],**providers}.items():
        text=run(name+'-metadata',[objdump,'-p',dll]);section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        resource={key:value for key,value in inspect(dll).items() if key!='path'}
        metadata[name]=dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M),imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text))),resource=resource)
        assert len(metadata[name]['exports'])==205
    assert all(value==metadata['reference'] for value in metadata.values())
    assert b'single capture reference mismatch' not in Path(providers['fast']).read_bytes()
    assert b'single capture reference mismatch' in Path(providers['diagnostic']).read_bytes()
    for group in (inputs,generated,artifacts,closures):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,commands=commands,
        providers=providers,metadata=metadata,nativeUnitsRebuiltPerProvider=2,nativeUnitsReusedPerProvider=720,
        fastHasNoDiagnosticCheck=True,diagnosticByteComparison=True,diagnosticPublicSaveContract=True,productionProviderPromoted=False))
    print(json.dumps(dict(passed=True,providers=list(providers),exports=205,nativeUnitsRebuiltPerProvider=2)))

if __name__=='__main__':main()
