/* Core cold-loader plan consumed by real native Xtensa execution.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xtensa_core_chip.h"
static bool firmware_mode,firmware_done;
static uint32_t firmware_entry,firmware_after,firmware_signature,firmware_zero;
static uint64_t firmware_cycles;
static MemoryRegion firmware_data;
static uint32_t firmware_word(FILE *file)
{
    uint8_t b[4];CHECK(fread(b,1,4,file)==4);
    return b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;
}
static uint32_t firmware_expected(const char *name)
{const char *value=getenv(name);CHECK(value);return strtoul(value,NULL,0);}
static uint32_t firmware_read(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{CHECK(false);return 0;}
static void firmware_write(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{CHECK(false);}
static void firmware_setup(void)
{
    firmware_mode=true;
    FILE *file=fopen(getenv("LQEMU_XTENSA_PLAN"),"rb");CHECK(file);
    char magic[8];CHECK(fread(magic,1,8,file)==8 && !memcmp(magic,"LQXP1\0\0\0",8));
    firmware_entry=firmware_word(file);CHECK(firmware_word(file)==2);
    const bool s3=!strcmp(getenv("LQEMU_XTENSA_MODEL"),"esp32s3");
    CHECK(firmware_word(file)==(s3?2:1));
    firmware_after=firmware_expected("LQEMU_XTENSA_AFTER_WAITI");
    firmware_signature=firmware_expected("LQEMU_XTENSA_SIGNATURE");
    firmware_zero=firmware_expected("LQEMU_XTENSA_ZERO");
    CHECK(firmware_entry==firmware_expected("LQEMU_XTENSA_ENTRY"));
    uint32_t data_base=s3?0x3fc88000:0x3ffb0000;
    unsigned code_count=0,data_count=0;
    for(unsigned i=0;i<2;++i) {
        uint32_t address=firmware_word(file),size=firmware_word(file),access=firmware_word(file);
        CHECK(size==4096);
        uint8_t bytes[4096];CHECK(fread(bytes,1,size,file)==size);
        if(address==base && access==5)++code_count;
        else {
            CHECK(address==data_base && access==3 && !data_count);
            memory_region_init_ram(&firmware_data,OBJECT(current_machine),"firmware-data",4096,&error_abort);
            memory_region_add_subregion(selected->memory,data_base,&firmware_data);++data_count;
        }
        CHECK(address_space_write(selected->as,address,MEMTXATTRS_UNSPECIFIED,bytes,size)==MEMTX_OK);
    }
    CHECK(code_count==1 && data_count==1 && fgetc(file)==EOF);fclose(file);
    CHECK(firmware_entry>=base && firmware_entry<base+4096);
    CPUState *cpu;
    CPU_FOREACH(cpu) {
        xtensa_runstall(&XTENSA_CPU(cpu)->env,cpu!=selected);
        if(cpu==selected) {
            CHECK(XTENSA_CPU(cpu)->env.sregs[PS]==0x1f); /* firmware, not C, initializes PS */
            cpu->halted=false;
            uint8_t pc[4]={firmware_entry,firmware_entry>>8,firmware_entry>>16,firmware_entry>>24};
            CHECK(CPU_GET_CLASS(cpu)->gdb_write_register(cpu,pc,0)==4);
            CHECK(XTENSA_CPU(cpu)->env.pc==firmware_entry);
            if(s3){CHECK(XTENSA_CPU(cpu)->env.ext);((CPUXtensaEsp32s3State *)XTENSA_CPU(cpu)->env.ext)->ACCX=0x123456789;}
        }
    }
}
static int firmware_execute(CPUState *cpu)
{
    if(firmware_done)return EXCP_INTERRUPT;
    if(cpu!=selected){CHECK(cpu->halted && XTENSA_CPU(cpu)->env.runstall);return __real_tcg_cpu_exec(cpu);}
    CHECK(++calls<1000);
    if(!initialized) {
        LqCpuHost host={.mmio_read=firmware_read,.mmio_write=firmware_write};
        bql_lock();CHECK(lq_tcg_host_io_init(&io,cpu,&host));CHECK(lq_tcg_xtensa_runner_init(&runner,&io)==0);bql_unlock();
        initialized=true;
    }
    LqTcgXtensaRunResult result;
    CHECK(lq_tcg_xtensa_run_prepared(&runner,64,__real_tcg_cpu_exec,&result)==0 && result.has_stop);
    CHECK(result.result.instructions==result.result.cycles);firmware_cycles+=result.result.cycles;
    if(result.result.stop==LQ_STOP_SLEEP) {
        CHECK(result.result.pc==firmware_after && XTENSA_CPU(cpu)->env.regs[5]==0);
        bql_lock();uint32_t signature=0,zero=0;
        CHECK(address_space_read(cpu->as,firmware_signature,MEMTXATTRS_UNSPECIFIED,&signature,4)==MEMTX_OK);
        CHECK(address_space_read(cpu->as,firmware_zero,MEMTXATTRS_UNSPECIFIED,&zero,4)==MEMTX_OK);
        CHECK(signature==0x11223345 && zero==42);
        bool s3=!strcmp(getenv("LQEMU_XTENSA_MODEL"),"esp32s3");
        if(s3)CHECK(!((CPUXtensaEsp32s3State *)XTENSA_CPU(cpu)->env.ext)->ACCX);
        CHECK(firmware_cycles==(s3?16:15));
        CHECK(lq_tcg_exit_gate_close(&runner.exit_gate));CHECK(lq_tcg_exit_gate_detach(&runner.exit_gate));
        bql_unlock();firmware_done=true;
        printf("XTENSA FIRMWARE entry=%u pc=%u signature=%u bss=%u cycles=%" PRIu64 "\n",
            firmware_entry,result.result.pc,signature,zero,firmware_cycles);fflush(stdout);
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    }
    return result.native.exception;
}
