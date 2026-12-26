"""Build one-unit NVIC serialization candidates with a full native reference.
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
from build_single_capture import once

CHECKER=r'''
static __thread bool nvic_reference_testing;
static __thread bool nvic_reference_synthetic_done;
static int nvic_compare_section(const NVICState *s)
{
    GByteArray *left=g_byte_array_new(),*right=g_byte_array_new();
    int a=save_nvic_section(left,s);
    int b=save_section(right,3,DEVICE_GET_CLASS(s)->vmsd,(void*)s);
    bool same=a==b && left->len==right->len && !memcmp(left->data,right->data,left->len);
    g_byte_array_unref(left);g_byte_array_unref(right);return same?0:-EPROTO;
}
static int nvic_reference_check(LqTcgArmRunner *runner,const uint8_t *data,size_t size)
{
    if(nvic_reference_testing)return 0;
    nvic_reference_testing=true;
    uint8_t *reference=NULL;size_t length=0;
    int status=nvic_reference_capture(runner,&reference,&length);
    bool equal=!status && length==size && !memcmp(reference,data,size);
    g_free(reference);
    if(equal && !nvic_reference_synthetic_done){
        NVICState *s=g_memdup2(ARM_CPU(runner->io->cpu)->env.nvic,sizeof(*s));
        uint32_t seed=0x419a17u;
        for(unsigned turn=0;turn<16 && equal;++turn){
            for(unsigned i=0;i<NVIC_MAX_VECTORS;++i){
                VecInfo *v=&s->vectors[i];seed=seed*1664525u+1013904223u;
                v->prio=(int16_t)(seed>>16);
                v->enabled=(uint8_t)seed;v->pending=(uint8_t)(seed>>8);
                v->active=(uint8_t)(seed>>16);v->level=(uint8_t)(seed>>24);
            }
            s->vectors[turn].prio=(int16_t[]){-32768,-3,-2,-1,0,255,32767,1}[turn%8];
            s->prigroup[M_REG_NS]=seed;
            equal=!nvic_compare_section(s);
        }
        g_free(s);nvic_reference_synthetic_done=true;
        if(equal)fprintf(stderr,"nvicSyntheticVectors=8192\n");
    }
    nvic_reference_testing=false;
    if(!equal){fprintf(stderr,"single capture reference mismatch: NVIC\n");return -EPROTO;}
    return 0;
}
'''


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','before','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    original=next(f for f in trusted if f.name=='arm_snapshot.c')
    before=a.before.resolve();assert sha(before)==trusted[original]
    source=ROOT/'engine/cpu/tcg/arm_snapshot.c'
    inputs={str(f.resolve()):sha(f) for f in (a.native,before,source,Path(__file__),Path(__file__).with_name('build_single_capture.py'))}
    generated={};artifacts={};commands=[];closures={};providers={};metadata={}
    def write(file,body):file.write_bytes(body.encode('utf-8'));generated[str(file)]=sha(file)
    def run(name,cmd,cwd=out):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,r.returncode,log)
        return log.read_text(encoding='utf-8',errors='replace')
    current=source.read_text(encoding='utf-8');previous=before.read_text(encoding='utf-8')
    reference=previous[previous.index('int lq_tcg_arm_snapshot_capture('):previous.index('\nint lq_tcg_arm_save(')]
    reference=once(reference,'int lq_tcg_arm_snapshot_capture(','static int nvic_reference_capture(')
    anchor='        const size_t length = blob->len;'
    diagnostic=once(current,anchor,anchor+'\n        status=nvic_reference_check(runner,blob->data,length);\n        if(status){g_byte_array_unref(blob);return status;}')
    diagnostic=once(diagnostic,'int lq_tcg_arm_snapshot_capture(',reference+'\n'+CHECKER+'\nint lq_tcg_arm_snapshot_capture(')
    corrupt=once(diagnostic,'        status=nvic_reference_check(runner,blob->data,length);',
        '        if(!nvic_reference_testing)blob->data[length-1]^=1;\n        status=nvic_reference_check(runner,blob->data,length);')
    row=next(r for r in native['commands'] if '-c' in r['command'] and Path(r['command'][r['command'].index('-c')+1]).name=='arm_snapshot.c')
    for variant,body in (('fast',current),('diagnostic',diagnostic),('corrupt',corrupt)):
        folder=out/variant;folder.mkdir();file=folder/'arm_snapshot.c';write(file,body)
        scan=list(row['dependencies']);index=next(i for i,v in enumerate(scan) if Path(v).name=='arm_snapshot.c');scan[index]=str(file)
        scan[1:1]=['-I'+str(original.parent)]
        files=dependencies(run(variant+'-dependencies',scan,row['cwd']).encode(),Path(row['cwd']))
        allowed={**trusted,**{Path(f).resolve():h for f,h in generated.items()}}
        for f in files:assert f in allowed and sha(f)==allowed[f],f
        closure=folder/'closure.json';save(closure,{str(f):sha(f) for f in files});closures[str(closure)]=sha(closure)
        cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(file);cmd[1:1]=['-I'+str(original.parent)]
        obj=folder/'snapshot.obj'
        for flag,value in (('-o',obj),('-MF',folder/'snapshot.d'),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
        run(variant+'-compile',cmd,row['cwd']);artifacts[str(obj)]=sha(obj)
        link=list(native['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'))
        objects=shlex.split(Path(link[index][1:]).read_text());assert objects.count(row['output'])==1
        rsp=folder/'objects.rsp';write(rsp,'\n'.join(shlex.quote(str(obj) if v==row['output'] else v) for v in objects)+'\n')
        link[index]='@'+str(rsp);dll=folder/'provider.dll';link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(folder/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        assert not any('out-implib' in v or 'output-def' in v for v in link)
        run(variant+'-link',link,native['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);providers[variant]=str(dll)
    objdump=Path(native['sdkRoot'])/'bin/objdump.exe';inputs[str(objdump)]=sha(objdump)
    for name,dll in {'reference':native['provider'],**providers}.items():
        text=run(name+'-metadata',[objdump,'-p',dll]);section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        metadata[name]=dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M),
            imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text))),resource={k:v for k,v in inspect(dll).items() if k!='path'})
        assert len(metadata[name]['exports'])==205
    assert all(v==metadata['reference'] for v in metadata.values())
    assert b'nvicSyntheticVectors' not in Path(providers['fast']).read_bytes()
    for group in (inputs,generated,artifacts,closures):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,commands=commands,
        providers=providers,metadata=metadata,nativeReport=str(a.native.resolve()),nativeUnitsRebuiltPerProvider=1,nativeUnitsReusedPerProvider=721,
        fastHasNoDiagnosticCheck=True,diagnosticByteComparison=True,syntheticVectorsPerProcess=8192,productionProviderPromoted=False))
    print(json.dumps(dict(passed=True,nativeUnitsRebuiltPerProvider=1,exports=205)))


if __name__=='__main__':main()
