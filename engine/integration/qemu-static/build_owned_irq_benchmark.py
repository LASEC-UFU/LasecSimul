"""Build the existing IRQ client with managed storage and owner-marshaled reads.
Reuse its verified Main linker/trace procedure without changing frozen clients.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path

BASE=Path(__file__).with_name('build_current_irq_benchmark.py')


def managed_benchmark(body):
    def change(old,new):
        nonlocal body
        assert body.count(old)==1,old
        body=body.replace(old,new)
    body='#include "mcu/CheckedMemoryStorage.hpp"\n'+body
    change('auto image=mcu::loadCheckedFirmwareFile(file);','file.managedMemory=true;auto image=mcu::loadCheckedFirmwareFile(file);')
    change('    uint8_t* ram=nullptr;size_t ramSize=0;for(const auto& region:image.memory)if(region.base==0x20000000){ram=static_cast<uint8_t*>(region.host);ramSize=region.size;}CHECK(ram && ramSize>=8);',
           '    std::shared_ptr<mcu::CheckedMemoryStorage> owned;uint32_t part=0;size_t ramSize=0;for(const auto& region:image.memory)if(region.base==0x20000000){CHECK(region.managed && !region.host && !region.owner && !region.bytes);owned=region.managed;part=region.managedRegion;ramSize=region.size;}CHECK(owned && ramSize>=8);')
    change('    auto word=[&](unsigned index){uint32_t value;std::memcpy(&value,ram+4*index,4);return value;};','')
    change('scheduler.pause();scheduler.start();','''scheduler.pause();scheduler.start();
    auto word=[&](unsigned index){uint32_t value=0;const auto read=[&]{const auto bytes=owned->read(part,4*index,4);std::memcpy(&value,bytes.data(),4);};
        if(scheduler.isCurrentThreadWorker())read();else scheduler.submitOwnerTask(read).get();return value;};''')
    change('warmRam.assign(ram,ram+ramSize);','warmRam=owned->read(part,0,ramSize);')
    change('endRam.assign(ram,ram+ramSize);','endRam=owned->read(part,0,ramSize);')
    change('nlohmann::json{{"passed",true},{"backend",','nlohmann::json{{"passed",true},{"managedStorage",true},{"backend",')
    return body


if __name__=='__main__':
    code=BASE.read_text(encoding='utf-8')
    changes=[
        ("template=original if body is not None else ROOT/'core/src/main.cpp'",
         "template=original if body is not None and original!=ROOT/'engine/tests/core_checked_irq_bench.cpp' else ROOT/'core/src/main.cpp'"),
        ("bench=compile('benchmark',ROOT/'engine/tests/core_checked_irq_bench.cpp')",
         "bench=compile('benchmark',ROOT/'engine/tests/core_checked_irq_bench.cpp',managed_benchmark((ROOT/'engine/tests/core_checked_irq_bench.cpp').read_text(encoding='utf-8')))"),
        ('env=vc_environment();commands=[];artifacts={}',
         'inputs[str(BASE.resolve())]=sha(BASE);env=vc_environment();commands=[];artifacts={}'),
        ('currentCoreObjectGraph=True,productObjectsRebuilt=0',
         'currentCoreObjectGraph=True,managedStorage=True,productObjectsRebuilt=0')]
    for old,new in changes:
        assert code.count(old)==1,old
        code=code.replace(old,new)
    exec(compile(code,str(BASE),'exec'),dict(__name__='__main__',__file__=__file__,BASE=BASE,managed_benchmark=managed_benchmark))
