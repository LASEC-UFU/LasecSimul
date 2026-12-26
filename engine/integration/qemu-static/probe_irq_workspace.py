"""Build bounded automatic IRQ workspaces with the complete heap oracle.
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
from profile_native_irq import replace
from provider_resource_info import inspect
from test_context_retirement import verify
from test_service_api import ROOT

CHECKER=r'''
static __thread bool irq_workspace_testing,irq_workspace_done;
static int irq_workspace_compare(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *cpu,
    const LqTcgControllerSnapshot *controllers,LqTcgSnapshotIrq *out)
{
    LqTcgSnapshotIrq old={0},next={0};
    int a=irq_workspace_heap(runner,cpu,controllers,&old);
    int b=irq_workspace_stack(runner,cpu,controllers,&next);
    if(!a && !irq_workspace_testing){ /* CORRUPTION */ }
    if(a!=b || (!a && memcmp(&old,&next,sizeof(old)))){
        fprintf(stderr,"IRQ workspace reference mismatch status=%d/%d\n",a,b);return -EPROTO;
    }
    if(!b && out)*out=next;
    return b;
}
int lq_tcg_arm_snapshot_irq(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *cpu,
    const LqTcgControllerSnapshot *controllers,LqTcgSnapshotIrq *out)
{
    if(!out)return irq_workspace_stack(runner,cpu,controllers,out);
    int status=irq_workspace_compare(runner,cpu,controllers,out);
    if(status || irq_workspace_testing || irq_workspace_done)return status;
    irq_workspace_testing=true;
    LqTcgArmCpuSnapshot *c=g_memdup2(cpu,sizeof(*c));
    LqTcgControllerSnapshot *s=g_memdup2(controllers,sizeof(*s));
    uint32_t seed=0x924f41u;unsigned cases=0;
    for(unsigned pattern=0;pattern<16 && !status;++pattern)
      for(unsigned group=0;group<8 && !status;++group)
       for(unsigned mask=0;mask<4 && !status;++mask){
        s->priority_group=group;c->primask=mask&1;c->faultmask=mask>>1;
        c->m[1]=(uint32_t[]){0,4,64,128,252}[pattern%5];
        c->m[10]=pattern%s->num_irq;
        for(unsigned i=0;i<s->num_irq;++i){
            seed=seed*1664525u+1013904223u;
            s->vectors[i]=(LqTcgSnapshotVector){
                .priority=i<4?(int16_t)(i==2?-2:i==3?-1:0):(int16_t)(seed&252),
                .enabled=(uint8_t)((seed>>8)&1),.pending=(uint8_t)((seed>>9)&1),
                .active=(uint8_t)((seed>>10)&1),.level=(uint8_t)((seed>>11)&1)};
        }
        LqTcgSnapshotIrq sample;status=irq_workspace_compare(runner,c,s,&sample);++cases;
    }
    g_free(c);g_free(s);irq_workspace_testing=false;irq_workspace_done=!status;
    if(!status)fprintf(stderr,"irqWorkspaceSynthetic=%u cpuBytes=%zu nvicBytes=%zu\n",cases,sizeof(ARMCPU),sizeof(NVICState));
    return status;
}
'''


def candidate(text):
    return replace(text,'    g_autofree ARMCPU *scratch_cpu = g_new0(ARMCPU, 1);\n'
        '    g_autofree NVICState *scratch = g_new0(NVICState, 1);',
        '    _Static_assert(sizeof(ARMCPU)+sizeof(NVICState)<=128*1024,"bounded IRQ workspace");\n'
        '    ARMCPU cpu_storage={0};NVICState nvic_storage={0};\n'
        '    ARMCPU *scratch_cpu=&cpu_storage;NVICState *scratch=&nvic_storage;')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();native=json.loads(args.native.read_text());verify(native)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    row=next(row for row in native['commands'] if any(Path(value).name=='nvic-composed.c' for value in row['command']))
    original=Path(row['command'][row['command'].index('-c')+1]);assert original.is_absolute()
    trusted={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in native[group].items()}
    assert sha(original)==trusted[original.resolve()]
    own=ROOT/'engine/cpu/tcg/arm_snapshot_irq.inc'
    bound=next(file for file in trusted if file.name==own.name);assert sha(own)==trusted[bound]
    old=own.read_text(encoding='utf-8');new=candidate(old)
    heap=replace(old,'int lq_tcg_arm_snapshot_irq(','static int irq_workspace_heap(')
    stack=replace(new,'int lq_tcg_arm_snapshot_irq(','static int irq_workspace_stack(')
    diagnostic=heap+'\n'+stack+'\n'+CHECKER
    corrupt=replace(diagnostic,'/* CORRUPTION */','next.execution_priority^=1;')
    inputs={str(file.resolve()):sha(file) for file in (args.native,own,Path(__file__))}
    env=environment(Path(native['sdkRoot']));commands=[];artifacts={};generated={};providers={};metadata={}
    def write(file,text):file.write_bytes(text.encode());generated[str(file)]=sha(file)
    def run(name,command,cwd):
        log=out/(name+'.log');command=list(map(str,command))
        with log.open('wb') as stream:result=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=240)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=result.returncode,log=str(log)))
        save(out/'commands.json',commands);assert not result.returncode,log
        return log.read_text(encoding='utf-8',errors='replace')
    wrapper=original.read_text(encoding='utf-8');anchor='#include "'+bound.as_posix()+'"'
    assert wrapper.count(anchor)==1
    link=list(native['linkCommand']);response_index=next(i for i,value in enumerate(link) if value.startswith('@'))
    objects=shlex.split(Path(link[response_index][1:]).read_text());assert objects.count(row['output'])==1
    for variant,body in (('fast',new),('diagnostic',diagnostic),('corrupt',corrupt)):
        directory=out/variant;directory.mkdir();include=directory/'workspace.inc';source=directory/'nvic-composed.c'
        write(include,body);write(source,replace(wrapper,anchor,'#include "'+include.as_posix()+'"'))
        # Windows paths may mix separators; compare resolved paths only for the
        # one C source operand, never for switches or option payloads.
        scan=list(row['dependencies']);index=next(i for i,value in enumerate(scan) if value.endswith('nvic-composed.c'));scan[index]=str(source)
        closure=dependencies(run(variant+'-dependencies',scan,row['cwd']).encode(),Path(row['cwd']))
        allowed={**trusted,**{Path(file).resolve():digest for file,digest in generated.items()}}
        for file in closure:assert file in allowed and sha(file)==allowed[file],file
        command=list(row['command']);command[command.index('-c')+1]=str(source);obj=directory/'irq.obj'
        for flag,value in (('-o',obj),('-MF',directory/'irq.d'),('-MQ',obj)):command[command.index(flag)+1]=str(value)
        run(variant+'-compile',command,row['cwd']);artifacts[str(obj)]=sha(obj)
        response=directory/'objects.rsp';write(response,'\n'.join(shlex.quote(str(obj) if value==row['output'] else value) for value in objects)+'\n')
        command=list(link);command[response_index]='@'+str(response);dll=directory/'provider.dll';command[command.index('-o')+1]=str(dll)
        command=[('-Wl,-Map,'+str(directory/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in command]
        run(variant+'-link',command,row['cwd']);artifacts[str(dll)]=sha(dll);providers[variant]=str(dll)
        derived={group:dict(native[group]) for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes')}
        derived['sourceHashes'].update({str(source):sha(source),str(include):sha(include)})
        derived['dependencyHashes'].update({str(file):sha(file) for file in closure})
        derived['objectHashes'].pop(row['output']);derived['objectHashes'][str(obj)]=sha(obj)
        derived['linkInputHashes'][str(response)]=sha(response)
        receipt=dict(passed=True,**derived,provider=str(dll),providerSha256=sha(dll),sdkRoot=native['sdkRoot'],
            nativeReport=str(args.native.resolve()),parentNativeReportSha256=sha(args.native),sourceUnits=722,
            nativeObjectReuse=True,nativeUnitsRebuilt=1,nativeUnitsReused=721,privateCandidate=True,productionProviderPromoted=False,
            inputs={str(args.native.resolve()):sha(args.native),str(Path(__file__).resolve()):sha(__file__)},
            artifacts={str(dll):sha(dll)},compilerJobs=1,fullAuditComplete=False)
        save(directory/'report.json',receipt);verify(receipt)
    tool=Path(native['sdkRoot'])/'bin/objdump.exe';inputs[str(tool)]=sha(tool)
    for name,dll in {'reference':native['provider'],**providers}.items():
        text=run(name+'-metadata',[tool,'-p',dll],out);section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        metadata[name]=dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M),
            imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text))),resource={k:v for k,v in inspect(dll).items() if k!='path'})
        assert len(metadata[name]['exports'])==205
    assert all(value==metadata['reference'] for value in metadata.values())
    assert b'IRQ workspace reference mismatch' not in Path(providers['fast']).read_bytes()
    for group in (inputs,generated,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,
        providers=providers,metadata=metadata,nativeReport=str(args.native.resolve()),nativeUnitsRebuiltPerProvider=1,
        nativeUnitsReusedPerProvider=721,fastHasNoDiagnosticCheck=True,productionProviderPromoted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,providers=providers,nativeUnitsRebuiltPerProvider=1)))


if __name__=='__main__':main()
