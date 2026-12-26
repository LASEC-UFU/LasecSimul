// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedMemoryBus.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"memory inputs line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
class UnsupportedMemory final:public CheckedMemorySource {
    void bindCheckedMemory(std::span<const CheckedMemoryRegion>) override {}
    std::vector<CheckedMemoryRange> takeCheckedMemoryWrites() override {return {};}
    void releaseCheckedMemory() noexcept override {}
};
int main(){
    unsigned scenarios=0,guards=0;CheckedMemoryBus bus;
    CHECK(!bus.inputWindowReady());++scenarios;
    auto bytes=std::make_shared<std::array<uint8_t,4096>>();
    const std::array maps={CheckedMemoryRegion{0x20000000,4096,7,bytes->data(),bytes},
        CheckedMemoryRegion{0x21000000,4096,5,bytes->data(),bytes}};
    {CheckedMemoryBus unguarded;unguarded.bind(maps);CHECK(!unguarded.inputWindowReady());}++scenarios;
    bus.setAccessGuard([&](bool){++guards;});bus.bind(maps);
    for(unsigned i=0;i<1000;++i)CHECK(bus.inputWindowReady());CHECK(!guards);++scenarios;
    CHECK(bus.write(0x20000000,4,0x12345678)==LQ_MEM_OK);CHECK(guards==1 && !bus.inputWindowReady());++scenarios;
    const auto saved=*bytes;uint32_t value=0;
    for(unsigned i=0;i<1000;++i)CHECK(!bus.inputWindowReady());CHECK(guards==1 && *bytes==saved);++scenarios;
    CHECK(bus.read(0x21000000,4,value)==LQ_MEM_OK && value==0x12345678);
    CHECK(guards==2 && !bus.inputWindowReady());++scenarios;
    const auto writes=bus.takeWrites();CHECK(writes.size()==2 && writes[0].address==0x20000000 && writes[1].address==0x21000000);
    CHECK(writes[0].size==4 && writes[1].size==4 && guards==3 && bus.inputWindowReady());++scenarios;
    std::thread foreign([&]{CHECK(!bus.inputWindowReady());});foreign.join();CHECK(guards==3 && *bytes==saved);++scenarios;
    bus.release();CHECK(!bus.inputWindowReady());++scenarios;
    UnsupportedMemory unsupported;CHECK(!unsupported.checkedMemoryInputReady());++scenarios;
    std::printf("Memory inputs passed: scenarios=%u pureQueries=2000 aliases=2 foreignRefused=1 pendingWritesRefused=1 unsupportedUnknown=1\n",scenarios);
    return 0;
}
