/* Pure restore on private native copies. Never flushes TLB or publishes IRQ.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static bool compact_frame_synthetic(ARMCPU *live)
{
    ARMCPU *cpu=g_try_new(ARMCPU,1);CompactFrame *frame=g_try_new0(CompactFrame,1);
    if(!cpu || !frame){g_free(cpu);g_free(frame);return false;}
    CPUARMState original;memcpy(&original,&live->env,sizeof(original));uint32_t live_mpu[3][16];
    const size_t live_bytes=live->pmsav7_dregion*sizeof(uint32_t);
    memcpy(live_mpu[0],live->env.pmsav7.drbar,live_bytes);memcpy(live_mpu[1],live->env.pmsav7.drsr,live_bytes);memcpy(live_mpu[2],live->env.pmsav7.dracr,live_bytes);
    uint32_t storage[3][18];bool equal=true;
    for(unsigned turn=0;turn<32 && equal;++turn){
        memcpy(cpu,live,sizeof(*cpu));cpu->pmsav7_dregion=turn&1?8:16;frame->mpu_regions=cpu->pmsav7_dregion;
        cpu->env.pmsav7.drbar=storage[0]+1;cpu->env.pmsav7.drsr=storage[1]+1;cpu->env.pmsav7.dracr=storage[2]+1;
        memcpy(&frame->origin.cpu,&cpu->env,sizeof(cpu->env));
        for(unsigned i=0;i<16;++i){frame->origin.cpu.regs[i]=0x78210000u+turn*31+i;
            frame->mpu[0][i]=turn*0x1000u+i*32;frame->mpu[1][i]=0x1fu+i;frame->mpu[2][i]=0x300u+i;}
        for(unsigned i=0;i<32;++i)for(unsigned j=0;j<2;++j)frame->origin.cpu.vfp.zregs[i].d[j]=UINT64_C(0x1234567800000000)+(turn<<12)+(i<<2)+j;
        frame->cpu.halted=turn&1;frame->cpu.exception_index=turn&1?EXCP_INTERRUPT:-1;
        frame->cpu.interrupt_request=turn&1?CPU_INTERRUPT_HARD:0;frame->cpu.crash_occurred=turn&1;frame->power_state=turn&1?PSCI_OFF:PSCI_ON;
        for(unsigned i=0;i<3;++i)for(unsigned j=0;j<18;++j)storage[i][j]=0xa5a5a5a5;
        memset(&cpu->env,0x5a,sizeof(cpu->env));compact_frame_cpu_store(cpu,frame);
        if(memcmp(&cpu->env,&frame->origin.cpu,sizeof(cpu->env)) || CPU(cpu)->halted!=frame->cpu.halted ||
           CPU(cpu)->exception_index!=frame->cpu.exception_index || CPU(cpu)->interrupt_request!=frame->cpu.interrupt_request ||
           CPU(cpu)->crash_occurred!=frame->cpu.crash_occurred || cpu->power_state!=frame->power_state){
            fprintf(stderr,"Compact frame synthetic CPU restore differs\n");equal=false;break;
        }
        for(unsigned i=0;i<3;++i){
            if(storage[i][0]!=0xa5a5a5a5 || storage[i][17]!=0xa5a5a5a5 ||
               memcmp(storage[i]+1,frame->mpu[i],frame->mpu_regions*sizeof(uint32_t))){
                fprintf(stderr,"Compact frame synthetic deep MPU restore differs\n");equal=false;break;
            }
            for(unsigned j=frame->mpu_regions+1;j<17;++j)if(storage[i][j]!=0xa5a5a5a5)equal=false;
        }
    }
    if(memcmp(&live->env,&original,sizeof(original)) || memcmp(live_mpu[0],live->env.pmsav7.drbar,live_bytes) ||
       memcmp(live_mpu[1],live->env.pmsav7.drsr,live_bytes) || memcmp(live_mpu[2],live->env.pmsav7.dracr,live_bytes))equal=false;
    g_free(cpu);g_free(frame);
    if(equal)fprintf(stderr,"compactFrameSynthetic=32-opaque-cpu-and-mpu,live-unchanged\n");
    return equal;
}
