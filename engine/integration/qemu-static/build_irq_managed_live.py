"""Private one-MCU managed-memory integration of live execution and ingress.
No general observer lease, multicore support or production promotion implied.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import build_irq_live_experiment as live
import build_irq_frontier_experiment as frontier

BASELINE=live.BASELINE


def component(body):
    body=live.component(body)
    if BASELINE:return body
    body=body.replace('live_frontier::State','managed_live_frontier::Deferred')
    body=body.replace('std::make_shared<managed_live_frontier::Deferred>(m_image.memory)',
                      'std::make_shared<managed_live_frontier::Deferred>(m_owner.m_scheduler)')
    old='            return driver;\n        };'
    assert body.count(old)==1
    body=body.replace(old,'''            driver->installLiveRecovery([state](lqemu::CheckedCpuSession& cpu,int64_t cutoff,uint64_t accepted,LqLiveReceipt& out){return state->recover(cpu,cutoff,accepted,out);});
'''+old)
    old='            status=m_driver->start([this](lqemu::CheckedCpuSession& cpu){'
    assert body.count(old)==1
    body=body.replace(old,'''            if(m_closedLive){
                auto maps=m_image.memory;
                for(auto& map:maps)if(map.managed){
                    const auto view=map.managed->nativeView(this,map.managedRegion);
                    map.host=view.host;map.size=view.size;map.owner=map.managed;
                    map.managed.reset();map.bytes.reset();
                }
                m_closedLive->configure(std::move(maps));
            }
'''+old)
    old='''                    for(const auto& r:writes)if(m_driver->session().invalidate(r.address,r.size))
                        throw std::runtime_error("checked peripheral memory invalidation failed");'''
    assert body.count(old)==1
    body=body.replace(old,'''                    for(const auto& r:writes){
                        if(m_closedLive)m_closedLive->syncAccepted(m_driver->session(),r.address,r.size,at);
                        else if(m_driver->session().invalidate(r.address,r.size))
                            throw std::runtime_error("checked peripheral memory invalidation failed");
                    }''')
    return '#include "managed_live_frontier.hpp"\n'+body


def session(body):
    body=live.session(body)
    old='    const LqLiveApi* liveApi=nullptr;'
    assert body.count(old)==1
    body=body.replace(old,'''    const LqLiveIngressApi* ingressApi=nullptr;
    uint64_t liveRevision=0;
    std::function<uint64_t()> liveClock;
'''+old)
    old='    return api->bind(m_state->cpu,bindings.data(),uint32_t(bindings.size()),revision);'
    assert body.count(old)==1
    body=body.replace(old,'''    auto ingressLookup=reinterpret_cast<LqLiveIngressLookup>(GetProcAddress(static_cast<HMODULE>(m_state->module),"lq_test_live_ingress_api"));
    auto ingress=ingressLookup?ingressLookup(1):nullptr;
    if(!ingress || ingress->struct_size!=sizeof(*ingress) || ingress->version!=1 || !ingress->recover || !ingress->write || !ingress->irq)return -ENOTSUP;
    int rc=api->bind(m_state->cpu,bindings.data(),uint32_t(bindings.size()),revision);
    if(!rc){m_state->ingressApi=ingress;m_state->liveRevision=revision;}return rc;''')
    body=body.replace('(receipt.stage!=LQ_LIVE_STEP && receipt.stage!=LQ_LIVE_ACCEPTED)',
                      '(receipt.stage!=LQ_LIVE_STEP && receipt.stage!=LQ_LIVE_ACCEPTED && receipt.stage!=LQ_LIVE_ABORTED)')
    old='int CheckedCpuSession::setIrq('
    start=body.index(old);opening=body.index('{',start)+1
    body=body[:opening]+'''
    if(m_state->ingressApi){
        if(const int status=accessStatus(true))return status;
        if(!m_state->liveClock)return -EINVAL;
        LqLiveReceipt out{};int rc=m_state->ingressApi->irq(m_state->cpu,line,level,m_state->liveClock(),m_state->liveRevision,sizeof(out),&out);
        if(!rc){m_state->lastLive=out;m_state->liveRevision=out.revision;}return rc;
    }
'''+body[opening:]
    old='int CheckedCpuSession::liveCounter('
    assert body.count(old)==1
    body=body.replace(old,'''void CheckedCpuSession::liveInputClock(std::function<uint64_t()> clock){m_state->liveClock=std::move(clock);}
uint64_t CheckedCpuSession::liveRevision() const {return m_state->liveRevision;}
int CheckedCpuSession::liveRecover(uint64_t token,int64_t cutoff,uint64_t accepted,uint64_t revision,LqLiveReceipt& out)
{
    if(const int status=accessStatus())return status;
    if(!m_state->ingressApi)return -ENOTSUP;
    int rc=m_state->ingressApi->recover(m_state->cpu,token,cutoff,accepted,revision,sizeof(out),&out);
    if(!rc){m_state->lastLive=out;m_state->liveRevision=out.revision;}return rc;
}
int CheckedCpuSession::liveWrite(uint32_t address,const void* data,uint32_t length,uint64_t accepted,uint64_t revision,LqLiveReceipt& out)
{
    if(const int status=accessStatus(true))return status;
    if(!m_state->ingressApi)return -ENOTSUP;
    int rc=m_state->ingressApi->write(m_state->cpu,address,data,length,accepted,revision,sizeof(out),&out);
    if(!rc){m_state->lastLive=out;m_state->liveRevision=out.revision;}return rc;
}
'''+old)
    return '#include "live_ingress.h"\n'+body


def driver(body):
    body=live.driver(body)
    if BASELINE:return body
    old='int CheckedCpuScheduler::runRetained('
    assert body.count(old)==1
    body=body.replace(old,'''void CheckedCpuScheduler::installLiveRecovery(std::function<bool(CheckedCpuSession&,int64_t,uint64_t,LqLiveReceipt&)> recover)
{
    const std::weak_ptr<std::atomic<bool>> live=m_live;
    m_scheduler.setBeforeEventCallback([this,live,recover=std::move(recover)](uint64_t at,const simulation::Scheduler::Timer* timer){
        const auto alive=live.lock();if(!alive || !alive->load(std::memory_order_acquire) || timer==m_timer.get() || !m_predictedUnits)return;
        if(at>maximumNs || static_cast<LqTime>(at*1000)<m_originPs)throw std::overflow_error("managed recovery time invalid");
        const auto accepted=uint64_t(static_cast<LqTime>(at*1000)-m_originPs);
        const int64_t cutoff=at && static_cast<LqTime>((at-1)*1000)>=m_originPs?static_cast<LqTime>((at-1)*1000)-m_originPs:-1;
        LqLiveReceipt out{};
        if(!recover(m_cpu,cutoff,accepted,out))throw std::logic_error("planned managed future disappeared");
        if(out.end_cycles<m_result.cycles)throw std::logic_error("managed recovery counter regressed");
        const auto elapsed=out.end_cycles-m_result.cycles,instructions=out.stage==LQ_LIVE_ABORTED?0:out.run.result.instructions;
        const auto expected=cutoff<0?0:std::min<uint64_t>(m_predictedUnits,lq_clock_budget(&m_clock,static_cast<LqTime>((at-1)*1000)));
        if(elapsed!=expected)throw std::logic_error("managed recovery omitted accepted prefix");
        m_liveAccounting=true;account(elapsed,instructions,m_predictedUnits);m_liveAccounting=false;
        m_predictedUnits=0;++m_predictionRecoveries;
        std::fprintf(stderr,"managedRecovery={\\"atNs\\":%llu,\\"cycles\\":%llu,\\"instructions\\":%llu}\\n",(unsigned long long)at,(unsigned long long)elapsed,(unsigned long long)instructions);
        sleeping(out.run.has_stop && out.run.result.stop==LQ_STOP_SLEEP);
        arm(std::max(at,edgeNs(1)));
    });
}
'''+old)
    # Include recoveries in the independent block accounting printed by the pilot.
    body=body.replace('m_predictionGrantRuns));','m_predictionGrantRuns+m_predictionRecoveries));')
    return body


def extra(code):
    code=live.extra(code)
    old='    env=vc_environment();commands=[];artifacts.update({})'
    assert code.count(old)==1
    code=code.replace(old,'''    builder=Path(__file__).with_name('build_irq_managed_live.py');inputs[str(builder.resolve())]=sha(builder)
    for name in ('live_ingress.h','managed_live_frontier.hpp'):
        file=Path(__file__).with_name(name);inputs[str(file.resolve())]=sha(file)
        shutil.copy2(file,out/name);artifacts[str(out/name)]=sha(out/name)
    file=out/'CheckedCpuSession.hpp';text=file.read_text(encoding='utf-8')
    marker='    int liveCounter(uint64_t&);';assert text.count(marker)==1
    text=text.replace(marker,marker+'\\n    void liveInputClock(std::function<uint64_t()>);\\n    uint64_t liveRevision() const;\\n    int liveRecover(uint64_t,int64_t,uint64_t,uint64_t,LqLiveReceipt&);\\n    int liveWrite(uint32_t,const void*,uint32_t,uint64_t,uint64_t,LqLiveReceipt&);')
    file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
    file=out/'CheckedCpuScheduler.hpp';text=file.read_text(encoding='utf-8')
    marker='    CheckedCpuSession& session()';assert text.count(marker)==1
    text=text.replace(marker,'    void installLiveRecovery(std::function<bool(CheckedCpuSession&,int64_t,uint64_t,LqLiveReceipt&)>);\\n'+marker)
    marker='    bool m_liveAccounting=false;';assert text.count(marker)==1
    text=text.replace(marker,marker+'\\n    uint64_t m_predictionRecoveries=0;')
    file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
'''+old)
    code=code.replace('from build_irq_live_experiment import session','from build_irq_managed_live import session')
    old="    bench=compile('benchmark',ROOT/'core/src/main.cpp',"
    assert code.count(old)==1
    index=code.index(old)
    code=code[:index]+'''    from build_irq_managed_live import managed_entry
    entryBody=managed_entry(entryBody)
'''+code[index:]
    return code.replace('liveAggregateCounter=True,','managedLiveFixture=True,liveAggregateCounter=True,')


def managed_entry(body):
    body=body.replace('file.firmware=argv[3];','file.firmware=argv[3];file.managedMemory=true;')
    old='    uint8_t* ram=nullptr;'
    start=body.index(old);end=body.index('    std::vector<uint8_t> warmRam,endRam;',start)
    body=body[:start]+'''    std::shared_ptr<mcu::CheckedMemoryStorage> ram;uint32_t ramRegion=0;size_t ramSize=0;
    for(const auto& region:image.memory)if(region.base==0x20000000){ram=region.managed;ramRegion=region.managedRegion;ramSize=ram->info(ramRegion).size;}CHECK(ram && ramSize>=8);
'''+body[end:]
    old='    auto word=[&](unsigned index){uint32_t value;std::memcpy(&value,ram+4*index,4);return value;};\n'
    assert body.count(old)==1;body=body.replace(old,'')
    old='auto& scheduler=session.scheduler();'
    assert body.count(old)==1
    body=body.replace(old,old+'''
    auto word=[&](unsigned index){uint32_t value=0;auto read=[&]{auto bytes=ram->read(ramRegion,4*index,4);std::memcpy(&value,bytes.data(),4);};
        if(scheduler.isCurrentThreadWorker())read();else scheduler.submitOwnerTask(read).get();return value;};
''')
    for which in ('warm','end'):
        body=body.replace(which+'Ram.assign(ram,ram+ramSize);',which+'Ram=ram->read(ramRegion,0,ramSize);')
    return '#include "mcu/CheckedMemoryStorage.hpp"\n'+body


if __name__=='__main__':frontier.main(extra=extra,component_impl=component,scheduler_impl=driver)
