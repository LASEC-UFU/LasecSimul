/* Native CPU snapshot producer with real Thumb/WFI/lockup states.
 * Trusted internal VMState decoding below is a diagnostic, not public load.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "hw/arm/armv7m.h"
#include "hw/irq.h"
#include "hw/core/sysemu-cpu-ops.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "qemu/thread.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "migration/vmstate.h"
#include "migration/qemu-file.h"
#include "io/channel-buffer.h"
#include "arm_snapshot.h"
#include "arm_reset.h"
#include "arm_snapshot_controllers.h"
#include "arm_snapshot_cpu.h"
#include "arm_snapshot_state.h"

#define BASE 0x20001000u
#define DATA 0x20002000u
#define SP 0x2001f000u
static LqTcgHostIo bridge;
static LqTcgArmRunner runner;
static unsigned checks, phase, calls, saved, control;
static uint64_t delivered, raw_start;
static bool initialized, ready, done;
static unsigned envelope_cases, native_saves, native_loads, trusted_roundtrips;
static uint8_t *past_snapshot;
static size_t past_length;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"TCG snapshot check %d: %s\n",__LINE__,#x); abort(); } ++checks; } while (0)
int __real_tcg_cpu_exec(CPUState *cpu);
int __wrap_tcg_cpu_exec(CPUState *cpu);
int __real_lq_tcg_arm_save(LqTcgArmRunner *,void *,size_t,size_t *);
int __wrap_lq_tcg_arm_save(LqTcgArmRunner *,void *,size_t,size_t *);
int __real_vmstate_save_state(QEMUFile *,const VMStateDescription *,void *,JSONWriter *);
int __wrap_vmstate_save_state(QEMUFile *,const VMStateDescription *,void *,JSONWriter *);
int __real_vmstate_load_state(QEMUFile *,const VMStateDescription *,void *,int);
int __wrap_vmstate_load_state(QEMUFile *,const VMStateDescription *,void *,int);
int __real_lq_tcg_arm_snapshot_envelope(LqTcgArmRunner *,const void *,size_t,LqTcgArmSnapshotView *);
int __wrap_lq_tcg_arm_snapshot_envelope(LqTcgArmRunner *,const void *,size_t,LqTcgArmSnapshotView *);
int __wrap_lq_tcg_arm_save(LqTcgArmRunner *r,void *buf,size_t size,size_t *needed)
{
    int status=__real_lq_tcg_arm_save(r,buf,size,needed);
    if (control==1 && !status && buf) stq_be_p((uint8_t *)buf+32,ldq_be_p((uint8_t *)buf+32)+1);
    if (control==3 && status==-ENOSPC && buf && size) *(uint8_t *)buf=0;
    if (control==15 && !status && buf) {
        uint8_t *wire=(uint8_t *)buf+160;
        if (ldl_be_p(wire)==LQ_TCG_CLOCK_LEGACY) memcpy(wire+24,wire+32,8);
        else memcpy(wire+48,wire+80,32);
    }
    return status;
}
int __wrap_vmstate_save_state(QEMUFile *f,const VMStateDescription *desc,void *o,JSONWriter *j)
{
    ++native_saves;
    if (control==2 && !strcmp(desc->name,"armv7m_nvic")) return 0;
    return __real_vmstate_save_state(f,desc,o,j);
}
int __wrap_vmstate_load_state(QEMUFile *f,const VMStateDescription *desc,void *o,int version)
{
    ++native_loads; return __real_vmstate_load_state(f,desc,o,version);
}
int __wrap_lq_tcg_arm_snapshot_envelope(LqTcgArmRunner *r,const void *buf,size_t size,LqTcgArmSnapshotView *out)
{
    int status=__real_lq_tcg_arm_snapshot_envelope(r,buf,size,out);
    if (control==16 && status==-EPROTONOSUPPORT && buf &&
        size>=LQ_TCG_ARM_SNAPSHOT_HEADER && ldl_be_p((const uint8_t *)buf+160)==99) return 0;
    if (buf && size>=LQ_TCG_ARM_SNAPSHOT_HEADER && size<=UINT32_MAX && ((const uint8_t *)buf)[0]!='L') {
        if (control==4) return 0;
        if (control==6 && status && out) memset(out,0,sizeof(*out));
    }
    if (control==5 && status==-EXDEV && buf && size>=LQ_TCG_ARM_SNAPSHOT_HEADER && ((const uint8_t *)buf)[64]!=((const uint8_t *)past_snapshot)[64]) return 0;
    return status;
}
static uint32_t read_host(void *o,uint32_t a,unsigned s,uint64_t c,LqMmioResult *r){CHECK(false);return 0;}
static void write_host(void *o,uint32_t a,uint32_t v,unsigned s,uint64_t c,LqMmioResult *r){CHECK(false);}
static void *foreign_snapshot(void *opaque)
{
    size_t needed=12345; uint8_t buf[8]; memset(buf,0xa5,sizeof(buf));
    CHECK(lq_tcg_arm_save(&runner,buf,sizeof(buf),&needed)==-EINVAL && needed==12345);
    for (unsigned i=0;i<sizeof(buf);++i) CHECK(buf[i]==0xa5);
    return NULL;
}
static ARMv7MState *system_of(CPUState *cpu){return ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);}
static uint32_t get(CPUState *cpu,hwaddr a)
{
    uint8_t bytes[4]; CHECK(address_space_read(cpu_get_address_space(cpu,0),a,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK); return ldl_le_p(bytes);
}
static void put(CPUState *cpu,hwaddr a,uint32_t value)
{
    uint8_t bytes[4]; stl_le_p(bytes,value); CHECK(address_space_write(cpu_get_address_space(cpu,0),a,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
/* Keep clock metadata internally valid when testing device timestamp overflow
 * against an older epoch; changing only header.saved_ns is now malformed. */
