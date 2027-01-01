"""Profile the current real-model closed owner, leaving throughput clients intact.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import sys
from prepare_compact_frame import replace


def profile(body,stride):
    body=f'#define LQ_OWNED_PROFILE_STRIDE {stride}\n#include "owned_domain_profile.hpp"\n'+body
    for signature,index in (('uint64_t next(uint64_t at) const {',2),('void publish(uint64_t at){',4),('void events(uint64_t until){',5),
            ('uint32_t read(uint32_t a,unsigned size,uint64_t cycle,LqMmioResult& out){',6),('void write(uint32_t a,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult& out){',7),
            ('void finishOwned(uint64_t cycle,LqMmioResult& out){',8),('void advance(uint64_t end){',0)):
        body=replace(body,signature,signature+f'\n        owned_domain_profile::Scope timing({index});')
    body=replace(body,'if(!m_cacheDeadlines || m_deadlineDirty){','if(!m_cacheDeadlines || m_deadlineDirty){owned_domain_profile::Scope scanTiming(3);')
    body=replace(body,'        for(;;){\n            auto due=',
        '        for(;;){owned_domain_profile::Scope loopTiming(1);{owned_domain_profile::Scope floor(18);}\n            auto due=')
    for old,new in (
        ('m_cpu->run(budget,run)','[&]{owned_domain_profile::Scope s(9);return m_cpu->run(budget,run);}()'),
        ('m_cpu->idle(budget,idle)','[&]{owned_domain_profile::Scope s(10);return m_cpu->idle(budget,idle);}()'),
        ('m_cpu->setIrq(irq.line,irq.level)','[&]{owned_domain_profile::Scope s(11);return m_cpu->setIrq(irq.line,irq.level);}()'),
        ('m_owned->irq_current(irq.line,irq.level)','[&]{owned_domain_profile::Scope s(16);return m_owned->irq_current(irq.line,irq.level);}()'),
        ('m_owned->limit_current(last>cycle+1?last-cycle-1:0)','[&]{owned_domain_profile::Scope s(17);return m_owned->limit_current(last>cycle+1?last-cycle-1:0);}()'),
        ('module(a).writeRegisterAt(a,value,at);','{owned_domain_profile::Scope s(14);module(a).writeRegisterAt(a,value,at);}'),
        ('m_modules[i]->onWakeup(due);','{owned_domain_profile::Scope s(15);m_modules[i]->onWakeup(due);}')):
        body=replace(body,old,new)
    for old,index,count in (('m_irqs->sampleCheckedIrqs(',12,2),('m_clocks->prepareClock(',13,2)):
        import re
        pattern=re.escape(old)+r'([^()]*)\)'
        body,n=re.subn(pattern,lambda m:'[&]{owned_domain_profile::Scope s('+str(index)+');return '+m[0]+';}()',body);assert n==count,(old,n)
    return body


if __name__=='__main__':
    stride=67
    if '--domain-stride' in sys.argv:
        i=sys.argv.index('--domain-stride');stride=int(sys.argv[i+1]);del sys.argv[i:i+2]
    assert stride in (61,67)
    owner=Path(__file__).with_name('build_owned_mmio.py');code=owner.read_text()
    marker="\n\nif __name__=='__main__':";assert code.count(marker)==1
    code=code.replace(marker,"\n\nbase_transform=transform\ndef transform(body):return profile(base_transform(body),STRIDE)\n"+marker)
    old="own=Path(__file__).with_name('owned_mmio_api.h');inputs[str(own.resolve())]=sha(own)";assert code.count(old)==1
    code=code.replace(old,old+"\n    profileBuilder=Path("+repr(owner.resolve().as_posix())+");inputs[str(profileBuilder)]=sha(profileBuilder)")
    code=code.replace('ownedMmioExperiment=True,','ownedMmioExperiment=True,diagnosticOnly=True,throughputEvidence=False,domainProfileStride='+str(stride)+',')
    exec(compile(code,str(owner),'exec'),dict(__name__='__main__',__file__=__file__,OWNER=owner,STRIDE=stride,profile=profile))
