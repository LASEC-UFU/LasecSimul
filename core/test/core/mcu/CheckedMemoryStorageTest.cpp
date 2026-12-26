// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/CheckedMemoryStorage.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
using namespace lasecsimul::mcu;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"owned memory line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
template<class F> static void refused(F f){bool failed=false;try{f();}catch(const std::exception&){failed=true;}CHECK(failed);}
int main(){
    std::array<uint8_t,8> original={1,2,3,4,5,6,7,8};auto storage=CheckedMemoryStorage::copy(0x20000000,original,3);
    CHECK(storage->regions()==1);const auto info=storage->info(0);CHECK(info.base==0x20000000 && info.size==8 && info.access==3);
    original.fill(0xee);CHECK(storage->read(0,0,8)==std::vector<uint8_t>({1,2,3,4,5,6,7,8}));
    auto observed=storage->read(0,2,4);observed[0]=99;CHECK(storage->read(0,2,4)==std::vector<uint8_t>({3,4,5,6}));
    CHECK(storage->read(0,8,0).empty());
    refused([&]{storage->read(0,8,1);});refused([&]{storage->read(0,UINT32_MAX,1);});refused([&]{storage->read(1,0,1);});
    refused([&]{CheckedMemoryStorage::copy(UINT32_MAX,original,3);});
    refused([&]{CheckedMemoryStorage::copy(0,original,0);});refused([&]{CheckedMemoryStorage::copy(0,original,8);});
    refused([&]{CheckedMemoryStorage::copy(0,std::span<const uint8_t>{},3);});
    auto executeOnly=CheckedMemoryStorage::copy(0,original,4);refused([&]{executeOnly->read(0,0,1);});
    std::thread reader([&]{CHECK(storage->read(0,0,2)==std::vector<uint8_t>({1,2}));});reader.join();
    std::puts("Owned memory copy passed: independentInput=1 independentOutput=1 ranges=1 permissions=1 coldForeignRead=1 rawViewsExposed=0");
    return 0;
}
