/* Native ptimer callbacks on the Core event queue.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/sysemu.h"
#include "migration/vmstate.h"
#include "migration/qemu-file.h"
#include "io/channel-buffer.h"
#include "ptimer_core.h"

static unsigned checks, callbacks, failures;
static int64_t virtual_now;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"TCG ptimer Core check %d: %s\n",__LINE__,#x); abort(); } ++checks; } while (0)
int __wrap_tcg_cpu_exec(CPUState *cpu);
int64_t __wrap_cpus_get_virtual_clock(void);
int64_t __wrap_cpus_get_virtual_clock(void) { return virtual_now; }
int __wrap_tcg_cpu_exec(CPUState *cpu) { CHECK(false); return 0; }
typedef struct Host { LqEvents q; bool fault; } Host;
static int64_t now_ns(void *opaque) { Host *h=opaque;return (h->q.now-500)/1000; }
static int deadline(void *opaque,int64_t ns,LqTime *edge)
{
    Host *h=opaque;
    if (h->fault) return -ERANGE;
    if (ns<0 || ns>(INT64_MAX-501)/1000) return -ERANGE;
    const char *control=getenv("LQEMU_TCG_PTIMER_CONTROL");
    *edge=ns*1000+500+(control && !strcmp(control,"phase-one"));return 0;
}
static void failed(void *opaque,int status) { CHECK(status==-ERANGE);++failures; }
static void tick(void *opaque) { ++callbacks; }
static void other_tick(LqEvents *q,LqEvent *e,void *opaque) { ++*(unsigned *)opaque; }
static void wire(ptimer_state *s, bool bound)
{
    QIOChannelBuffer *b=qio_channel_buffer_new(64);
    QEMUFile *f=qemu_file_new_output(QIO_CHANNEL(b));
    CHECK(vmstate_save_state(f,&vmstate_ptimer,s,NULL)==(bound ? -ENOTSUP : 0));
    CHECK(qemu_fflush(f)==0);
    CHECK(b->usage==(bound ? 0 : 53));
    CHECK(qemu_fclose(f)==0);object_unref(OBJECT(b));
    if (bound) {
        b=qio_channel_buffer_new(64);f=qemu_file_new_input(QIO_CHANNEL(b));
        CHECK(vmstate_load_state(f,&vmstate_ptimer,s,1)==-ENOTSUP);
        CHECK(qemu_fclose(f)==0);object_unref(OBJECT(b));
    }
}
static void scenario(unsigned mode)
{
    Host h={0}; LqEvent *storage[2]; LqTcgPtimerCore route, duplicate;
    CHECK(lq_events_init(&h.q,storage,2,500));
    lq_tcg_ptimer_core_init(&route);lq_tcg_ptimer_core_init(&duplicate);
    LqTcgPtimerHost host={&h.q,&h,now_ns,deadline,failed,0};
    ptimer_state *s=ptimer_init(tick,NULL,PTIMER_POLICY_LEGACY);
    virtual_now=0;callbacks=failures=0;
    ptimer_transaction_begin(s);
    if (mode==1) ptimer_set_freq(s,3000000); else ptimer_set_period(s,10);
    ptimer_set_limit(s,7,1);ptimer_run(s,mode==2);
    ptimer_transaction_commit(s);
    wire(s,false);
    LqEvent blocker;unsigned blocked=0;lq_event_init(&blocker,other_tick,&blocked);
    CHECK(lq_events_reserve(&h.q,&blocker)==LQ_EVENT_OK);
    LqEvent blocker2;lq_event_init(&blocker2,other_tick,&blocked);
    CHECK(lq_events_reserve(&h.q,&blocker2)==LQ_EVENT_OK);
    CHECK(lq_tcg_ptimer_core_bind(&route,s,&host)==-ENOSPC);
    CHECK(!route.timer && !h.q.count && h.q.reserved==2);
    CHECK(lq_events_release(&h.q,&blocker) && lq_events_release(&h.q,&blocker2));
    h.q.sequence=UINT64_MAX;
    CHECK(lq_tcg_ptimer_core_bind(&route,s,&host)==-EOVERFLOW);
    CHECK(!route.timer && !h.q.reserved && !route.event.reservation);
    h.q.sequence=0;h.fault=true;
    CHECK(lq_tcg_ptimer_core_bind(&route,s,&host)==-ERANGE);
    CHECK(!h.q.count && !h.q.reserved && !route.timer);h.fault=false;
    wire(s,false);
    CHECK(lq_tcg_ptimer_core_bind(&route,s,&host)==0);
    CHECK(lq_tcg_ptimer_core_bind(&duplicate,s,&host)==-EINVAL);
    LqTime edge=lq_events_next(&h.q);CHECK(edge>h.q.now && edge%1000==500);
    wire(s,true);CHECK(lq_events_next(&h.q)==edge && !callbacks);
    virtual_now=1000000;qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);CHECK(!callbacks);
    size_t fired=99;
    CHECK(lq_events_run(&h.q,edge-1,10,&fired)==LQ_EVENT_OK && !fired && !callbacks);
    CHECK(lq_events_run(&h.q,edge,10,&fired)==LQ_EVENT_OK && fired==1 && callbacks==1);
    qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);CHECK(callbacks==1);
    if (mode==2) {
        CHECK(lq_events_next(&h.q)==LQ_TIME_NEVER && h.q.reserved==1);
    } else if (mode==3) {
        LqEvent later;unsigned others=0;lq_event_init(&later,other_tick,&others);
        edge=lq_events_next(&h.q);CHECK(edge>h.q.now);
        CHECK(lq_events_schedule(&h.q,&later,edge+1,0)==LQ_EVENT_OK);
        h.fault=true;
        CHECK(lq_events_run(&h.q,edge+100,10,&fired)==LQ_EVENT_STOPPED);
        CHECK(fired==1 && failures==1 && route.status==-ERANGE && h.q.now==edge && !others);
        CHECK(lq_events_next(&h.q)==edge+1);
        CHECK(lq_events_run(&h.q,edge+100,10,&fired)==LQ_EVENT_OK && others==1 && failures==1);
    } else {
        edge=lq_events_next(&h.q);CHECK(edge>h.q.now);
        CHECK(lq_events_run(&h.q,edge,10,&fired)==LQ_EVENT_OK && callbacks==2);
        ptimer_transaction_begin(s);ptimer_stop(s);ptimer_transaction_commit(s);
        CHECK(lq_events_next(&h.q)==LQ_TIME_NEVER && h.q.reserved==1);
        ptimer_transaction_begin(s);ptimer_run(s,0);ptimer_transaction_commit(s);
        CHECK(lq_events_next(&h.q)>h.q.now);
    }
    if (mode==1) {ptimer_free(s);CHECK(!route.timer && !h.q.count && !h.q.reserved);}
    else {CHECK(lq_tcg_ptimer_core_unbind(&route)==0);CHECK(!h.q.count && !h.q.reserved);ptimer_free(s);}
    virtual_now+=1000000;unsigned before=callbacks;
    qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);CHECK(callbacks==before);
}
int qemu_default_main(void) { return 0; }
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(bql_locked());qemu_clock_enable(QEMU_CLOCK_VIRTUAL,true);
    for (unsigned mode=0;mode<4;++mode) scenario(mode);
    qemu_clock_enable(QEMU_CLOCK_VIRTUAL,false);qemu_cleanup(0);
    printf("TCG ptimer Core: checks=%u scenarios=4\n",checks);return 0;
}
