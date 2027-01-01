// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/CheckedMemoryStorage.hpp"
#include "simulation/InputDomain.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
using namespace lasecsimul::mcu;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"owned memory line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
template<class F> static void refused(F f){bool failed=false;try{f();}catch(const std::exception&){failed=true;}CHECK(failed);}
namespace lasecsimul::mcu {
struct CheckedMemoryStorageTestAccess {
    static lasecsimul::simulation::AcceptedAccessView view(){
        using View=lasecsimul::simulation::AcceptedAccessView;
        return View(std::make_shared<const std::atomic<View::State>>(View::Accepted));
    }
    static bool bind(CheckedMemoryStorage& storage,const void* runtime,lasecsimul::simulation::AcceptedAccessView access,
                     std::function<bool()> invalidate){return storage.bind(runtime,std::move(access),std::move(invalidate));}
    static bool ready(const CheckedMemoryStorage& storage,const void* runtime){return storage.ready(runtime);}
    static void release(CheckedMemoryStorage& storage,const void* runtime){storage.release(runtime);}
};
}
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
    lasecsimul::simulation::InputDomain domain,foreignDomain;
    const std::array<uint8_t,8> sharedInput={1,2,3,4,5,6,7,8};
    auto shared=CheckedMemoryStorage::copy(0x20000000,sharedInput,3);
    auto first=std::make_shared<lasecsimul::simulation::InputDomain::Producer>(domain.registerProducer(lasecsimul::simulation::InputDomain::Kind::NativeCpu));
    auto second=std::make_shared<lasecsimul::simulation::InputDomain::Producer>(domain.registerProducer(lasecsimul::simulation::InputDomain::Kind::NativeCpu));
    const int ownerA=1,ownerB=2,ownerForeign=3,ownerThread=4;auto view=CheckedMemoryStorageTestAccess::view();
    CHECK(CheckedMemoryStorageTestAccess::bind(*shared,&ownerA,view,[first]{return first->invalidate();}));
    CHECK(CheckedMemoryStorageTestAccess::bind(*shared,&ownerB,view,[second]{return second->invalidate();}));
    CHECK(CheckedMemoryStorageTestAccess::ready(*shared,&ownerA) && CheckedMemoryStorageTestAccess::ready(*shared,&ownerB));
    auto foreign=std::make_shared<lasecsimul::simulation::InputDomain::Producer>(foreignDomain.registerProducer(lasecsimul::simulation::InputDomain::Kind::NativeCpu));
    CHECK(!CheckedMemoryStorageTestAccess::bind(*shared,&ownerForeign,CheckedMemoryStorageTestAccess::view(),[foreign]{return foreign->invalidate();}));
    bool wrongThreadAccepted=true;
    std::thread binder([&]{auto producer=std::make_shared<lasecsimul::simulation::InputDomain::Producer>(domain.registerProducer(lasecsimul::simulation::InputDomain::Kind::NativeCpu));
        wrongThreadAccepted=CheckedMemoryStorageTestAccess::bind(*shared,&ownerThread,view,[producer]{return producer->invalidate();});});binder.join();
    CHECK(!wrongThreadAccepted);
    CheckedMemoryStorageTestAccess::release(*shared,&ownerA);
    CHECK(!CheckedMemoryStorageTestAccess::ready(*shared,&ownerA) && CheckedMemoryStorageTestAccess::ready(*shared,&ownerB));
    CHECK(shared->read(0,0,8)==std::vector<uint8_t>({1,2,3,4,5,6,7,8}));
    CheckedMemoryStorageTestAccess::release(*shared,&ownerB);
    CHECK(!CheckedMemoryStorageTestAccess::ready(*shared,&ownerB));
    std::puts("Owned memory passed: copy=1 ranges=1 permissions=1 sharedSameDomain=1 releaseOneKeepsPeer=1 foreignDomainRefused=1 foreignThreadRefused=1 coldForeignRead=1");
    return 0;
}
