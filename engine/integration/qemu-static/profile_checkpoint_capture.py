"""Sample native checkpoint capture stages in a private one-unit DLL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shlex
import statistics
import subprocess
from native_packet_sdk import environment,sha,save
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from run_checkpoint_cost import differences

HEADER=r'''
#ifndef LQ_CHECKPOINT_COST_PHASES_H
#define LQ_CHECKPOINT_COST_PHASES_H
#include <windows.h>
#include <stdio.h>
typedef struct { bool sample;unsigned index;uint64_t call,ticks[8];int64_t previous; } LqCheckpointCostProbe;
static __thread uint64_t checkpoint_cost_calls;
static __thread int64_t checkpoint_cost_frequency;
static LqCheckpointCostProbe checkpoint_cost_begin(void) {
    LqCheckpointCostProbe p={.call=++checkpoint_cost_calls};p.sample=(p.call%67)==1;
    if(p.sample){LARGE_INTEGER q;if(!checkpoint_cost_frequency){if(!QueryPerformanceFrequency(&q) || q.QuadPart<=0)abort();checkpoint_cost_frequency=q.QuadPart;}
        if(!QueryPerformanceCounter(&q))abort();p.previous=q.QuadPart;}
    return p;
}
static void checkpoint_cost_mark(LqCheckpointCostProbe *p) {
    if(!p->sample)return;if(p->index>=8)abort();LARGE_INTEGER q;if(!QueryPerformanceCounter(&q))abort();
    p->ticks[p->index++]=(uint64_t)(q.QuadPart-p->previous);p->previous=q.QuadPart;
}
static void checkpoint_cost_dump(const LqCheckpointCostProbe *p,size_t bytes) {
    if(!p->sample)return;g_assert(p->index==8);
    fprintf(stderr,"checkpointCapture={\"call\":%llu,\"frequency\":%lld,\"snapshotBytes\":%llu,\"ticks\":[",
        (unsigned long long)p->call,(long long)checkpoint_cost_frequency,(unsigned long long)bytes);
    for(unsigned i=0;i<8;++i)fprintf(stderr,"%s%llu",i?",":"",(unsigned long long)p->ticks[i]);fprintf(stderr,"]}\n");
}
#endif
'''
NAMES=('sizeQuery','blobAllocation','wireSave','ownedDecode','preflight','ramCapture','prefixCapture','clockReserve')


def once(text,old,new):
    assert text.count(old)==1,(old,text.count(old));return text.replace(old,new)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','client','cost','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    client=json.loads(a.client.read_text());cost=json.loads(a.cost.read_text());assert client['passed'] and cost['passed']
    assert client['nativeProviderSha256']==native['providerSha256'] and cost['pairedWindows']==560
    for report in (client,cost):
        for group in ('inputs','protected','artifacts','closures','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.client,a.cost,a.descriptor,Path(__file__),Path(__file__).with_name('run_checkpoint_cost.py'))}
    generated={};artifacts={};commands=[]
    def write(file,body):file.write_bytes(body.encode('utf-8'));generated[str(file)]=sha(file)
    def run(name,cmd,cwd=out):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,r.returncode,log)
        return log.read_text(encoding='utf-8',errors='replace')
    row=next(row for row in native['commands'] if '-c' in row['command'] and Path(row['command'][row['command'].index('-c')+1]).name=='arm_instance.c')
    original=Path(row['command'][row['command'].index('-c')+1]);original=original if original.is_absolute() else (Path(row['cwd'])/original).resolve()
    assert sha(original)==native['sourceHashes'][str(original)]
    include=original.with_name('arm_checkpoint.inc');assert sha(include)==native['dependencyHashes'][str(include)]
    for file in (original,include):inputs[str(file)]=sha(file)
    write(out/'checkpoint-phases.h',HEADER)
    full=include.read_text(encoding='utf-8')
    start=full.index('static int checkpoint_begin_common(');end=full.index('\nint lq_tcg_arm_checkpoint_begin(',start)
    body=full[start:end]
    body=once(body,'    size_t size=0;uint8_t *blob=NULL;','    LqCheckpointCostProbe cost=checkpoint_cost_begin();\n    size_t size=0;uint8_t *blob=NULL;')
    anchors=[
        '    status=lq_tcg_arm_save(&in->runner,NULL,0,&size);',
        '    if(!status){blob=g_try_malloc(size);if(!blob)status=-ENOMEM;}',
        '    if(!status)status=lq_tcg_arm_save(&in->runner,blob,size,&size);',
        '    if(!status)status=lq_tcg_arm_snapshot_state(&in->runner,blob,size,&s->plan);',
        '    if(!status)status=lq_tcg_arm_checkpoint_ptimer_unchanged(system->systick[M_REG_NS].ptimer,&s->plan.controllers);',
        '    if(!status)status=lq_tcg_arm_checkpoint_memory_capture(&in->io,limit,&s->memory);',
    ]
    for anchor in anchors:body=once(body,anchor,anchor+'\n    checkpoint_cost_mark(&cost);')
    body=once(body,'    s->maximum_cycles=UINT64_MAX;','    checkpoint_cost_mark(&cost);\n    s->maximum_cycles=UINT64_MAX;')
    body=once(body,'    if(status){lq_tcg_arm_checkpoint_memory_free(&s->memory);g_free(s->prefix);g_free(s);return status;}',
        '    checkpoint_cost_mark(&cost);\n    if(status){lq_tcg_arm_checkpoint_memory_free(&s->memory);g_free(s->prefix);g_free(s);return status;}')
    body=once(body,'    s->instance=in;arm_checkpoint=s;*out=s->token;return 0;',
        '    s->instance=in;arm_checkpoint=s;*out=s->token;checkpoint_cost_dump(&cost,size);return 0;')
    write(out/'arm_checkpoint.inc',full[:start]+body+full[end:])
    body=once(original.read_text(encoding='utf-8'),'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "checkpoint-phases.h"')
    source=out/'arm_instance.c';write(source,body)
    scan=list(row['dependencies']);index=next(i for i,value in enumerate(scan) if Path(value).name==original.name);scan[index]=str(source)
    scan[1:1]=['-I'+str(out),'-I'+str(original.parent)]
    raw=run('dependencies',scan,row['cwd']);closure=dependencies(raw.encode('utf-8'),Path(row['cwd']))
    allowed={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in native[group].items()}
    allowed.update({Path(file).resolve():digest for file,digest in generated.items()})
    for file in closure:assert file in allowed and sha(file)==allowed[file],file
    closure_file=out/'closure.json';save(closure_file,{str(file):sha(file) for file in closure});generated[str(closure_file)]=sha(closure_file)
    cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(source);cmd[1:1]=['-I'+str(out),'-I'+str(original.parent)]
    obj=out/'arm_instance.obj'
    for flag,value in (('-o',obj),('-MF',out/'arm_instance.d'),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
    run('compile',cmd,row['cwd']);artifacts[str(obj)]=sha(obj)
    link=list(native['linkCommand']);index=next(i for i,value in enumerate(link) if value.startswith('@'))
    old=shlex.split(Path(link[index][1:]).read_text());assert old.count(row['output'])==1
    rsp=out/'objects.rsp';write(rsp,'\n'.join(shlex.quote(str(obj) if value==row['output'] else value) for value in old)+'\n')
    dll=out/'profile.dll';link[index]='@'+str(rsp);link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link]
    run('link',link,native['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll)
    expected=json.loads(Path(cost['references']['168000000-16384']['file']).read_text());expected_ram=bytes.fromhex(expected['ramSnapshotsHex'])
    records=[]
    for mode in ('commit','prefix','replay','core'):
        for repeat in range(3):
            name=mode+'-'+str(repeat);state=out/(name+'.json');ram=out/(name+'.ram')
            text=run(name,[client['executables']['msvc'],dll,a.descriptor.resolve(),168000000,mode,16,16384,1024,4,state,ram,'profile'])
            value=json.loads(state.read_text());assert value['profiled'] and value['closed'] and value['affinityRestored']
            assert not differences(expected['state'],value,expected_ram,ram.read_bytes()),name
            samples=[json.loads(match) for match in re.findall(r'^checkpointCapture=(\{[^\n]+\})$',text,re.MULTILINE)]
            assert len(samples)==17 and [sample['call'] for sample in samples]==list(range(1,1089,67))
            phases={phase:statistics.median(sample['ticks'][index]*1e9/sample['frequency'] for sample in samples) for index,phase in enumerate(NAMES)}
            for file in (state,ram):artifacts[str(file)]=sha(file)
            records.append(dict(mode=mode,repeat=repeat,samples=samples,phaseMedianNs=phases,state=str(state),ram=str(ram)))
    for group in (inputs,generated,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    summary={mode:{phase:statistics.median(record['phaseMedianNs'][phase] for record in records if record['mode']==mode) for phase in NAMES} for mode in ('commit','prefix','replay','core')}
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,
        records=records,summary=summary,nativeUnitsRebuilt=1,nativeUnitsReused=721,processes=12,samples=204,
        fullStateEqualReference=True,profilingOnly=True,providerPromoted=False,throughputMeasured=False))
    print(json.dumps(dict(passed=True,processes=12,samples=204,nativeUnitsRebuilt=1)))

if __name__=='__main__':main()