static void zero_epoch(uint8_t *buf)
{
    LqTcgClockSample clock;
    CHECK(lq_tcg_clock_decode(buf+160,LQ_TCG_CLOCK_WIRE_SIZE,&clock)==0);
    clock.bias_ns-=clock.reported_global_ns;
    clock.reported_global_ns=0;
    CHECK(lq_tcg_clock_encode(&clock,buf+160,LQ_TCG_CLOCK_WIRE_SIZE)==0);
    stq_be_p(buf+24,0);
}
#include "tcg-snapshot-controllers-test.inc"
#include "tcg-snapshot-cpu-test.inc"
static void trusted_roundtrip(CPUState *cpu,const uint8_t *buf,size_t length);
#include "tcg-snapshot-state-test.inc"
static void reject_envelope(const void *buf,size_t length,int expected,const char *label)
{
    LqTcgArmSnapshotView out,before;
    memset(&out,0xa5,sizeof(out)); memcpy(&before,&out,sizeof(out));
    int status=lq_tcg_arm_snapshot_envelope(&runner,buf,length,&out);
    if (status!=expected) {
        printf("TCG envelope refusal: case=%s status=%d expected=%d\n",label,status,expected); fflush(stdout);
    }
    if (memcmp(&out,&before,sizeof(out))) {
        printf("TCG envelope refusal: case=%s output_modified=1\n",label); fflush(stdout);
    }
    CHECK(status==expected); CHECK(!memcmp(&out,&before,sizeof(out))); ++envelope_cases;
}
#include "tcg-snapshot-clocks-test.inc"
static void check_envelopes(CPUState *cpu,const uint8_t *buf,size_t length,unsigned index)
{
    unsigned saves=native_saves,loads=native_loads;
    uint64_t raw=icount_get_raw(),cycles=bridge.cycles;
    int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    LqTcgArmSnapshotView view;
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,buf,length,&view)==0);
    CHECK(view.data==buf && view.size==length && view.saved_ns==ldq_be_p(buf+24));
    CHECK(view.cycles==cycles && view.shift_ns==0 && view.event_register==ldl_be_p(buf+44));
    CHECK(view.halt_reason==ldl_be_p(buf+40) && view.crash_occurred==ldl_be_p(buf+48));
    check_snapshot_clocks(cpu,buf,length,&view);
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,buf,length,NULL)==-EINVAL);
    reject_envelope(NULL,length,-EINVAL,"null");
    reject_envelope(buf,SIZE_MAX,-E2BIG,"huge");
    uint8_t *changed=g_malloc(length+1); memcpy(changed,buf,length);
    for (unsigned i=0;i<8;++i) {
        changed[i]^=1; reject_envelope(changed,length,-EBADMSG,"magic"); changed[i]^=1;
    }
    for (unsigned i=8;i<12;++i) {
        changed[i]^=1; reject_envelope(changed,length,-EPROTONOSUPPORT,"version"); changed[i]^=1;
    }
    for (unsigned i=12;i<24;++i) {
        changed[i]^=1; reject_envelope(changed,length,-EBADMSG,"header"); changed[i]^=1;
    }
    for (unsigned i=52;i<160;++i) {
        changed[i]^=1; reject_envelope(changed,length,-EXDEV,i>=64 && i<88 ? "clock" : "model"); changed[i]^=1;
    }
    for (unsigned offset=40;offset<=48;offset+=4) {
        stl_be_p(changed+offset,offset==40 ? 4 : 2); reject_envelope(changed,length,-EBADMSG,"state-flags");
        memcpy(changed+offset,buf+offset,4);
    }
    stq_be_p(changed+24,(uint64_t)now+1); reject_envelope(changed,length,-ERANGE,"future");
    stq_be_p(changed+24,UINT64_MAX); reject_envelope(changed,length,-ERANGE,"signed-overflow");
    memcpy(changed+24,buf+24,8);
    for (size_t n=0;n<length;++n) {
        reject_envelope(buf,n,-EBADMSG,"prefix");
        if (n>=LQ_TCG_ARM_SNAPSHOT_HEADER) {
            stl_be_p(changed+12,n); reject_envelope(changed,n,-EBADMSG,"framed-prefix");
        }
    }
    memcpy(changed+12,buf+12,4);
    size_t at=LQ_TCG_ARM_SNAPSHOT_HEADER;
    for (unsigned section=0;section<5;++section) {
        uint32_t n=ldl_be_p(buf+at+8);
        CHECK(view.sections[section].data==buf+at+16 && view.sections[section].size==n);
        CHECK(view.sections[section].tag==section+1 && view.sections[section].version==ldl_be_p(buf+at+4));
        for (unsigned i=0;i<16;++i) {
            changed[at+i]^=1;
            reject_envelope(changed,length,i>=4 && i<8 ? -EPROTONOSUPPORT : -EBADMSG,"section-header");
            changed[at+i]^=1;
        }
        changed[at+15+n]=1; reject_envelope(changed,length,-EBADMSG,"sentinel"); changed[at+15+n]=0;
        at+=16+n;
    }
    changed[length]=0; stl_be_p(changed+12,length+1);
    reject_envelope(changed,length+1,-EBADMSG,"trailing"); memcpy(changed+12,buf+12,4);
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,changed,length,(LqTcgArmSnapshotView *)changed)==-EINVAL);
    CHECK(!memcmp(changed,buf,length));
    bridge.active=true; reject_envelope(buf,length,-EINVAL,"active"); bridge.active=false;
    bql_unlock(); reject_envelope(buf,length,-EINVAL,"unlocked"); bql_lock();
    /* A valid envelope says nothing about the native body. Deliberately bad
     * NVIC reset priority still passes this layer; NEVER decode this payload. */
    size_t nvic_offset=view.sections[2].data-buf;
    changed[nvic_offset+6]=changed[nvic_offset+7]=0;
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,changed,length,&view)==0);
    if (index==2) {
        CHECK(past_snapshot && lq_tcg_arm_snapshot_envelope(&runner,past_snapshot,past_length,&view)==0);
        printf("TCG envelope later: saved=%" PRIu64 " now=%" PRId64 " shift=%" PRId64 " cycles=2\n",view.saved_ns,now,view.shift_ns); fflush(stdout);
        CHECK(view.shift_ns>0 && view.shift_ns==now-(int64_t)view.saved_ns && view.cycles==2);
    }
    CHECK(native_saves==saves && native_loads==loads);
    CHECK(raw==(uint64_t)icount_get_raw() && cycles==bridge.cycles && now==qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    size_t again_size=0; CHECK(lq_tcg_arm_save(&runner,changed,length,&again_size)==0 && again_size==length);
    CHECK(!memcmp(changed,buf,length)); g_free(changed);
}
static uint8_t *snapshot(CPUState *cpu,size_t *length,unsigned index)
{
    CPUARMState *env=&ARM_CPU(cpu)->env;
    uint64_t raw=icount_get_raw(),cycles=bridge.cycles;
    int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),budget=cpu->icount_budget;
    size_t needed=12345;
    uint8_t short_buf[8]; memset(short_buf,0xa5,sizeof(short_buf));
    CHECK(lq_tcg_arm_save(NULL,short_buf,sizeof(short_buf),&needed)==-EINVAL && needed==12345);
    CHECK(lq_tcg_arm_save(&runner,NULL,0,NULL)==-EINVAL);
    bridge.active=true; CHECK(lq_tcg_arm_save(&runner,NULL,0,&needed)==-EINVAL && needed==12345); bridge.active=false;
    cpu->icount_budget++; CHECK(lq_tcg_arm_save(&runner,NULL,0,&needed)==-EINVAL && needed==12345); cpu->icount_budget=budget;
    bql_unlock(); CHECK(lq_tcg_arm_save(&runner,NULL,0,&needed)==-EINVAL && needed==12345); bql_lock();
    CHECK(lq_tcg_arm_save(&runner,NULL,SIZE_MAX,&needed)==0 && needed>LQ_TCG_ARM_SNAPSHOT_HEADER && needed<65536);
    CHECK(lq_tcg_arm_save(&runner,short_buf,sizeof(short_buf),&needed)==-ENOSPC);
    for (unsigned i=0;i<sizeof(short_buf);++i) CHECK(short_buf[i]==0xa5);
    uint8_t *buf=g_malloc(needed+16); memset(buf,0xa5,needed+16);
    CHECK(lq_tcg_arm_save(&runner,buf,needed,&needed)==0);
    LqTcgClockSample clock;
    uint8_t expected_clock[LQ_TCG_CLOCK_WIRE_SIZE];
    CHECK(lq_tcg_clock_capture(cpu,&clock)==0);
    CHECK(lq_tcg_clock_encode(&clock,expected_clock,sizeof(expected_clock))==0);
    if (memcmp(buf+160,expected_clock,sizeof(expected_clock))) {
        puts("TCG snapshot clock mismatch"); fflush(stdout);
    }
    CHECK(!memcmp(buf+160,expected_clock,sizeof(expected_clock)));
    for (unsigned i=0;i<16;++i) CHECK(buf[needed+i]==0xa5);
    CHECK(!memcmp(buf,"LQARMSS\0",8) && ldl_be_p(buf+8)==LQ_TCG_ARM_SNAPSHOT_VERSION && ldl_be_p(buf+12)==needed);
    CHECK(ldl_be_p(buf+16)==LQ_TCG_ARM_SNAPSHOT_HEADER && ldl_be_p(buf+20)==5);
    CHECK(ldq_be_p(buf+24)==now && ldq_be_p(buf+32)==cycles);
    CHECK(ldl_be_p(buf+40)==env->halt_reason && ldl_be_p(buf+44)==env->event_register);
    CHECK(ldl_be_p(buf+48)==cpu->crash_occurred);
    CHECK(!strcmp((char *)buf+96,object_get_typename(OBJECT(cpu))));
    size_t at=LQ_TCG_ARM_SNAPSHOT_HEADER;
    static const unsigned versions[]={1,22,4,3,1};
    for (unsigned i=0;i<5;++i) {
        CHECK(at+16<=needed && ldl_be_p(buf+at)==i+1 && ldl_be_p(buf+at+4)==versions[i]);
        size_t n=ldl_be_p(buf+at+8); CHECK(n && n<=needed-at-16 && !ldl_be_p(buf+at+12));
        if (i==1) CHECK(n>64 && ldl_be_p(buf+at+16)==env->regs[0] && ldl_be_p(buf+at+76)==env->regs[15]);
        if (i==2) CHECK(n>=NVIC_MAX_VECTORS*6+5);
        CHECK(buf[at+16+n-1]==0); at+=16+n;
    }
    CHECK(at==needed && raw==(uint64_t)icount_get_raw() && bridge.cycles==cycles);
    CHECK(qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==now && cpu->icount_budget==budget);
    CHECK(get(cpu,DATA)==0x12345678);
    if (!index) { past_snapshot=g_memdup2(buf,needed); past_length=needed; }
    check_envelopes(cpu,buf,needed,index);
    check_controllers(cpu,buf,needed,index);
    check_cpu_snapshot(cpu,buf,needed,index);
    check_joined(cpu,buf,needed,index);
    const char *directory=getenv("LQEMU_TCG_SNAPSHOT_DIR"); CHECK(directory);
    char *path=g_strdup_printf("%s/snapshot-%u.bin",directory,index);
    CHECK(g_file_set_contents(path,(const char *)buf,needed,NULL)); g_free(path);
    printf("TCG snapshot row: index=%u cycles=%" PRIu64 " r0=%u pc=%u halted=%u event=%u\n",
           index,cycles,env->regs[0],env->regs[15],cpu->halted,env->event_register);
    fflush(stdout); *length=needed; ++saved; return buf;
}
static void trusted_roundtrip(CPUState *cpu,const uint8_t *buf,size_t length)
{
    ARMCPU *arm=ARM_CPU(cpu); ARMv7MState *system=system_of(cpu);
    uint64_t raw=icount_get_raw(); int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_SYSTEM)==0);
    const VMStateDescription *descs[]={&vmstate_cpu_common,CPU_GET_CLASS(cpu)->sysemu_ops->legacy_vmsd,
        DEVICE_GET_CLASS(&system->nvic)->vmsd,DEVICE_GET_CLASS(&system->systick[M_REG_NS])->vmsd,DEVICE_GET_CLASS(&system->dwt)->vmsd};
    void *objects[]={cpu,arm,&system->nvic,&system->systick[M_REG_NS],&system->dwt};
    size_t at=LQ_TCG_ARM_SNAPSHOT_HEADER;
    for (unsigned i=0;i<5;++i) {
        size_t n=ldl_be_p(buf+at+8); QIOChannelBuffer *channel=qio_channel_buffer_new(n);
        memcpy(channel->data,buf+at+16,n); channel->usage=n;
        QEMUFile *file=qemu_file_new_input(QIO_CHANNEL(channel));
        CHECK(vmstate_load_state(file,descs[i],objects[i],ldl_be_p(buf+at+4))==0);
        CHECK(qemu_get_byte(file)==0 && qemu_file_get_error(file)==0);
        CHECK(qemu_fclose(file)==0); object_unref(OBJECT(channel)); at+=16+n;
    }
    arm->env.halt_reason=ldl_be_p(buf+40); arm->env.event_register=ldl_be_p(buf+44);
    cpu->crash_occurred=ldl_be_p(buf+48); bridge.cycles=ldq_be_p(buf+32);
    arm_rebuild_hflags(&arm->env);
    size_t n=0; uint8_t *again=g_malloc(length);
    CHECK(lq_tcg_arm_save(&runner,again,length,&n)==0 && n==length);
    CHECK(!memcmp(again,buf,length)); g_free(again);
    CHECK(raw==(uint64_t)icount_get_raw() && now==qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    ++trusted_roundtrips;
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if (done) return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();
    if (!initialized) {
        LqCpuHost host={NULL,read_host,write_host};
        CHECK(lq_tcg_host_io_init(&bridge,cpu,&host)); CHECK(lq_tcg_arm_runner_init(&runner,&bridge)==0);
        QemuThread foreign;
        qemu_thread_create(&foreign,"snapshot-foreign",foreign_snapshot,NULL,QEMU_THREAD_JOINABLE);
        CHECK(qemu_thread_join(&foreign)==NULL);
        ARM_CPU(cpu)->env.regs[15]=BASE; initialized=true;
    }
    if (!ready && phase) {
        CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_SYSTEM)==0);
        ARM_CPU(cpu)->env.regs[15]=BASE+(phase==1 ? 0x20 : 0x40); ready=true;
        /* Reset discarded the current allowance. Return to native process/
         * prepare before execution; do not reuse an unprepared budget. */
        bql_unlock(); return EXCP_INTERRUPT;
    }
    bql_unlock();
    LqTcgArmRunResult result;
    uint64_t raw_before=(uint64_t)icount_get_raw()-raw_start;
    CHECK(lq_tcg_arm_run_resolved(&runner,phase==0 ? 2-delivered : phase==1 ? 1 : 8,__real_tcg_cpu_exec,&result)==0);
    printf("TCG snapshot execute: phase=%u cycles=%" PRIu64 " instructions=%" PRIu64 " raw_before=%" PRIu64 " raw_after=%" PRIu64 "\n",
           phase,result.result.cycles,result.result.instructions,raw_before,(uint64_t)icount_get_raw()-raw_start); fflush(stdout);
    delivered+=result.result.cycles;
    if (phase==0 && delivered<2) return result.native.exception;
    if (phase==1 && result.result.stop==LQ_STOP_BUDGET) {
        CHECK(delivered==1 && result.result.instructions==1);
        return result.native.exception;
    }
    bql_lock();
    CHECK(result.result.stop==(phase==0 ? LQ_STOP_BUDGET : phase==1 ? LQ_STOP_SLEEP : LQ_STOP_FAULT));
    size_t length; uint8_t *buf=snapshot(cpu,&length,phase==0 ? 0 : phase+1);
    if (phase==0) {
        CHECK(ARM_CPU(cpu)->env.regs[0]==8); trusted_roundtrip(cpu,buf,length); g_free(buf);
        CPUARMState *env=&ARM_CPU(cpu)->env; ARMv7MState *system=system_of(cpu);
        env->regs[0]=0x12345678; *aa32_vfp_dreg(env,0)=UINT64_C(0x400000003f800000);
        vfp_set_fpscr(env,1u<<24); env->v7m.primask[M_REG_NS]=1;
        env->v7m.basepri[M_REG_NS]=0x80; env->v7m.faultmask[M_REG_NS]=1;
        env->v7m.other_sp=0x2001e000; env->event_register=true; cpu->crash_occurred=true;
        env->exclusive_addr=DATA; env->exclusive_val=0x12345678;
        CHECK(ARM_CPU(cpu)->pmsav7_dregion); env->pmsav7.rnr[M_REG_NS]=ARM_CPU(cpu)->pmsav7_dregion-1;
        env->pmsav7.drbar[0]=DATA; env->pmsav7.drsr[0]=0x17; env->pmsav7.dracr[0]=0x300;
        put(cpu,0xe000e100,1); qemu_set_irq(qdev_get_gpio_in(DEVICE(system),0),1);
        put(cpu,0xe000e014,4095); put(cpu,0xe000e018,0); put(cpu,0xe000e010,7);
        put(cpu,0xe000edfc,1u<<24); put(cpu,0xe0001004,123); put(cpu,0xe0001000,1);
        buf=snapshot(cpu,&length,1); trusted_roundtrip(cpu,buf,length);
        CHECK(env->regs[0]==0x12345678 && *aa32_vfp_dreg(env,0)==UINT64_C(0x400000003f800000));
        CHECK(env->v7m.primask[M_REG_NS]==1 && env->v7m.basepri[M_REG_NS]==0x80);
        CHECK(env->pmsav7.drbar[0]==DATA && env->exclusive_addr==DATA);
        CHECK(system->nvic.vectors[16].pending && system->nvic.vectors[16].level);
        CHECK(get(cpu,0xe000e014)==4095 && get(cpu,0xe0001004)==123);
        qemu_set_irq(qdev_get_gpio_in(DEVICE(system),0),0);
    }
    g_free(buf); ++phase; delivered=0; ready=false;
    if (phase==2) {
        /* Do not wait for another dispatch of a CPU that just entered WFI. */
        CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_SYSTEM)==0);
        ARM_CPU(cpu)->env.regs[15]=BASE+0x40;
        put(cpu,0xe000ed08,0x61000000); ready=true;
    }
    if (phase==3) { done=true; qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT); }
    bql_unlock(); return result.native.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop(); CHECK(done && saved==4 && (uint64_t)icount_get_raw()-raw_start==5);
    g_free(past_snapshot); g_free(past_rich); qemu_cleanup(status);
    printf("TCG snapshot controllers: cases=%u later_active=1 muldiv=1 cpu_validation=0\n",controller_cases);
    printf("TCG snapshot CPU: cases=%u async=1 owned=1 aggregate_restore=0\n",cpu_snapshot_cases);
    printf("TCG snapshot envelope: cases=%u later=1 body_validation=0\n",envelope_cases);
    printf("TCG snapshot save: checks=%u snapshots=4 trusted_roundtrips=%u native_instructions=5\n",checks,trusted_roundtrips); return status;
}
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv); CHECK(first_cpu && !CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_SNAPSHOT_CONTROL");
    control=mode&&!strcmp(mode,"cycles") ? 1 : mode&&!strcmp(mode,"omit-nvic") ? 2 : mode&&!strcmp(mode,"partial-write") ? 3 :
        mode&&!strcmp(mode,"envelope-magic") ? 4 : mode&&!strcmp(mode,"envelope-clock") ? 5 : mode&&!strcmp(mode,"envelope-output") ? 6 :
        mode&&!strcmp(mode,"controller-nvic") ? 7 : mode&&!strcmp(mode,"controller-clock") ? 8 : mode&&!strcmp(mode,"controller-overflow") ? 9 : mode&&!strcmp(mode,"controller-unshifted") ? 10 :
        mode&&!strcmp(mode,"cpu-pc") ? 11 : mode&&!strcmp(mode,"cpu-rnr") ? 12 : mode&&!strcmp(mode,"cpu-unknown") ? 13 : mode&&!strcmp(mode,"cpu-copy") ? 14 :
        mode&&!strcmp(mode,"clock-own") ? 15 : mode&&!strcmp(mode,"clock-mode") ? 16 : 0;
    size_t needed=12345; CHECK(lq_tcg_arm_save(&runner,NULL,0,&needed)==-EINVAL && needed==12345);
    const uint8_t code[]={7,0x20,1,0x30,0xfe,0xe7},wfi[]={0,0xbf,0x30,0xbf,0xfe,0xe7},udf[]={0,0xde};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x20,MEMTXATTRS_UNSPECIFIED,wfi,sizeof(wfi))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x40,MEMTXATTRS_UNSPECIFIED,udf,sizeof(udf))==MEMTX_OK);
    uint8_t vectors[16]={0}; stl_le_p(vectors,SP); stl_le_p(vectors+4,BASE|1);
    CHECK(address_space_write_rom(cpu_get_address_space(first_cpu,0),0,MEMTXATTRS_UNSPECIFIED,vectors,sizeof(vectors))==MEMTX_OK);
    put(first_cpu,DATA,0x12345678); ARM_CPU(first_cpu)->env.thumb=1;
    raw_start=icount_get_raw(); vm_start(); return qemu_default_main();
}
