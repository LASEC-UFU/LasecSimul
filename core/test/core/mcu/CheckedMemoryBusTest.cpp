// SPDX-License-Identifier: GPL-3.0-or-later
#undef NDEBUG
#include "mcu/lqemu/CheckedMemoryBus.hpp"
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
int main(){
    CheckedMemoryBus bus;auto data=std::make_shared<std::array<uint8_t,8192>>();std::weak_ptr<void> lease=data;
    std::array<CheckedMemoryRegion,3> regions={CheckedMemoryRegion{0x20000000,4096,7,data->data(),data},CheckedMemoryRegion{0x21000000,4096,5,data->data(),data},CheckedMemoryRegion{0x22000000,4096,5,data->data()+2,data}};
    bus.bind(regions);uint32_t value=123;
    assert(bus.write(0x20000000,4,0x78563412)==LQ_MEM_OK);
    assert(bus.read(0x21000000,4,value)==LQ_MEM_OK && value==0x78563412);
    assert(bus.read(0x22000000,2,value)==LQ_MEM_OK && value==0x7856);
    assert((*data)[0]==0x12 && (*data)[3]==0x78);
    assert(bus.write(0x20000004,2,0xabcd)==LQ_MEM_OK && bus.write(0x20000003,1,0xfe)==LQ_MEM_OK);
    assert(bus.write(0x20000010,1,0x99)==LQ_MEM_OK);
    auto writes=bus.takeWrites();assert(writes.size()==6 && writes[0].address==0x20000000 && writes[0].size==6 && writes[1].address==0x21000000 && writes[1].size==6 && writes[2].address==0x22000000 && writes[2].size==4 && writes[3].address==0x20000010 && writes[4].address==0x21000010 && writes[5].address==0x2200000e);
    const auto previous=*data;
    assert(bus.write(0x21000000,4,0)==LQ_MEM_DENIED);
    assert(bus.write(0x20000001,4,0)==LQ_MEM_ALIGNMENT);
    assert(bus.write(0x20000000,3,0)==LQ_MEM_ARGUMENT);
    assert(bus.write(0xffffffff,1,0)==LQ_MEM_UNMAPPED);
    value=123;assert(bus.read(0x20001000,4,value)==LQ_MEM_UNMAPPED && value==123);
    assert(bus.read(0x20000001,4,value)==LQ_MEM_ALIGNMENT && value==123);
    assert(bus.read(0x20000001,2,value)==LQ_MEM_ALIGNMENT && value==123);
    assert(bus.read(0x20000000,3,value)==LQ_MEM_ARGUMENT && value==123);
    assert(bus.read(0x20000000,0,value)==LQ_MEM_ARGUMENT && value==123);
    assert(*data==previous && bus.takeWrites().empty());
    std::thread foreign([&]{uint32_t untouched=321;assert(bus.read(0x20000000,4,untouched)==LQ_MEM_DENIED && untouched==321);assert(bus.write(0x20000000,4,0)==LQ_MEM_DENIED);});foreign.join();
    assert(*data==previous);
    bool refused=false;try{bus.bind(regions);}catch(const std::invalid_argument&){refused=true;}assert(refused && bus.bound());
    regions={};data.reset();assert(!lease.expired());bus.release();assert(lease.expired() && !bus.bound());
    value=123;assert(bus.read(0x20000000,4,value)==LQ_MEM_UNMAPPED && value==123 && bus.takeWrites().empty());
    data=std::make_shared<std::array<uint8_t,8192>>();regions={CheckedMemoryRegion{0x20000000,4096,7,data->data(),data},CheckedMemoryRegion{0x20000000,4096,7,data->data(),data},CheckedMemoryRegion{0x22000000,4096,5,data->data()+2,data}};
    refused=false;try{bus.bind(regions);}catch(const std::invalid_argument&){refused=true;}assert(refused && !bus.bound());
    regions[1].base=0x21000000;bus.bind(regions);bus.release();
    std::cout<<"Checked memory bus: shared=1 littleEndian=1 aliases=1 permissions=1 alignment=1 owner=1 coalesced=1 bindRollback=1 retirement=1\n";
}
