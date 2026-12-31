"""Prepare two-plane live CPU/private RAM with sparse accepted publication.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import re
import shutil
from prepare_compact_frame import compiled_source,replace
from test_context_retirement import verify
from test_service_api import sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('compact','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--persistent-tracking',action='store_true')
    p.add_argument('--diagnostic-prefix',action='store_true')
    p.add_argument('--ingress',action='store_true')
    a=p.parse_args();compact=json.loads(a.compact.read_text());assert compact['passed']
    base=json.loads(Path(compact['nativeReport']).read_text());verify(base)
    native=copy.deepcopy(json.loads((a.compact.parent/'fast/report.json').read_text()));verify(native)
    native['commands']=copy.deepcopy(base['commands']);native['sdkRoot']=base['sdkRoot'];native['sourceUnits']=base['sourceUnits']
    for row in compact['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=row['name'].split('-')[1];scan=next(r for r in compact['commands'] if r['name']==f'fast-{index}-dependencies');source=compiled_source(row)
        original=next(r for r in native['commands'] if '-c' in r['command'] and compiled_source(r).name==source.name)
        original.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd'])
    native['linkCommand']=next(r['command'] for r in compact['commands'] if r['name']=='fast-link');verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);save(out/'parent-native.json',native);folder=out/'source';folder.mkdir();own=Path(__file__).parent
    files={};helpers=('live_block.h','live_memory.h','live_memory.inc','live_instance.inc','live_engine.inc','live_prefix.inc')
    if a.ingress:helpers+=('live_ingress.h','live_ingress_memory.inc','live_ingress_instance.inc','live_ingress_engine.inc')
    for name in helpers:(folder/name).write_bytes((own/name).read_bytes())
    instance=next(compiled_source(r) for r in native['commands'] if '-c' in r['command'] and compiled_source(r).name=='arm_instance.c')
    for file in instance.parent.iterdir():
        if file.suffix in ('.h','.inc'):
            target=folder/file.name;assert not target.exists();target.write_bytes(file.read_bytes())
    checkpoint=folder/'arm_checkpoint.inc';body=checkpoint.read_text()
    body=replace(body,'#include "checkpoint_journal.h"','#include "checkpoint_journal.h"\n#include "live_memory.h"')
    body=replace(body,'{return arm_checkpoint && arm_checkpoint->instance->cpu==cpu;}',
        '{return (arm_checkpoint && arm_checkpoint->instance->cpu==cpu) || lq_live_memory_bound(cpu);}')
    body=replace(body,'    ArmCheckpoint *s=arm_checkpoint;\n    if(s && s->instance->cpu==cpu && lq_checkpoint_journal_ram(s->memory,ram,size))',
        '    ArmCheckpoint *s=arm_checkpoint;\n    if(!s)lq_live_memory_before_store(cpu,ram,size,ra);\n    if(s && s->instance->cpu==cpu && lq_checkpoint_journal_ram(s->memory,ram,size))')
    body=replace(body,'    if(!s || s->instance->cpu!=cpu)return;',
        '    if(!s || s->instance->cpu!=cpu){lq_live_memory_publish(cpu);return;}')
    body=replace(body,'    const ArmCheckpoint *s=arm_checkpoint;\n    if(s && s->instance->cpu==cpu &&',
        '    const ArmCheckpoint *s=arm_checkpoint;\n    if(!s)lq_live_memory_before_helper(cpu,address,size);\n    if(s && s->instance->cpu==cpu &&')
    body=replace(body,'static bool checkpoint_prefix_safe(', '#include "live_prefix.inc"\nstatic bool checkpoint_prefix_safe(')
    body=replace(body,'!memcmp(&system->nvic,&s->prefix->nvic,sizeof(system->nvic))',
        'live_prefix_nvic_equal(&system->nvic,&s->prefix->nvic)')
    checkpoint.write_bytes(body.encode())
    if a.diagnostic_prefix:
        file=folder/'arm_checkpoint.inc';body=file.read_text()
        body=replace(body,'    if(!s->prefix || !s->deferred_instruction || s->instance->cpu->exception_index>=0)return false;',
            '    if(!s->prefix || !s->deferred_instruction || s->instance->cpu->exception_index>=0){fprintf(stderr,"livePrefixRefusal=prefix:%d,instruction:%d,exception:%d\\n",s->prefix!=NULL,s->deferred_instruction,s->instance->cpu->exception_index);return false;}')
        body=replace(body,'    return !memcmp(&current,&s->prefix->cpu,sizeof(current)) &&\n        live_prefix_nvic_equal(&system->nvic,&s->prefix->nvic);',
            '''    bool same=!memcmp(&current,&s->prefix->cpu,sizeof(current)) && !memcmp(&system->nvic,&s->prefix->nvic,sizeof(system->nvic));
    if(!same){
        const uint8_t *a=(const uint8_t*)&current,*b=(const uint8_t*)&s->prefix->cpu;
        for(size_t i=0;i<sizeof(current);++i)if(a[i]!=b[i]){fprintf(stderr,"livePrefixCpu=offset:%zu,current:%u,origin:%u\\n",i,a[i],b[i]);break;}
        a=(const uint8_t*)&system->nvic;b=(const uint8_t*)&s->prefix->nvic;
        for(size_t i=0;i<sizeof(system->nvic);++i)if(a[i]!=b[i]){fprintf(stderr,"livePrefixNvicByte=offset:%zu,current:%u,origin:%u,vectors:%zu\\n",i,a[i],b[i],offsetof(NVICState,vectors));break;}
        fprintf(stderr,"livePrefixNvic=equal:%d\\n",!memcmp(&system->nvic,&s->prefix->nvic,sizeof(system->nvic)));
    }return same;''')
        file.write_bytes(body.encode())
    if a.persistent_tracking:
        file=folder/'arm_checkpoint.inc';file.write_bytes(replace(file.read_text(),'arm_checkpoint=s;lq_checkpoint_journal_arm(s->memory);',
            'arm_checkpoint=s;if(!lq_live_memory_bound(in->cpu))lq_checkpoint_journal_arm(s->memory);').encode())
        file=folder/'live_memory.inc';file.write_bytes(('#define LQ_LIVE_PERSISTENT_TRACKING 1\n'+file.read_text()).encode())
    map_source=next(compiled_source(r) for r in native['commands'] if '-c' in r['command'] and compiled_source(r).name=='arm_map.c')
    memory_source=map_source.parent/'arm_checkpoint_memory.inc';assert sha(memory_source)==native['dependencyHashes'][str(memory_source)]
    memory=folder/memory_source.name;body=memory_source.read_text()
    body=body.replace('lq_tcg_arm_checkpoint_memory_free','live_journal_free_real').replace('void live_journal_free_real','static void live_journal_free_real')
    body=replace(body,'int lq_tcg_arm_checkpoint_memory_capture(','static int live_journal_capture_new(')
    memory.write_bytes(body.encode())
    definition=next(Path(file) for file in native['linkInputHashes'] if file.endswith('.def'));ordinal=max(map(int,re.findall(r'@(\d+)',definition.read_text())))+1
    extras=[dict(name='lq_test_live_block_api',ordinal=ordinal)]
    if a.ingress:extras.append(dict(name='lq_test_live_ingress_api',ordinal=ordinal+1))
    file=out/'checked-arm.def';file.write_bytes((definition.read_text()+''.join(' '+row['name']+' @'+str(row['ordinal'])+'\n' for row in extras)).encode());files[str(file)]=sha(file)
    substitutions=[]
    for name in ('arm_instance.c','arm_engine.c','arm_map.c',*(['cputlb.c'] if a.persistent_tracking else [])):
        original=next(compiled_source(r) for r in native['commands'] if '-c' in r['command'] and compiled_source(r).name==name);body=original.read_text()
        if name=='arm_instance.c':body+='\n#include "live_instance.inc"\n'
        elif name=='arm_map.c':body+='\n#include "live_memory.inc"\n'
        elif name=='cputlb.c':
            body=replace(body,'#include "checkpoint_journal.h"','#include "checkpoint_journal.h"\nbool lq_live_memory_bound(CPUState *);')
            body=replace(body,'    if (!cpu_physical_memory_is_clean(ram_addr)) {',
                '    if (!cpu_physical_memory_is_clean(ram_addr) && !lq_live_memory_bound(cpu)) {')
        else:
            body=replace(body,'static int dispatch(LqTcgArmInstance *in,void *opaque)',
                'bool lq_test_live_bound(LqTcgArmInstance *);\nbool lq_test_live_pending(LqTcgArmInstance *);\nvoid lq_test_live_release(LqTcgArmInstance *);\nstatic __thread bool live_api_entry;\nstatic int dispatch(LqTcgArmInstance *in,void *opaque)')
            body=replace(body,'    Call *c=opaque;','''    Call *c=opaque;
    if(!live_api_entry && lq_test_live_bound(in)){
        if(lq_test_live_pending(in))return -EBUSY;
        if(c->op==RUN || c->op==MAP || c->op==CHECKPOINT_BEGIN || c->op==CHECKPOINT_BEGIN_PREFIX ||
           c->op==CHECKPOINT_RESOLVE || c->op==CHECKPOINT_COMMIT_PREFIX || (c->op==DEBUG && c->on))return -EBUSY;
    }''')
            body=replace(body,'    case RELEASE:return lq_tcg_arm_instance_native_hold(in,false);',
                '    case RELEASE:lq_test_live_release(in);return lq_tcg_arm_instance_native_hold(in,false);')
            body+='\n#include "live_engine.inc"\n'
        if a.ingress and name in ('arm_instance.c','arm_map.c','arm_engine.c'):
            helper={'arm_instance.c':'live_ingress_instance.inc','arm_map.c':'live_ingress_memory.inc','arm_engine.c':'live_ingress_engine.inc'}[name]
            body+='\n#include "'+helper+'"\n'
        file=folder/name;file.write_bytes(body.encode());substitutions.append(dict(original=str(original),source=str(file)))
    for file in folder.iterdir():files[str(file)]=sha(file)
    variants=dict(fast=substitutions)
    controls=[
        ('skip-publish','live_memory.inc','#define LQ_LIVE_SKIP_PUBLISH 0','#define LQ_LIVE_SKIP_PUBLISH 1'),
        ('skip-prefix','live_prefix.inc','#define LQ_LIVE_SKIP_PREFIX_NVIC 0','#define LQ_LIVE_SKIP_PREFIX_NVIC 1'),
        ('skip-guard','arm_engine.c','if(lq_test_live_pending(in))return -EBUSY;','if(false && lq_test_live_pending(in))return -EBUSY;')]
    if a.ingress:controls=[
        ('skip-replay','live_ingress_engine.inc','#include "live_ingress.h"','#include "live_ingress.h"\n#define LQ_LIVE_INGRESS_SKIP_REPLAY 1'),
        ('skip-sync','live_ingress_memory.inc','int lq_live_ingress_revision(CPUState *,uint64_t,uint64_t *);','#define LQ_LIVE_INGRESS_SKIP_SYNC 1\nint lq_live_ingress_revision(CPUState *,uint64_t,uint64_t *);')]
    for name,helper,old,new in controls:
        clone=out/name;shutil.copytree(folder,clone);file=clone/helper;file.write_bytes(replace(file.read_text(),old,new).encode())
        for file in clone.iterdir():files[str(file)]=sha(file)
        variants[name]=[dict(original=row['original'],source=str(clone/Path(row['source']).name)) for row in substitutions]
    save(out/'plan.json',dict(files=files,variants=variants,linkDefinition=str(out/'checked-arm.def'),privateExtraExports=extras))
    save(out/'report.json',dict(passed=True,inputs={str(file.resolve()):sha(file) for file in (a.compact,Path(__file__),*[own/name for name in helpers])},files=files,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
