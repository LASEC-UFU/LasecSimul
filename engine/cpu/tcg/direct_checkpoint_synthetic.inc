/* Private-copy CPU capture oracle, compiled only in the diagnostic provider.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static uint32_t direct_random(uint32_t *seed)
{*seed=*seed*1664525u+1013904223u;return *seed;}
static uint64_t direct_random64(uint32_t *seed)
{uint64_t hi=direct_random(seed);return (hi<<32)|direct_random(seed);}

static int direct_cpu_reference(LqTcgArmRunner *runner,ARMv7MState *system,LqTcgArmCpuSnapshot *out)
{
    ARMCPU *cpu=system->cpu;CPUState *common=CPU(cpu);
    GByteArray *a=g_byte_array_new(),*b=g_byte_array_new();
    const VMStateDescription *desc=CPU_GET_CLASS(common)->sysemu_ops->legacy_vmsd;
    int status=save_section(a,1,&vmstate_cpu_common,common);
    if(!status)status=save_section(b,2,desc,cpu);
    if(!status){
        LqTcgArmSnapshotView view={.cycles=runner->io->cycles,.saved_ns=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
            .halt_reason=cpu->env.halt_reason,.event_register=cpu->env.event_register,.crash_occurred=common->crash_occurred};
        view.sections[0]=(LqTcgArmSnapshotSection){.data=a->data+16,.size=a->len-16,.version=1,.tag=1};
        view.sections[1]=(LqTcgArmSnapshotSection){.data=b->data+16,.size=b->len-16,.version=22,.tag=2};
        status=lq_tcg_arm_snapshot_cpu_view(system,&view,out);
    }
    g_byte_array_unref(a);g_byte_array_unref(b);return status;
}

static bool direct_synthetic_cpu(LqTcgArmRunner *runner)
{
    ARMv7MState *live;if(lq_tcg_arm_snapshot_context(runner,&live))return false;
    ARMv7MState *system=g_memdup2(live,sizeof(*system));ARMCPU *cpu=g_memdup2(live->cpu,sizeof(*cpu));system->cpu=cpu;
    CPUARMState *e=&cpu->env;CPUState *common=CPU(cpu);
    QEMUTimer physical=*cpu->gt_timer[GTIMER_PHYS],virtual_timer=*cpu->gt_timer[GTIMER_VIRT];
    cpu->gt_timer[GTIMER_PHYS]=&physical;cpu->gt_timer[GTIMER_VIRT]=&virtual_timer;
    e->pmsav7.drbar=g_new0(uint32_t,16);e->pmsav7.drsr=g_new0(uint32_t,16);e->pmsav7.dracr=g_new0(uint32_t,16);
    uint32_t seed=0x53ac09e1;bool equal=true;
    uint8_t *before=NULL,*after=NULL;size_t before_size=0,after_size=0;
    if(lq_tcg_arm_snapshot_capture(runner,&before,&before_size))equal=false;
    for(unsigned turn=0;turn<32 && equal;++turn){
        for(unsigned i=0;i<16;++i)e->regs[i]=direct_random(&seed);
        e->regs[13]&=~3u;e->regs[15]&=~1u;
        e->NF=direct_random(&seed)&0x80000000u;e->ZF=turn&1;e->CF=(turn>>1)&1;
        e->VF=direct_random(&seed)&0x80000000u;e->QF=(turn>>2)&1;e->GE=direct_random(&seed)&15;
        e->thumb=turn&1;e->condexec_bits=direct_random(&seed)&255;
        e->exclusive_addr=turn&1?UINT64_MAX:direct_random(&seed);
        e->exclusive_val=direct_random64(&seed);e->exclusive_high=direct_random64(&seed);
        e->exception.syndrome=direct_random(&seed);e->exception.fsr=direct_random(&seed);e->exception.vaddress=direct_random64(&seed);
        e->v7m.vecbase[M_REG_NS]=direct_random(&seed)&~0x7fu;
        e->v7m.basepri[M_REG_NS]=direct_random(&seed)&255;e->v7m.control[M_REG_NS]=direct_random(&seed)&7;
        e->v7m.ccr[M_REG_NS]=direct_random(&seed);e->v7m.cfsr[M_REG_NS]=direct_random(&seed);
        e->v7m.hfsr=direct_random(&seed);e->v7m.dfsr=direct_random(&seed);
        e->v7m.mmfar[M_REG_NS]=direct_random(&seed);e->v7m.bfar=direct_random(&seed);
        e->v7m.mpu_ctrl[M_REG_NS]=direct_random(&seed)&7;e->v7m.exception=turn%2?44:0;
        e->v7m.faultmask[M_REG_NS]=turn&1;e->v7m.primask[M_REG_NS]=(turn>>1)&1;
        e->v7m.csselr[0]=direct_random(&seed)&R_V7M_CSSELR_INDEX_MASK;e->v7m.csselr[1]=direct_random(&seed)&R_V7M_CSSELR_INDEX_MASK;
        e->v7m.scr[M_REG_NS]=direct_random(&seed)&0x16;e->v7m.other_sp=direct_random(&seed)&~3u;
        for(unsigned i=0;i<32;++i)for(unsigned j=0;j<2;++j)e->vfp.zregs[i].d[j]=direct_random64(&seed);
        for(unsigned i=0;i<16;++i)e->vfp.xregs[i]=direct_random(&seed);
        vfp_set_fpscr(e,direct_random(&seed)&(FPSR_NZCVQC_MASK|FPSR_CEXC_MASK|FPCR_AHP|FPCR_DN|FPCR_FZ|FPCR_RMODE_MASK));
        for(unsigned i=0;i<2;++i){
            e->v7m.fpcar[i]=direct_random(&seed)&~7u;e->v7m.fpccr[i]=direct_random(&seed);
            e->v7m.fpdscr[i]=direct_random(&seed);e->v7m.cpacr[i]=direct_random(&seed);
        }
        e->v7m.nsacr=direct_random(&seed);cpu->pmsav7_dregion=turn&1?8:16;
        e->pmsav7.rnr[M_REG_NS]=turn%cpu->pmsav7_dregion;
        for(unsigned i=0;i<16;++i){
            e->pmsav7.drbar[i]=direct_random(&seed)&~31u;e->pmsav7.drsr[i]=direct_random(&seed)&0xff3f;
            e->pmsav7.dracr[i]=direct_random(&seed)&0x173f;
        }
        common->halted=turn%3!=0;cpu->power_state=turn%3==1?PSCI_OFF:PSCI_ON;
        e->halt_reason=cpu->power_state==PSCI_OFF?HALT_PSCI:common->halted?HALT_WFE:NOT_HALTED;
        common->interrupt_request=turn&1?CPU_INTERRUPT_HARD:CPU_INTERRUPT_EXITTB;
        e->irq_line_state=common->interrupt_request&CPU_INTERRUPT_HARD;
        common->exception_index=turn%3==0?-1:turn%3==1?EXCP_INTERRUPT:EXCP_DATA_ABORT;
        common->crash_occurred=turn&1;e->event_register=turn&1;
        LqTcgArmSnapshotState a={0},b={0};
        int aa=direct_cpu_fields(runner,system,&a.cpu),bb=direct_cpu_reference(runner,system,&b.cpu);
        if(aa || bb || !direct_capture_equal(&a,&b)){
            fprintf(stderr,"directSyntheticCpuFailure turn=%u status=%d/%d\n",turn,aa,bb);equal=false;
        }
    }
    ARMCPU *valid=g_memdup2(cpu,sizeof(*valid));uint32_t mpu[3][16];
    memcpy(mpu[0],e->pmsav7.drbar,sizeof(mpu[0]));memcpy(mpu[1],e->pmsav7.drsr,sizeof(mpu[1]));memcpy(mpu[2],e->pmsav7.dracr,sizeof(mpu[2]));
    for(unsigned fault=0;fault<16 && equal;++fault){
        memcpy(cpu,valid,sizeof(*cpu));memcpy(e->pmsav7.drbar,mpu[0],sizeof(mpu[0]));
        memcpy(e->pmsav7.drsr,mpu[1],sizeof(mpu[1]));memcpy(e->pmsav7.dracr,mpu[2],sizeof(mpu[2]));
        switch(fault){
        case 0:e->regs[15]|=1;break;
        case 1:e->regs[13]|=1;break;
        case 2:e->xregs[0]=1;break;
        case 3:e->pc=1;break;
        case 4:e->banked_r13[0]=1;break;
        case 5:e->exclusive_addr=UINT64_C(0x100000000);break;
        case 6:e->v7m.vecbase[M_REG_NS]|=1;break;
        case 7:e->v7m.control[M_REG_NS]|=0x80;break;
        case 8:e->v7m.exception=1;break;
        case 9:e->v7m.primask[M_REG_NS]=2;break;
        case 10:e->v7m.faultmask[M_REG_NS]=2;break;
        case 11:e->pmsav7.drbar[0]|=1;break;
        case 12:e->pmsav7.drsr[0]|=0x10000;break;
        case 13:e->pmsav7.dracr[0]|=0x80000000;break;
        case 14:common->exception_index=INT32_MIN;break;
        case 15:common->halted=-1;break;
        }
        LqTcgArmCpuSnapshot a={0},b={0};
        int aa=direct_cpu_fields(runner,system,&a),bb=direct_cpu_reference(runner,system,&b);
        if(!aa || !bb){fprintf(stderr,"directSyntheticRefusalFailure fault=%u status=%d/%d\n",fault,aa,bb);equal=false;}
    }
    if(lq_tcg_arm_snapshot_capture(runner,&after,&after_size) || before_size!=after_size || memcmp(before,after,before_size))equal=false;
    g_free(before);g_free(after);g_free(valid);g_free(e->pmsav7.drbar);g_free(e->pmsav7.drsr);g_free(e->pmsav7.dracr);g_free(cpu);g_free(system);
    if(equal)fprintf(stderr,"directCheckpointSynthetic=32-positive,16-refusals,live-blob-unchanged\n");
    return equal;
}
