"""Closed real-model domain with active owned IRQ updates and grant retraction.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from prepare_compact_frame import replace


def transform(body):
    body='#include "owned_mmio_api.h"\n'+body
    body=replace(body,'    bool m_cacheDeadlines=true;','    const LqOwnedMmioApi* m_owned=nullptr;\n    uint64_t m_ownedCallbacks=0,m_ownedLimits=0;\n    bool m_cacheDeadlines=true;')
    body=replace(body,'public:\n    uint64_t runs=',r'''    void finishOwned(uint64_t cycle,LqMmioResult& out){
        if(!m_owned)return;
        if(auto request=m_clocks->prepareClock(m_modelNow)){
            m_deadlineDirty=true;
            if(request->nativeChange){m_clocks->finishClock(request->token,false);throw std::runtime_error("owned domain CPU clock change unsupported");}
            m_clocks->finishClock(request->token,true);
        }
        for(const auto& irq:m_irqs->sampleCheckedIrqs(m_modelNow)){
            CHECK(!m_owned->irq_current(irq.line,irq.level));++irqChanges;
        }
        const auto due=next(m_modelNow);
        if(due!=UINT64_MAX){
            CHECK(due && due<=UINT64_MAX/1000);
            const auto last=(due*1000-1)/62500;
            CHECK(!m_owned->limit_current(last>cycle+1?last-cycle-1:0));++m_ownedLimits;
        }
        out.exit=false;++m_ownedCallbacks;
    }
public:
    uint64_t runs=''')
    body=replace(body,'        return value;\n    }\n    void write(', '        finishOwned(cycle,out);return value;\n    }\n    void write(')
    needle='        if(m_trace)std::fprintf(stderr,"irqMmio=W,%llu,%u,%u,%u\\n",(unsigned long long)at,a,size,value);'
    body=replace(body,needle,needle+'\n        finishOwned(cycle,out);')
    body=replace(body,'        CHECK(!m_cpu->start());',r'''        CHECK(!m_cpu->start());
        auto module=GetModuleHandleW(m_image.library.c_str());CHECK(module);
        auto lookup=reinterpret_cast<LqOwnedMmioLookup>(GetProcAddress(module,"lq_test_owned_mmio_api"));
        if(lookup){CHECK(!lookup(0));m_owned=lookup(1);CHECK(m_owned && m_owned->struct_size==sizeof(*m_owned) && m_owned->version==1);
            CHECK(m_owned->irq_current && m_owned->limit_current);
            CHECK(m_owned->irq_current(0,0)==-EPERM && m_owned->limit_current(0)==-EPERM);}
        if(std::getenv("LQEMU_TEST_DOMAIN_FORCE_MMIO_EXIT"))m_owned=nullptr;
        if(std::getenv("LQEMU_TEST_REQUIRE_OWNED_MMIO"))CHECK(m_owned);''')
    body=replace(body,'    bool deadlineCacheEnabled() const {return m_cacheDeadlines;}',
        '    bool ownedEnabled() const {return m_owned!=nullptr;}\n    uint64_t ownedCallbacks() const {return m_ownedCallbacks;}\n    uint64_t ownedLimits() const {return m_ownedLimits;}\n    bool deadlineCacheEnabled() const {return m_cacheDeadlines;}')
    needle='{"deadlineCacheEnabled",domain.deadlineCacheEnabled()}'
    return replace(body,needle,needle+',{"ownedMmioEnabled",domain.ownedEnabled()},{"ownedCallbacksLifetime",domain.ownedCallbacks()},{"ownedLimitsLifetime",domain.ownedLimits()}')


if __name__=='__main__':
    base=Path(__file__).with_name('build_current_irq_benchmark.py');code=base.read_text()
    start=code.index("    bench=compile('benchmark'");end=code.index('    profiled=[]',start)
    code=code[:start]+'''    arm=Path('C:/SourceCode/tools/msys64/ucrt64/bin/arm-none-eabi-gcc.exe');inputs[str(arm.resolve())]=sha(arm)
    env['PATH']=str(arm.parent)+';'+env['PATH']
    original=ROOT/'engine/benchmarks/firmware/stm32/checked_irq.S';inputs[str(original)]=sha(original)
    spin=out/'spin.S';spin.write_bytes(replace(original.read_text(),'    wfi\\n','    nop\\n').encode());artifacts[str(spin)]=sha(spin)
    elf=out/'spin.elf'
    run('spin-firmware',[arm,'-mcpu=cortex-m4','-mthumb','-nostdlib','-DIRQ_HZ=100000','-Wl,--entry=reset','-Wl,--section-start=.text=0x08000000',spin,'-o',elf]);artifacts[str(elf)]=sha(elf)
    own=Path(__file__).with_name('owned_mmio_api.h');inputs[str(own.resolve())]=sha(own)
    bench=compile('domain',ROOT/'engine/tests/core_checked_owner_domain.cpp',transform((ROOT/'engine/tests/core_checked_owner_domain.cpp').read_text()))
'''+code[end:]
    old="template=original if body is not None else ROOT/'core/src/main.cpp'";assert code.count(old)==1
    code=code.replace(old,"template=ROOT/'core/src/main.cpp'")
    old="['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu')]";assert code.count(old)==1
    code=code.replace(old,"['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu'),'/I'+str(ROOT/'engine/integration/qemu-static')]")
    old="variants=[('benchmark',[]),('traced',[trace])]";assert code.count(old)==1
    code=code.replace(old,"variants=[('domain',[])]").replace('privateTraceUnits=1,','ownerDomainExperiment=True,ownedMmioExperiment=True,spinFirmware=str(elf),privateTraceUnits=0,')
    old='inputs={str(f.resolve()):sha(f) for f in (a.core,Path(__file__),';assert code.count(old)==1
    code=code.replace(old,'inputs={str(f.resolve()):sha(f) for f in (a.core,BASE,Path(__file__),')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base,transform=transform,replace=replace))
