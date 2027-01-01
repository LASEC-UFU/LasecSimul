"""Link a closed owner client and private Session handle hook to current Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from build_owned_mmio import transform as mmio_transform
from prepare_compact_frame import replace


def transform(body):
    body='#include "persistent_owner_api.h"\n#include <thread>\n'+mmio_transform(body)
    body=replace(body,'class Domain {','extern "C" { thread_local LqCpu *lq_test_persistent_cpu=nullptr; }\nclass Domain {')
    body=replace(body,'    const LqOwnedMmioApi* m_owned=nullptr;',
        '    const LqPersistentOwnerApi* m_ownerApi=nullptr;\n    bool m_usePersistent=true,m_inPersistent=false;\n    bool m_testControls=std::getenv("LQEMU_TEST_PERSISTENT_CONTROLS")!=nullptr;\n    std::exception_ptr m_ownerFailure;\n    uint64_t m_ownerEntries=0,m_ownerOperations=0;\n    const LqOwnedMmioApi* m_owned=nullptr;')
    body=replace(body,'        if(!m_owned)return;', '''        if(!m_owned)return;
        if(m_inPersistent && m_testControls){
            LqCpuIdleState idle{};CHECK(m_ownerApi->query_idle_current(&idle)==-EBUSY);
        }''')
    for old,new in (('m_cpu->setIrq(irq.line,irq.level)','irqNative(irq.line,irq.level)'),
                    ('m_cpu->idle(budget,idle)','idleNative(budget,idle)'),
                    ('m_cpu->queryIdle(idle)','queryNative(idle)'),('m_cpu->run(budget,run)','runNative(budget,run)')):body=replace(body,old,new)
    body=replace(body,'    void advance(uint64_t end){','''    int runNative(uint64_t budget,LqCpuCheckedRun& out){return m_inPersistent?m_ownerApi->run_current(budget,&out):m_cpu->run(budget,out);}
    int idleNative(uint64_t budget,LqCpuIdleResult& out){return m_inPersistent?m_ownerApi->idle_current(budget,&out):m_cpu->idle(budget,out);}
    int irqNative(uint32_t line,bool level){return m_inPersistent?m_ownerApi->irq_current(line,level):m_cpu->setIrq(line,level);}
    int queryNative(LqCpuIdleState& out){return m_inPersistent?m_ownerApi->query_idle_current(&out):m_cpu->queryIdle(out);}
    void advance(uint64_t end){
        if(!m_usePersistent){advanceImpl(end);return;}
        struct Work {Domain* self;uint64_t end;} work{this,end};uint64_t used=0;
        const int status=m_ownerApi->enter(lq_test_persistent_cpu,10000000,std::getenv("LQEMU_TEST_DOMAIN_KEEP_SYNCS")?0:1,[](void* opaque) noexcept {
            auto& work=*static_cast<Work*>(opaque);auto& self=*work.self;
            self.m_inPersistent=true;
            try{self.advanceImpl(work.end);self.m_inPersistent=false;return 0;}
            catch(...){self.m_ownerFailure=std::current_exception();self.m_inPersistent=false;return -ECANCELED;}
        },&work,&used);
        ++m_ownerEntries;m_ownerOperations+=used;
        if(m_ownerFailure)std::rethrow_exception(std::exchange(m_ownerFailure,{}));
        CHECK(!status);
    }
    void advanceImpl(uint64_t end){''')
    needle='        if(std::getenv("LQEMU_TEST_REQUIRE_OWNED_MMIO"))CHECK(m_owned);'
    body=replace(body,needle,needle+'''
        auto ownerLookup=reinterpret_cast<LqPersistentOwnerLookup>(GetProcAddress(module,"lq_test_persistent_owner_api"));CHECK(ownerLookup && !ownerLookup(0));
        m_ownerApi=ownerLookup(1);CHECK(m_ownerApi && m_ownerApi->struct_size==sizeof(*m_ownerApi) && m_ownerApi->version==1);
        CHECK(m_ownerApi->enter && m_ownerApi->run_current && m_ownerApi->idle_current && m_ownerApi->irq_current && m_ownerApi->query_idle_current);
        LqCpuCheckedRun unused{};CHECK(m_ownerApi->run_current(1,&unused)==-EPERM);
        m_usePersistent=std::getenv("LQEMU_TEST_DOMAIN_PUBLIC_CALLS")==nullptr;
        CHECK(lq_test_persistent_cpu);''')
    body=replace(body,'    bool ownedEnabled() const {', '''    bool persistentEnabled() const {return m_usePersistent;}
    uint64_t ownerEntries() const {return m_ownerEntries;}
    uint64_t ownerOperations() const {return m_ownerOperations;}
    void controls(){
        if(!m_testControls)return;
        struct Probe {Domain* self;bool passed=false;} probe{this};uint64_t used=0;
        auto* handle=lq_test_persistent_cpu;int otherStatus=0;
        std::thread other([&]{uint64_t otherUsed=999;otherStatus=m_ownerApi->enter(handle,1,1,[](void*){return 0;},nullptr,&otherUsed);});
        other.join();CHECK(otherStatus==-EPERM);
        CHECK(!m_ownerApi->enter(lq_test_persistent_cpu,1,1,[](void* opaque) noexcept {
            auto& p=*static_cast<Probe*>(opaque);LqCpuIdleState idle{};uint64_t nested=999;
            const int reentry=p.self->m_ownerApi->enter(lq_test_persistent_cpu,1,1,[](void*){return 0;},nullptr,&nested);
            const int publicStatus=p.self->m_cpu->queryIdle(idle);
            const int first=p.self->m_ownerApi->query_idle_current(&idle),second=p.self->m_ownerApi->query_idle_current(&idle);
            p.passed=reentry==-EBUSY && publicStatus==-EBUSY && !first && second==-E2BIG;return p.passed?0:-EPROTO;
        },&probe,&used));CHECK(probe.passed && used==1);
        probe.passed=false;
        CHECK(m_ownerApi->enter(lq_test_persistent_cpu,1,1,[](void* opaque) noexcept {
            auto& p=*static_cast<Probe*>(opaque);LqCpuCheckedRun out{};
            const bool accepted=p.self->m_cpu->requestExit();const int status=p.self->m_ownerApi->run_current(0,&out);
            p.passed=accepted && status==-EINTR;return p.passed?0:-EPROTO;
        },&probe,&used)==-EINTR);CHECK(probe.passed && !used);
        LqCpuIdleState idle{};CHECK(m_ownerApi->query_idle_current(&idle)==-EPERM);
    }
    bool ownedEnabled() const {''')
    body=replace(body,'domain.close();CHECK(SetThreadAffinityMask','domain.controls();domain.close();CHECK(SetThreadAffinityMask')
    body=replace(body,'{"ownedMmioEnabled",domain.ownedEnabled()}',
        '{"persistentOwnerEnabled",domain.persistentEnabled()},{"ownerEntriesLifetime",domain.ownerEntries()},{"ownerOperationsLifetime",domain.ownerOperations()},{"ownedMmioEnabled",domain.ownedEnabled()}')
    return body


def session_transform(body):
    body='#include "persistent_owner_api.h"\nextern "C" { extern thread_local LqCpu *lq_test_persistent_cpu; }\n'+body
    return replace(body,'\n    return api->start(created);','\n    lq_test_persistent_cpu=created;return api->start(created);')


if __name__=='__main__':
    base=Path(__file__).with_name('build_current_irq_benchmark.py');code=base.read_text()
    start=code.index("    bench=compile('benchmark'");end=code.index('    profiled=[]',start)
    code=code[:start]+'''    for name in ('persistent_owner_api.h','build_owned_mmio.py','owned_mmio_api.h'):
        file=Path(__file__).with_name(name);inputs[str(file.resolve())]=sha(file)
    sessionFile=ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp'
    privateSession=compile('persistent-session',sessionFile,session_transform(sessionFile.read_text()))
    bench=compile('domain',ROOT/'engine/tests/core_checked_owner_domain.cpp',transform((ROOT/'engine/tests/core_checked_owner_domain.cpp').read_text()))
'''+code[end:]
    code=replace(code,"template=original if body is not None else ROOT/'core/src/main.cpp'","template=ROOT/'core/src/main.cpp'")
    code=replace(code,"['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu')]","['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu'),'/I'+str(ROOT/'engine/integration/qemu-static')]")
    code=replace(code,"variants=[('benchmark',[]),('traced',[trace])]","variants=[('domain',[privateSession])]")
    code=replace(code,"        cmd += [str(bench),*map(str,extra),'/MAP:'+str(mapfile)];run('link-'+name,cmd)",
        "        cmd=[v for v in cmd if not v.endswith('CheckedCpuSession.cpp.obj')]\n        cmd += [str(bench),*map(str,extra),'/MAP:'+str(mapfile)];run('link-'+name,cmd)")
    code=replace(code,'privateTraceUnits=1,','persistentOwnerExperiment=True,privateSessionUnits=1,privateTraceUnits=0,')
    code=replace(code,'inputs={str(f.resolve()):sha(f) for f in (a.core,Path(__file__),','inputs={str(f.resolve()):sha(f) for f in (a.core,BASE,Path(__file__),')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base,transform=transform,session_transform=session_transform))
