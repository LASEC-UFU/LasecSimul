"""Build a fixed M4 CPU/common/DWT producer with the complete prior oracle.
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

DISPATCH='''    if(tag==1 && desc==&vmstate_cpu_common && desc->version_id==1 &&
       !desc->pre_save && !desc->post_save && tcg_enabled())return save_common_numbers(blob,opaque);
    if(tag==2 && arm_numbers_supported(desc,opaque))return save_arm_numbers(blob,desc,opaque);
    if(tag==5 && desc->version_id==1 && !desc->pre_save && !desc->post_save &&
       !desc->subsections && ((ARMv7MDwtState*)opaque)->cpuclk)return save_dwt_numbers(blob,opaque);
'''

CHECKER=r'''
static __thread bool numeric_reference_testing,numeric_synthetic_done;
static uint32_t numeric_random(uint32_t *seed){*seed=*seed*1664525u+1013904223u;return *seed;}
static uint64_t numeric_wide(uint32_t *seed){uint64_t hi=numeric_random(seed);return hi<<32|numeric_random(seed);}
static int numeric_compare(unsigned tag,const VMStateDescription *desc,void *object)
{
    GByteArray *a=g_byte_array_new(),*b=g_byte_array_new();
    int aa=save_section(a,tag,desc,object),bb=cpu_reference_section(b,tag,desc,object);
    bool equal=aa==bb && a->len==b->len && (!a->len || !memcmp(a->data,b->data,a->len));
    if(!equal){size_t i=0;while(i<MIN(a->len,b->len) && a->data[i]==b->data[i])++i;
        fprintf(stderr,"numeric section tag=%u status=%d/%d bytes=%u/%u first=%zu\n",tag,aa,bb,a->len,b->len,i);}
    g_byte_array_unref(a);g_byte_array_unref(b);return equal?0:-EPROTO;
}
static int numeric_pre_failure(void *opaque){return -EBUSY;}
static int numeric_post_failure(void *opaque){return -EBUSY;}
static bool numeric_synthetic(LqTcgArmRunner *runner)
{
    ARMCPU *live=ARM_CPU(runner->io->cpu),*cpu=g_memdup2(live,sizeof(*cpu));CPUARMState *e=&cpu->env;
    const VMStateDescription *arm=CPU_GET_CLASS(live)->sysemu_ops->legacy_vmsd;
    QEMUTimer physical=*cpu->gt_timer[GTIMER_PHYS],virtual_timer=*cpu->gt_timer[GTIMER_VIRT];
    cpu->gt_timer[GTIMER_PHYS]=&physical;cpu->gt_timer[GTIMER_VIRT]=&virtual_timer;
    e->pmsav7.drbar=g_new0(uint32_t,16);e->pmsav7.drsr=g_new0(uint32_t,16);e->pmsav7.dracr=g_new0(uint32_t,16);
    uint32_t seed=0x18b049a1u;bool equal=true;
    for(unsigned turn=0;turn<16 && equal;++turn){
#define RAND32(v) (v)=numeric_random(&seed)
#define RAND64(v) (v)=numeric_wide(&seed)
#define RANDOM32(a,n) do{for(unsigned j=0;j<(n);++j)RAND32((a)[j]);}while(0)
#define RANDOM64(a,n) do{for(unsigned j=0;j<(n);++j)RAND64((a)[j]);}while(0)
        RANDOM32(e->regs,16);RANDOM64(e->xregs,32);RAND64(e->pc);RAND32(e->spsr);
        RANDOM64(e->banked_spsr,8);RANDOM32(e->banked_r13,8);RANDOM32(e->banked_r14,8);
        RANDOM32(e->usr_regs,5);RANDOM32(e->fiq_regs,5);RANDOM64(e->elr_el,4);RANDOM64(e->sp_el,4);
        RAND64(e->exclusive_addr);RAND64(e->exclusive_val);RAND64(e->exclusive_high);
        RAND32(e->exception.syndrome);RAND32(e->exception.fsr);RAND64(e->exception.vaddress);
        RAND32(e->NF);RAND32(e->ZF);RAND32(e->CF);RAND32(e->VF);e->QF=turn&1;e->thumb=!(turn&1);e->condexec_bits=seed&255;
        for(unsigned i=0;i<32;++i){RAND64(e->vfp.zregs[i].d[0]);RAND64(e->vfp.zregs[i].d[1]);}
        RANDOM32(e->vfp.xregs,16);vfp_set_fpscr(e,numeric_random(&seed)&(FPSCR_FPCR_MASK|FPSCR_FPSR_MASK));
        RAND32(e->v7m.vecbase[M_REG_NS]);RAND32(e->v7m.basepri[M_REG_NS]);RAND32(e->v7m.control[M_REG_NS]);
        RAND32(e->v7m.ccr[M_REG_NS]);RAND32(e->v7m.cfsr[M_REG_NS]);RAND32(e->v7m.hfsr);RAND32(e->v7m.dfsr);
        RAND32(e->v7m.mmfar[M_REG_NS]);RAND32(e->v7m.bfar);RAND32(e->v7m.mpu_ctrl[M_REG_NS]);RAND32(e->v7m.exception);
        RAND32(e->v7m.faultmask[M_REG_NS]);RAND32(e->v7m.primask[M_REG_NS]);
        e->v7m.csselr[0]=numeric_random(&seed)&R_V7M_CSSELR_INDEX_MASK;e->v7m.csselr[1]=numeric_random(&seed)&R_V7M_CSSELR_INDEX_MASK;
        RAND32(e->v7m.scr[M_REG_NS]);RAND32(e->v7m.other_sp);RANDOM32(e->v7m.fpcar,2);RANDOM32(e->v7m.fpccr,2);
        RANDOM32(e->v7m.fpdscr,2);RANDOM32(e->v7m.cpacr,2);RAND32(e->v7m.nsacr);RAND32(e->irq_line_state);
        cpu->pmsav7_dregion=turn&1?8:16;e->pmsav7.rnr[M_REG_NS]=turn%cpu->pmsav7_dregion;
        RANDOM32(e->pmsav7.drbar,16);RANDOM32(e->pmsav7.drsr,16);RANDOM32(e->pmsav7.dracr,16);
        e->event_register=turn&1;cpu->power_state=turn&1?PSCI_ON:PSCI_OFF;
        physical.expire_time=turn%3==0?-1:(int64_t)numeric_random(&seed);
        virtual_timer.expire_time=turn%3==1?-1:(int64_t)numeric_random(&seed);
        CPUState *common=CPU(cpu);common->halted=turn&1;RAND32(common->interrupt_request);
        common->exception_index=turn%4==0?-1:turn%4==1?EXCP_INTERRUPT:turn%4==2?EXCP_DATA_ABORT:INT32_MIN;
        common->crash_occurred=turn&1;
        if(!arm_numbers_supported(arm,cpu) || numeric_compare(1,&vmstate_cpu_common,common) || numeric_compare(2,arm,cpu)){
            fprintf(stderr,"numeric synthetic CPU turn=%u supported=%u model=%s v=%u features=%llx cpregs=%d regions=%u rnr=%u serror=%u timers=%u/%u/%u fp-extra=%x/%x csselr=%x/%x power=%u\n",
                turn,arm_numbers_supported(arm,cpu),object_get_typename(OBJECT(cpu)),arm->version_id,(unsigned long long)e->features,
                cpu->cpreg_array_len,cpu->pmsav7_dregion,e->pmsav7.rnr[M_REG_NS],e->serror.pending,
                !!cpu->gt_timer[0],!!cpu->gt_timer[1],!!cpu->wfxt_timer,
                vfp_get_fpcr(e)&~FPSCR_FPCR_MASK,vfp_get_fpsr(e)&~FPSCR_FPSR_MASK,e->v7m.csselr[0],e->v7m.csselr[1],cpu->power_state);equal=false;}
        ARMv7MDwtState dwt=*(&ARMV7M(OBJECT(live->env.nvic)->parent)->dwt);Clock clock=*dwt.cpuclk;dwt.cpuclk=&clock;
        RAND64(clock.period);clock.multiplier=turn%3==0?1:numeric_random(&seed);clock.divider=turn%3==0?1:numeric_random(&seed);
        RAND32(dwt.ctrl);RAND32(dwt.demcr);RAND32(dwt.count);RAND64(dwt.since_ns);
        if(numeric_compare(5,DEVICE_GET_CLASS(&dwt)->vmsd,&dwt))equal=false;
#undef RANDOM64
#undef RANDOM32
#undef RAND64
#undef RAND32
    }
    e->serror.pending=1;
    if(arm_numbers_supported(arm,cpu) || numeric_compare(2,arm,cpu))equal=false;
    e->serror.pending=0;
    VMStateDescription failure=*arm;failure.pre_save=numeric_pre_failure;
    if(numeric_compare(2,&failure,cpu))equal=false;
    failure=*arm;failure.post_save=numeric_post_failure;
    if(numeric_compare(2,&failure,cpu))equal=false;
    GByteArray *blob=g_byte_array_new();SnapshotNumbers w;w.used=sizeof(w.bytes);w.error=0;
    snapshot_number(&w,1,1);if(snapshot_numbers_finish(blob,&w,2,22)!=-EOVERFLOW || blob->len)equal=false;
    w.used=sizeof(w.bytes)-1;w.error=0;snapshot_subsection(&w,"bound",1);
    if(snapshot_numbers_finish(blob,&w,2,22)!=-EOVERFLOW || blob->len)equal=false;
    g_byte_array_unref(blob);g_free(e->pmsav7.drbar);g_free(e->pmsav7.drsr);g_free(e->pmsav7.dracr);g_free(cpu);return equal;
}
static int numeric_reference_check(LqTcgArmRunner *runner,const uint8_t *data,size_t size)
{
    if(numeric_reference_testing)return 0;
    numeric_reference_testing=true;
    uint8_t *reference=NULL;size_t length=0;int status=cpu_reference_capture(runner,&reference,&length);
    bool equal=!status && length==size && !memcmp(reference,data,size);
    if(!equal){size_t i=0;while(i<MIN(length,size) && reference && reference[i]==data[i])++i;
        fprintf(stderr,"numeric full status=%d bytes=%zu/%zu first=%zu\n",status,size,length,i);}
    g_free(reference);
    if(equal && !numeric_synthetic_done){
        equal=numeric_synthetic(runner);numeric_synthetic_done=true;
        uint8_t *after=NULL;size_t after_size=0;int after_status=cpu_reference_capture(runner,&after,&after_size);
        equal=equal && !after_status && after_size==size && !memcmp(after,data,size);g_free(after);
        if(equal)fprintf(stderr,"cpuNumericSynthetic=16\n");
    }
    numeric_reference_testing=false;
    if(!equal){fprintf(stderr,"CPU numeric reference mismatch\n");return -EPROTO;}return 0;
}
'''


def candidate(previous,numeric):
    current=once(previous,'static int save_section(',numeric+'\nstatic int save_section(')
    return once(current,'    QIOChannelBuffer *channel = qio_channel_buffer_new(4096);',DISPATCH+'    QIOChannelBuffer *channel = qio_channel_buffer_new(4096);')


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','before','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    trusted={Path(f).resolve():h for group in ('sourceHashes','dependencyHashes','externalHashes') for f,h in native[group].items()}
    original=next(f for f in trusted if f.name=='arm_snapshot.c');before=a.before.resolve();assert sha(before)==trusted[original]
    numeric=ROOT/'engine/cpu/tcg/arm_snapshot_numeric.inc'
    inputs={str(f.resolve()):sha(f) for f in (a.native,before,numeric,Path(__file__),Path(__file__).with_name('build_single_capture.py'))}
    generated={};artifacts={};commands=[];closures={};providers={};metadata={}
    def write(file,body):file.write_bytes(body.encode('utf-8'));generated[str(file)]=sha(file)
    def run(name,cmd,cwd=out):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,r.returncode,log)
        return log.read_text(encoding='utf-8',errors='replace')
    previous=before.read_text(encoding='utf-8');current=candidate(previous,numeric.read_text(encoding='utf-8'))
    reference=previous[previous.index('int lq_tcg_arm_snapshot_capture('):previous.index('\nint lq_tcg_arm_save(')]
    reference=once(reference,'int lq_tcg_arm_snapshot_capture(','static int cpu_reference_capture(').replace('save_section(blob,','cpu_reference_section(blob,')
    section=previous[previous.index('static int save_section('):previous.index('\nint lq_tcg_arm_snapshot_context(')]
    section=once(section,'static int save_section(','static int cpu_reference_section(')
    anchor='        const size_t length = blob->len;'
    diagnostic=once(current,anchor,anchor+'\n        status=numeric_reference_check(runner,blob->data,length);\n        if(status){g_byte_array_unref(blob);return status;}')
    diagnostic=once(diagnostic,'int lq_tcg_arm_snapshot_capture(',section+'\n'+reference+'\n'+CHECKER+'\nint lq_tcg_arm_snapshot_capture(')
    corrupt=once(diagnostic,'        status=numeric_reference_check(runner,blob->data,length);',
        '        if(!numeric_reference_testing)blob->data[length-1]^=1;\n        status=numeric_reference_check(runner,blob->data,length);')
    row=next(r for r in native['commands'] if '-c' in r['command'] and Path(r['command'][r['command'].index('-c')+1]).name=='arm_snapshot.c')
    for variant,body in (('fast',current),('diagnostic',diagnostic),('corrupt',corrupt)):
        folder=out/variant;folder.mkdir();file=folder/'arm_snapshot.c';write(file,body)
        scan=list(row['dependencies']);index=next(i for i,v in enumerate(scan) if Path(v).name=='arm_snapshot.c');scan[index]=str(file);scan[1:1]=['-I'+str(original.parent)]
        files=dependencies(run(variant+'-dependencies',scan,row['cwd']).encode(),Path(row['cwd']))
        allowed={**trusted,**{Path(f).resolve():h for f,h in generated.items()}}
        for f in files:assert f in allowed and sha(f)==allowed[f],f
        closure=folder/'closure.json';save(closure,{str(f):sha(f) for f in files});closures[str(closure)]=sha(closure)
        cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(file);cmd[1:1]=['-I'+str(original.parent)];obj=folder/'snapshot.obj'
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
    assert b'CPU numeric reference mismatch' not in Path(providers['fast']).read_bytes()
    for group in (inputs,generated,artifacts,closures):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,commands=commands,
        providers=providers,metadata=metadata,nativeReport=str(a.native.resolve()),nativeUnitsRebuiltPerProvider=1,nativeUnitsReusedPerProvider=721,
        fastHasNoDiagnosticCheck=True,diagnosticByteComparison=True,syntheticCpuStatesPerSavingProcess=16,productionProviderPromoted=False))
    print(json.dumps(dict(passed=True,nativeUnitsRebuiltPerProvider=1,exports=205)))


if __name__=='__main__':main()
