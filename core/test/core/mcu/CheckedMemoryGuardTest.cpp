// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedMemoryBus.hpp"
#include "simulation/Scheduler.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
using namespace lasecsimul::mcu::lqemu;
using namespace lasecsimul::simulation;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"memory guard line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
template<class F>static void refused(F call){bool denied=false;try{call();}catch(const std::logic_error&){denied=true;}CHECK(denied);}
int main(){try{
    Scheduler scheduler(1,[]{return false;});auto view=scheduler.acceptedAccessView();
    auto producer=scheduler.registerInputProducer(InputDomain::Kind::BorrowedMemory);
    CheckedMemoryBus bus;auto bytes=std::make_shared<std::array<uint8_t,4096>>();
    unsigned guards=0;bus.setAccessGuard([&](bool){++guards;CHECK(producer.invalidate());if(!view.available())throw std::logic_error("private memory");});
    const CheckedMemoryRegion regions[]={{0x20000000,4096,7,bytes->data(),bytes},{0x21000000,4096,5,bytes->data(),bytes}};
    bus.bind(regions);refused([&]{bus.setAccessGuard({});});
    CHECK(bus.write(0x20000000,4,0x12345678)==LQ_MEM_OK);const auto saved=*bytes;
    const auto savedWrites=bus.takeWrites();CHECK(savedWrites.size()==2);
    auto event=Scheduler::makeSettledTimer([&]{
        const auto token=scheduler.guardSpeculation([&]{CHECK(!view.available());});
        (void)scheduler.speculationPoll(token);scheduler.reserveSpeculationAccess(token);
        uint32_t value=0xfeed;refused([&]{(void)bus.read(0x20000000,4,value);});CHECK(value==0xfeed);
        refused([&]{(void)bus.write(0x20000000,4,0);});CHECK(*bytes==saved);
        refused([&]{(void)bus.takeWrites();});refused([&]{bus.guardAccess(true);});
        CHECK(scheduler.speculationPoll(token).cancelled());
    });scheduler.setTimer(event,0,LockstepSync::Soft,1);scheduler.runUntil(0);
    CHECK(view.available() && bus.takeWrites().empty() && *bytes==saved);
    CHECK(bus.write(0x20000004,4,0xaabbccdd)==LQ_MEM_OK && bus.takeWrites().size()==2);
    uint32_t value=0;CHECK(bus.read(0x21000004,4,value)==LQ_MEM_OK && value==0xaabbccdd);
    const auto count=guards;std::thread foreign([&]{CHECK(bus.write(0x20000000,4,0)==LQ_MEM_DENIED);});foreign.join();CHECK(guards==count);
    bus.release();CHECK(!bus.bound());bus.bind(regions);CHECK(bus.write(0x20000000,4,0)==LQ_MEM_OK && guards==count);bus.release();
    std::puts("Memory guard passed: privateRead=denied privateWrite=denied preflight=denied aliases=2 acceptedWrite=1 lifetime=1");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
