/* Real provider IO thread/fiber, with host-stack owner calls.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static void *runtime_foreign_request(void *opaque)
{
    return (void *)(uintptr_t)lq_tcg_arm_runtime_request_exit(opaque);
}
static int runtime_never_call(LqTcgArmInstance *in,void *opaque){return -EFAULT;}
static int runtime_return_error(LqTcgArmInstance *in,void *opaque){return -ERANGE;}
static void *runtime_foreign_close(void *opaque)
{
    LqTcgArmRuntime *r=opaque;
    int status=lq_tcg_arm_runtime_close(&r);CHECK(r==opaque);
    return (void *)(intptr_t)status;
}
static void *runtime_foreign_call(void *opaque)
{
    return (void *)(intptr_t)lq_tcg_arm_runtime_call(opaque,runtime_never_call,NULL);
}
static int runtime_exercise(LqTcgArmInstance *in,void *opaque)
{
    LqTcgArmRuntime *r=opaque;instance=in;core=lq_tcg_arm_instance_core(in);
    CPUState *cpu=lq_tcg_arm_core_cpu(core);CHECK(cpu && current_cpu==cpu && !bql_locked());
    CHECK(lq_tcg_arm_runtime_call(r,runtime_never_call,NULL)==-EBUSY);
    CHECK(lq_tcg_arm_instance_phase(in)==LQ_ARM_INSTANCE_READY && !lq_tcg_arm_instance_cycles(in));
    qatomic_set(&watched_free[0],(uintptr_t)cpu);qatomic_set(&watched_free[4],(uintptr_t)core);
    qatomic_set(&watched_free[18],(uintptr_t)in);
    flash_data=g_malloc0(4096);ram_data=g_malloc0(128*1024);
    stl_le_p(flash_data,0x2001f000);stl_le_p(flash_data+4,0x101);stl_le_p(flash_data+64,0x201);
    const uint8_t code[]={41,0x20,1,0x30,4,0x49,8,0x60,0x0a,0x68,0x30,0xbf,1,0x34,0xfe,0xe7};
    const uint8_t handler[]={1,0x35,0x70,0x47};
    memcpy(flash_data+0x100,code,sizeof(code));memcpy(flash_data+0x200,handler,sizeof(handler));stl_le_p(flash_data+0x118,0x40000000);
    CHECK(lq_tcg_arm_instance_map(in,0,4096,flash_data,5)==0);
    CHECK(lq_tcg_arm_instance_map(in,0x20000000,128*1024,ram_data,7)==0);
    CHECK(lq_tcg_arm_instance_map(in,0x40000000,4,NULL,3)==0);
    CHECK(lq_tcg_arm_instance_reset(in,LQ_RESET_POWER)==0);instance_origin=icount_cpu_time_ns(cpu);
    QemuThread request;qemu_thread_create(&request,"runtime-exit",runtime_foreign_request,r,QEMU_THREAD_JOINABLE);
    CHECK(qemu_thread_join(&request)==(void *)(uintptr_t)1);
    LqTcgArmRunResult result;
    CHECK(lq_tcg_arm_instance_run(in,0,slice_never,&result)==0 && result.result.stop==LQ_STOP_EXIT && !result.result.instructions);
    instance_run_to(6,LQ_STOP_SLEEP);
    bql_lock();write32(cpu,0xe000e100,1);CHECK(lq_tcg_arm_set_irq(cpu,0,true));CHECK(lq_tcg_arm_set_irq(cpu,0,false));bql_unlock();
    instance_stage=1;instance_run_to(3,LQ_STOP_BUDGET);ram_data[0]=0xa5;
    CHECK(lq_tcg_arm_instance_reset(in,LQ_RESET_POWER)==0 && ram_data[0]==0xa5);
    instance_stage=2;instance_run_to(6,LQ_STOP_SLEEP);
    CHECK(total_guest==15 && instance_reads==2 && instance_writes==2);
    CHECK(lq_tcg_arm_instance_reset(in,LQ_RESET_POWER)==0);
    instance_run_to(1,LQ_STOP_BUDGET);CHECK(!cpu->halted && total_guest==16);
    bql_lock();instance_pin=OBJECT(core);object_ref(instance_pin);bql_unlock();
    puts("ARM runtime bridge: descriptorCopied=1 ownerCalls=1 foreignExit=1 reentry=refused guest=16 mmio=4 irq=1 reset=1 awake=1");
    return 0;
}
static int run_runtime_bridge(void)
{
    bool was_fiber=IsThreadAFiber();
    __wrap_lq_tcg_host_region_ops=__real_lq_tcg_host_region_ops;
    __wrap_lq_tcg_host_region_ops.read_with_attrs=slice_mmio_read;
    __wrap_lq_tcg_host_region_ops.write_with_attrs=slice_mmio_write;
    LqCpuHost host={NULL,instance_read,instance_write};LqTcgArmRuntime *r=(void *)(uintptr_t)1;
    CHECK(lq_tcg_arm_runtime_new(chip_profile_legacy,sizeof(chip_profile_legacy),&host,&r)<0 && r==(void *)(uintptr_t)1);
    CHECK(lq_tcg_arm_runtime_new(chip_profile_image,sizeof(chip_profile_image),&host,&r)==0);
    CHECK(!lq_tcg_arm_runtime_request_exit(r));
    CHECK(lq_tcg_arm_runtime_close(&r)==0 && !r);
    uint8_t *image=g_memdup2(chip_profile_image,sizeof(chip_profile_image));
    CHECK(lq_tcg_arm_runtime_new(image,sizeof(chip_profile_image),&host,&r)==0);
    memset(image,0,sizeof(chip_profile_image));g_free(image);
    const char *fault=getenv("LASECSIMUL_LQEMU_RUNTIME_FAILURE");
    unsigned stage=fault?(unsigned)strtoul(fault,NULL,10):0;
    if(stage) {
        CHECK(stage<=11);empty_fault=stage;
        CHECK(lq_tcg_arm_runtime_start(r)==-EIO && !empty_fault && !bql_locked());
        CHECK(lq_tcg_arm_runtime_call(r,runtime_never_call,NULL)==-EBUSY);
        CHECK(!lq_tcg_arm_runtime_request_exit(r));
        void *code=(void *)tcg_qemu_tb_exec;CHECK(code);
        int status;int64_t deadline=g_get_monotonic_time()+5000000;
        do {
            status=lq_tcg_arm_runtime_close(&r);if(!status)break;
            CHECK(r && (status==-EAGAIN || status==-EBUSY));
            CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
        } while(true);
        CHECK(!r && !current_cpu && !first_cpu && !lq_tcg_runtime_live_graphs());
        CHECK(lq_tcg_runtime_closing() && qatomic_read(&callback_joins)==1);
        MEMORY_BASIC_INFORMATION info;
        CHECK(VirtualQuery(code,&info,sizeof(info))==sizeof(info) && info.State==MEM_FREE);
        CHECK(!instance_reads && !instance_writes && !total_guest);
        CHECK(lq_tcg_arm_runtime_close(&r)==0);
        CHECK(IsThreadAFiber()==was_fiber);
        printf("ARM runtime failure complete: checks=%u stage=%u handleCleared=1 graphs=0 cpu=0 joined=1 codeFreed=1 guest=0\n",checks,stage);
        return 0;
    }
    CHECK(lq_tcg_arm_runtime_start(r)==0 && !bql_locked());
    CHECK(lq_tcg_arm_runtime_start(r)==-EALREADY);
    QemuThread foreign;qemu_thread_create(&foreign,"runtime-foreign",runtime_foreign_call,r,QEMU_THREAD_JOINABLE);
    CHECK((intptr_t)qemu_thread_join(&foreign)==-EPERM);
    qemu_thread_create(&foreign,"runtime-close",runtime_foreign_close,r,QEMU_THREAD_JOINABLE);
    CHECK((intptr_t)qemu_thread_join(&foreign)==-EPERM);
    CHECK(lq_tcg_arm_runtime_call(r,runtime_exercise,r)==0);
    const char *operations=getenv("LASECSIMUL_LQEMU_RUNTIME_OPERATIONS");
    if(operations && !strcmp(operations,"1"))CHECK(lq_tcg_arm_runtime_call(r,runtime_operations,NULL)==0);
    CHECK(lq_tcg_arm_runtime_call(r,runtime_return_error,NULL)==-ERANGE);
    void *code=(void *)tcg_qemu_tb_exec;int status;int64_t deadline=g_get_monotonic_time()+5000000;
    do {
        status=lq_tcg_arm_runtime_close(&r);
        CHECK(r && (status==-EAGAIN || status==-EBUSY));
        if(status==-EBUSY)break;
        CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
    } while(true);
    CHECK(qatomic_read(&observed_free[0])==1 && !qatomic_read(&observed_free[4]) && !qatomic_read(&observed_free[18]));
    CHECK(!current_cpu && !first_cpu && lqemu_inproc_vcpu_exited());
    CHECK(!lq_tcg_arm_runtime_request_exit(r));
    bql_lock();object_unref(instance_pin);instance_pin=NULL;bql_unlock();
    do {
        status=lq_tcg_arm_runtime_close(&r);if(!status)break;
        CHECK(r && (status==-EAGAIN || status==-EBUSY));CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
    } while(true);
    CHECK(!r && qatomic_read(&observed_free[4])==1 && qatomic_read(&observed_free[18])==1);
    CHECK(!lq_tcg_runtime_live_graphs() && lq_tcg_runtime_closing() && qatomic_read(&callback_joins)==1);
    MEMORY_BASIC_INFORMATION info;CHECK(VirtualQuery(code,&info,sizeof(info))==sizeof(info) && info.State==MEM_FREE);
    CHECK(ram_data[0]==0xa5 && flash_data[0x100]==41);g_free(ram_data);g_free(flash_data);ram_data=flash_data=NULL;
    core=NULL;instance=NULL;CHECK(lq_tcg_arm_runtime_close(&r)==0);
    CHECK(IsThreadAFiber()==was_fiber);
    printf("ARM runtime bridge complete: checks=%u guest=%" PRIu64 " cpuFreed=1 graphFreed=1 instanceFreed=1 joined=1 codeFreed=1 buffers=2\n",checks,total_guest);
    return 0;
}
