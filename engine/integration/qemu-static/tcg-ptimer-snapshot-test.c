/* Real native ptimer state, Core queue and fractional logical-clock restore.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/sysemu.h"
#include "migration/vmstate.h"
#include "migration/qemu-file.h"
#include "io/channel-buffer.h"
#include "ptimer_snapshot.h"

static unsigned checks, callbacks, changes, failures, used;
static char order[16];
static int64_t virtual_now;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"ptimer snapshot check %d: %s\n",__LINE__,#x); abort(); } ++checks; } while (0)
int __wrap_tcg_cpu_exec(CPUState *cpu);
int64_t __wrap_cpus_get_virtual_clock(void);
int __wrap_tcg_cpu_exec(CPUState *cpu) { CHECK(false);return 0; }
int64_t __wrap_cpus_get_virtual_clock(void) { return virtual_now; }
typedef struct Host { LqEvents *q; int64_t origin, phase; bool fault; } Host;
static int64_t now_ns(void *opaque) { Host *h=opaque;return (h->q->now-h->origin)/1000; }
static int deadline(void *opaque,int64_t ns,LqTime *edge)
{
    Host *h=opaque;
    if (h->fault || ns<0 || ns>(INT64_MAX-h->origin-1)/1000) return -ERANGE;
    *edge=ns*1000+h->origin+h->phase;return 0;
}
static void failed(void *opaque,int status) { ++failures; }
static void changed(void *opaque) { ++changes; }
static void tick(void *opaque) { ++callbacks;CHECK(used<sizeof(order));order[used++]='T'; }
static void peer(LqEvents *q,LqEvent *e,void *opaque) { CHECK(used<sizeof(order));order[used++]=*(char *)opaque; }
static void legacy_guard(ptimer_state *s)
{
    QIOChannelBuffer *b=qio_channel_buffer_new(64);
    QEMUFile *f=qemu_file_new_output(QIO_CHANNEL(b));
    CHECK(vmstate_save_state(f,&vmstate_ptimer,s,NULL)==-ENOTSUP);
    CHECK(!qemu_fflush(f) && !b->usage);CHECK(!qemu_fclose(f));object_unref(OBJECT(b));
    b=qio_channel_buffer_new(64);f=qemu_file_new_input(QIO_CHANNEL(b));
    CHECK(vmstate_load_state(f,&vmstate_ptimer,s,1)==-ENOTSUP);
    CHECK(!qemu_fclose(f));object_unref(OBJECT(b));
}
static void refused(LqTcgPtimerCore *r,const LqTcgPtimerSnapshot *s,const LqTcgPtimerHost *h,int expected)
{
    LqTcgPtimerCore before=*r;LqEvents queue=*r->host.events;
    LqEvent *heap[4];memcpy(heap,queue.heap,sizeof(heap));
    LqTcgPtimerSnapshot native_before,native_after;
    CHECK(!lq_tcg_ptimer_core_capture(r,&native_before));
    unsigned old_changes=changes,old_failures=failures,old_callbacks=callbacks;
    CHECK(lq_tcg_ptimer_core_restore(r,s,h,true)==expected);
    CHECK(!memcmp(&before,r,sizeof(before)) && !memcmp(&queue,r->host.events,sizeof(queue)));
    CHECK(!memcmp(heap,queue.heap,sizeof(heap)));
    CHECK(!lq_tcg_ptimer_core_capture(r,&native_after));
    CHECK(!memcmp(&native_before,&native_after,sizeof(native_before)));
    CHECK(changes==old_changes && failures==old_failures && callbacks==old_callbacks);
}
typedef struct Foreign { LqTcgPtimerCore *r; LqTcgPtimerSnapshot s; LqTcgPtimerHost h; int capture,restore; } Foreign;
static void *foreign(void *opaque)
{
    Foreign *f=opaque;bql_lock();
    f->capture=lq_tcg_ptimer_core_capture(f->r,&f->s);
    f->restore=lq_tcg_ptimer_core_restore(f->r,&f->s,&f->h,true);
    bql_unlock();return NULL;
}
static void scenario(unsigned mode)
{
    LqEvents q;LqEvent *heap[4]={0};CHECK(lq_events_init(&q,heap,4,500));
    Host old={&q,500,0,false},target={&q,20875,0,false};
    LqTcgPtimerHost host={&q,&old,now_ns,deadline,failed,0,changed};
    LqTcgPtimerHost restored=host;restored.opaque=&target;
    LqTcgPtimerCore r;lq_tcg_ptimer_core_init(&r);
    unsigned policy=mode==2 ? PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD | PTIMER_POLICY_NO_COUNTER_ROUND_DOWN |
                              PTIMER_POLICY_NO_IMMEDIATE_RELOAD | PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT : PTIMER_POLICY_LEGACY;
    ptimer_state *s=ptimer_init(tick,NULL,policy);
    virtual_now=0;callbacks=changes=failures=used=0;memset(order,0,sizeof(order));
    ptimer_transaction_begin(s);
    if (mode==3) ptimer_set_freq(s,3000000);else ptimer_set_period(s,10);
    ptimer_set_limit(s,7,1);ptimer_run(s,mode==1);
    ptimer_transaction_commit(s);
    CHECK(!lq_tcg_ptimer_core_bind(&r,s,&host));legacy_guard(s);
    size_t fired;
    CHECK(lq_events_run(&q,10875,4,&fired)==LQ_EVENT_OK && !fired);
    LqTcgPtimerSnapshot saved;CHECK(!lq_tcg_ptimer_core_capture(&r,&saved));
    CHECK(saved.native_now_ns==10 && saved.core_now_ps==10875 && saved.probe_ps==12500 && saved.probe_next_ps==13500);
    int64_t native_end=saved.next_event;
    CHECK(saved.event_ps==native_end*1000+500);
    uint64_t count=ptimer_get_count(s);
    CHECK(lq_events_run(&q,31250,4,&fired)==LQ_EVENT_OK && !fired);
    ptimer_get_count(s);CHECK(r.last_now_ns==30);
    LqTcgPtimerSnapshot bad=saved;
    ++bad.version;refused(&r,&bad,&restored,-EPROTONOSUPPORT);
    bad=saved;bad.policy^=PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD;refused(&r,&bad,&restored,-EXDEV);
    bad=saved;bad.enabled=3;refused(&r,&bad,&restored,-EBADMSG);
    bad=saved;++bad.next_event;refused(&r,&bad,&restored,-EBADMSG);
    bad=saved;bad.period=-1;refused(&r,&bad,&restored,-EBADMSG);
    bad=saved;bad.probe_next_ps=bad.probe_ps;refused(&r,&bad,&restored,-EBADMSG);
    bad=saved;bad.event_ps=LQ_TIME_NEVER;refused(&r,&bad,&restored,-EBADMSG);
    target.phase=1;refused(&r,&saved,&restored,-EXDEV);target.phase=0;
    target.fault=true;refused(&r,&saved,&restored,-ERANGE);target.fault=false;
    target.origin=19875;refused(&r,&saved,&restored,-EXDEV);target.origin=20875;
    restored.priority=1;refused(&r,&saved,&restored,-EXDEV);restored.priority=0;
    LqEvents foreign_q=q;restored.events=&foreign_q;refused(&r,&saved,&restored,-EXDEV);restored.events=&q;
    uint64_t sequence=q.sequence;q.sequence=UINT64_MAX;refused(&r,&saved,&restored,-EOVERFLOW);q.sequence=sequence;
    LqTcgPtimerSnapshot sentinel;memset(&sentinel,0xa5,sizeof(sentinel));bad=sentinel;
    q.running=true;CHECK(lq_tcg_ptimer_core_capture(&r,&bad)==-EBUSY);
    CHECK(lq_tcg_ptimer_core_restore(&r,&saved,&restored,true)==-EBUSY);q.running=false;
    CHECK(!memcmp(&sentinel,&bad,sizeof(bad)));
    ptimer_transaction_begin(s);CHECK(lq_tcg_ptimer_core_restore(&r,&saved,&restored,true)==-EBUSY);ptimer_transaction_commit(s);
    bql_unlock();CHECK(lq_tcg_ptimer_core_restore(&r,&saved,&restored,true)==-EINVAL);
    CHECK(lq_tcg_ptimer_core_capture(&r,&bad)==-EINVAL);bql_lock();
    Foreign f={.r=&r,.s=saved,.h=restored};QemuThread thread;
    bql_unlock();qemu_thread_create(&thread,"snapshot-foreign",foreign,&f,QEMU_THREAD_JOINABLE);qemu_thread_join(&thread);bql_lock();
    CHECK(f.capture==-EINVAL && f.restore==-EINVAL);
    int64_t edge=native_end*1000+20875;
    LqEvent a,b,c;char a_name='A',b_name='B',c_name='C';
    lq_event_init(&a,peer,&a_name);lq_event_init(&b,peer,&b_name);lq_event_init(&c,peer,&c_name);
    CHECK(lq_events_schedule(&q,&a,edge,0)==LQ_EVENT_OK);
    CHECK(lq_events_schedule(&q,&b,edge,0)==LQ_EVENT_OK);
    LqTcgPtimerCore before=r;LqEvents queue=q;unsigned notifications=changes;
    CHECK(!lq_tcg_ptimer_core_restore(&r,&saved,&restored,false));
    CHECK(!memcmp(&r,&before,sizeof(r)) && !memcmp(&q,&queue,sizeof(q)) && changes==notifications);
    /* Deliberately change real native state before applying the saved record. */
    ptimer_transaction_begin(s);ptimer_set_limit(s,11,1);ptimer_set_period(s,17);ptimer_transaction_commit(s);
    notifications=changes;
    CHECK(!lq_tcg_ptimer_core_restore(&r,&saved,&restored,true));
    CHECK(q.now==31250 && r.last_now_ns==10 && r.event.at==edge && changes==notifications+1);
    CHECK(r.event.sequence>b.sequence && r.event.sequence!=saved.event_sequence);
    CHECK(ptimer_get_count(s)==count);
    LqTcgPtimerSnapshot actual;CHECK(!lq_tcg_ptimer_core_capture(&r,&actual));
    CHECK(actual.limit==saved.limit && actual.delta==saved.delta && actual.period==saved.period &&
          actual.period_frac==saved.period_frac && actual.next_event==saved.next_event && actual.enabled==saved.enabled);
    CHECK(actual.last_event==saved.last_event && actual.policy==saved.policy && actual.priority==saved.priority &&
          actual.probe_ps==saved.probe_ps+20375 && actual.probe_next_ps==saved.probe_next_ps+20375);
    CHECK(lq_events_schedule(&q,&c,edge,0)==LQ_EVENT_OK && q.count==4);
    virtual_now=1000000;qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);CHECK(!callbacks);
    CHECK(lq_events_run(&q,edge-1,8,&fired)==LQ_EVENT_OK && !fired);
    CHECK(lq_events_run(&q,edge,8,&fired)==LQ_EVENT_OK && fired==4 && callbacks==1);
    CHECK(used==4 && !memcmp(order,"ABTC",4));
    if (mode==1) CHECK(!q.count && q.reserved==1);
    else {
        CHECK(q.count==1 && r.event.at>edge);
        int64_t following=r.event.at;
        CHECK(following==edge+(mode==2 ? 80000 : mode==3 ? 2333000 : 70000));
        CHECK(lq_events_run(&q,following,8,&fired)==LQ_EVENT_OK && fired==1 && callbacks==2);
    }
    ptimer_transaction_begin(s);ptimer_stop(s);ptimer_transaction_commit(s);
    CHECK(!lq_tcg_ptimer_core_capture(&r,&saved) && !saved.enabled && saved.event_ps==LQ_TIME_NEVER);
    /* Disabled restore also preserves phase and reserves capacity, even when
     * no fresh event ticket is available. No queue-clock rewind. */
    Host second=target;int64_t previous=q.now;
    CHECK(lq_events_run(&q,previous+20375,8,&fired)==LQ_EVENT_OK && !fired);
    second.origin+=20375;restored.opaque=&second;
    second.phase=1;refused(&r,&saved,&restored,-EXDEV);second.phase=0;
    q.sequence=UINT64_MAX;notifications=changes;
    CHECK(!lq_tcg_ptimer_core_restore(&r,&saved,&restored,true));
    CHECK(q.now==previous+20375 && q.reserved==1 && !q.count && changes==notifications+1);
    q.sequence=100;
    ptimer_transaction_begin(s);ptimer_set_limit(s,3,1);ptimer_run(s,1);ptimer_transaction_commit(s);
    CHECK(r.event.at==q.now+(mode==3 ? 999000 : 30000));unsigned prior=callbacks;
    CHECK(lq_events_run(&q,r.event.at,8,&fired)==LQ_EVENT_OK && fired==1 && callbacks==prior+1);
    CHECK(!q.count && q.reserved==1 && !failures);
    legacy_guard(s);CHECK(!lq_tcg_ptimer_core_unbind(&r));ptimer_free(s);
    CHECK(!q.count && !q.reserved);
    printf("snapshot scenario=%u phase=375 shift=20375 ties=ABTC callbacks=%u expiry=%" PRId64 "\n",mode,callbacks,edge);
}
int qemu_default_main(void) { return 0; }
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);qemu_init(argc,argv);CHECK(bql_locked());qemu_clock_enable(QEMU_CLOCK_VIRTUAL,true);
    for (unsigned mode=0;mode<4;++mode) scenario(mode);
    qemu_clock_enable(QEMU_CLOCK_VIRTUAL,false);qemu_cleanup(0);
    printf("TCG ptimer snapshot: checks=%u scenarios=4\n",checks);return 0;
}
