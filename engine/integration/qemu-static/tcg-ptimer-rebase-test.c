/* Native ptimer VMState restore onto a later, shared timeline.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "qemu/main-loop.h"
#include "migration/vmstate.h"
#include "migration/qemu-file.h"
#include "io/channel-buffer.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/sysemu.h"
#include "ptimer_rebase.h"

static unsigned checks, callbacks, control;
static int64_t virtual_now;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"TCG ptimer check %d: %s\n",__LINE__,#x); abort(); } ++checks; } while (0)
int __real_lq_tcg_ptimer_rebase(ptimer_state *,int64_t,bool);
int __wrap_lq_tcg_ptimer_rebase(ptimer_state *,int64_t,bool);
int __wrap_tcg_cpu_exec(CPUState *cpu);
int64_t __wrap_cpus_get_virtual_clock(void);
int64_t __wrap_cpus_get_virtual_clock(void) { return virtual_now; }
int __wrap_lq_tcg_ptimer_rebase(ptimer_state *s,int64_t shift,bool apply)
{
    if (s && shift > 0 && apply && control == 1) return 0;
    return __real_lq_tcg_ptimer_rebase(s, shift + (apply && control == 2), apply);
}
static void tick(void *opaque) { ++callbacks; }
static QIOChannelBuffer *save(ptimer_state *s)
{
    QIOChannelBuffer *b=qio_channel_buffer_new(64);
    QEMUFile *f=qemu_file_new_output(QIO_CHANNEL(b));
    CHECK(vmstate_save_state(f,&vmstate_ptimer,s,NULL)==0);
    qemu_put_byte(f,0); CHECK(qemu_fflush(f)==0); CHECK(b->usage==54);
    /* qemu_fclose closes the channel and frees its buffer, even when the
     * channel still has another object reference. Preserve the payload first. */
    QIOChannelBuffer *result=qio_channel_buffer_new(b->usage);
    memcpy(result->data,b->data,b->usage); result->usage=b->usage;
    CHECK(qemu_fclose(f)==0); object_unref(OBJECT(b)); return result;
}
static void load(ptimer_state *s,QIOChannelBuffer *b)
{
    QIOChannelBuffer *input=qio_channel_buffer_new(b->usage);
    memcpy(input->data,b->data,b->usage); input->usage=b->usage;
    QEMUFile *f=qemu_file_new_input(QIO_CHANNEL(input));
    CHECK(vmstate_load_state(f,&vmstate_ptimer,s,1)==0);
    CHECK(qemu_get_byte(f)==0); CHECK(qemu_file_get_error(f)==0);
    CHECK(qemu_fclose(f)==0); object_unref(OBJECT(input));
}
static void same(ptimer_state *s,QIOChannelBuffer *expected)
{
    QIOChannelBuffer *actual=save(s);
    CHECK(actual->usage==expected->usage && !memcmp(actual->data,expected->data,actual->usage));
    object_unref(OBJECT(actual));
}
static void advance(int64_t target)
{
    CHECK(target>=virtual_now);
    virtual_now=target;
    qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
    CHECK(qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==target);
}
static void scenario(unsigned mode)
{
    uint8_t policy=mode==2 ? PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD |
        PTIMER_POLICY_NO_COUNTER_ROUND_DOWN | PTIMER_POLICY_NO_IMMEDIATE_RELOAD |
        PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT : PTIMER_POLICY_LEGACY;
    ptimer_state *s=ptimer_init(tick,NULL,policy);
    int64_t start=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    callbacks=0;
    ptimer_transaction_begin(s);
    if (mode==1) ptimer_set_freq(s,3000000); else ptimer_set_period(s,10);
    ptimer_set_limit(s,7,1); ptimer_run(s,mode==3);
    ptimer_transaction_commit(s);
    advance(start+(mode==1 ? 101 : 3));
    uint64_t count=ptimer_get_count(s);
    QIOChannelBuffer *saved=save(s);
    int64_t expiry=ldq_be_p(saved->data+45);
    int64_t at=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    CHECK(expiry>at && !callbacks);
    if (mode==1) CHECK(ldl_be_p(saved->data+17)!=0);
    ptimer_transaction_begin(s); ptimer_stop(s); ptimer_transaction_commit(s);
    advance(at+57);
    int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    uint64_t raw=icount_get_raw();
    load(s,saved);
    CHECK(lq_tcg_ptimer_rebase(s,now-at,false)==0); same(s,saved);
    CHECK(lq_tcg_ptimer_rebase(s,now-at,true)==0);
    CHECK(qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==now && (uint64_t)icount_get_raw()==raw);
    CHECK(ptimer_get_count(s)==count && !callbacks);
    QIOChannelBuffer *translated=save(s);
    for (unsigned i=0;i<29;++i) CHECK(translated->data[i]==saved->data[i]);
    for (unsigned i=29;i<=45;i+=8)
        CHECK((int64_t)ldq_be_p(translated->data+i)==(int64_t)ldq_be_p(saved->data+i)+57);
    advance(expiry+56); CHECK(!callbacks);
    advance(expiry+57); CHECK(callbacks==1);
    printf("TCG ptimer row: mode=%u shift=57 remaining=%" PRId64 " count=%" PRIu64 " callback=1 fraction=%u\n",
           mode,expiry-at,count,ldl_be_p(saved->data+17)); fflush(stdout);
    if (mode==3) { advance(expiry+157); CHECK(callbacks==1); }
    else {
        QIOChannelBuffer *next=save(s);
        int64_t next_expiry=ldq_be_p(next->data+45);
        CHECK(next_expiry==expiry+57+(mode==1 ? 2333 : mode==2 ? 80 : 70));
        advance(next_expiry-1); CHECK(callbacks==1);
        advance(next_expiry); CHECK(callbacks==2);
        object_unref(OBJECT(next));
    }
    ptimer_transaction_begin(s); ptimer_stop(s); ptimer_transaction_commit(s);
    QIOChannelBuffer *stopped=save(s);
    CHECK(lq_tcg_ptimer_rebase(s,11,true)==0);
    QIOChannelBuffer *shifted=save(s);
    CHECK(ldq_be_p(shifted->data+45)==UINT64_MAX && !shifted->data[0]);
    CHECK(ptimer_get_count(s)==ldq_be_p(stopped->data+9));
    CHECK(lq_tcg_ptimer_rebase(s,0,true)==0); same(s,shifted);
    CHECK(lq_tcg_ptimer_rebase(s,-1,true)==-EINVAL); same(s,shifted);
    ptimer_transaction_begin(s);
    CHECK(lq_tcg_ptimer_rebase(s,1,true)==-EINVAL);
    ptimer_transaction_commit(s); same(s,shifted);
    bql_unlock(); CHECK(lq_tcg_ptimer_rebase(s,1,true)==-EINVAL); bql_lock(); same(s,shifted);
    /* Native serializer layout is checked above. Exercise all three overflow
     * paths on a real native timer; each refusal must preserve every byte. */
    for (unsigned offset=29;offset<=45;offset+=8) {
        memcpy(saved->data,translated->data,saved->usage);
        stq_be_p(saved->data+29,0); stq_be_p(saved->data+37,0); stq_be_p(saved->data+45,0);
        stq_be_p(saved->data+offset,INT64_MAX); load(s,saved);
        CHECK(lq_tcg_ptimer_rebase(s,1,false)==-ERANGE); same(s,saved);
        CHECK(lq_tcg_ptimer_rebase(s,1,true)==-ERANGE); same(s,saved);
    }
    saved->data[0]=3; load(s,saved);
    CHECK(lq_tcg_ptimer_rebase(s,0,true)==-EINVAL); same(s,saved);
    ptimer_free(s);
    object_unref(OBJECT(saved)); object_unref(OBJECT(translated));
    object_unref(OBJECT(stopped)); object_unref(OBJECT(shifted));
}
int __wrap_tcg_cpu_exec(CPUState *cpu) { CHECK(false); return 0; }
int qemu_default_main(void) { return 0; }
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv); CHECK(bql_locked());
    const char *mode=getenv("LQEMU_TCG_PTIMER_CONTROL");
    control=mode&&!strcmp(mode,"drop") ? 1 : mode&&!strcmp(mode,"shift-one") ? 2 : 0;
    CHECK(lq_tcg_ptimer_rebase(NULL,0,true)==-EINVAL);
    /* A controlled clock source drives the native queue, ptimer and VMState.
     * No CPU executes; this is not an icount/scheduler integration test. */
    qemu_clock_enable(QEMU_CLOCK_VIRTUAL,true);
    for (unsigned i=0;i<4;++i) scenario(i);
    qemu_clock_enable(QEMU_CLOCK_VIRTUAL,false);
    qemu_cleanup(0);
    printf("TCG ptimer rebase: checks=%u modes=4 overflow=3 clock_unchanged=1\n",checks);
    return 0;
}
