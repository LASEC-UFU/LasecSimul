// Recovery and capability publication at the real service host boundary.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuService.hpp"
#include <windows.h>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <cwchar>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error(std::string("check failed: ")+#x);}while(0)
int wmain(int argc,wchar_t **argv)
{
    try {
        CHECK(argc==5);const unsigned mode=std::wcstoul(argv[3],nullptr,10),cores=std::wcstoul(argv[4],nullptr,10);
        const std::filesystem::path fixture=argv[1],target=argv[2];
        std::vector<CheckedCpuService::Core> profiles;
        for(unsigned i=0;i<cores;++i)profiles.push_back({"cortex-m4f",{1,2,3,4},cores==1});
        CheckedCpuService service(target,std::move(profiles));
        auto unavailable=[&] {
            LqCpuServiceTimeSample sample;std::memset(&sample,0x5a,sizeof(sample));const auto before=sample;
            CHECK(service.sampleTime(0,sample)==-EBUSY && !std::memcmp(&sample,&before,sizeof(sample)));
            int foreign=0;std::thread t([&]{foreign=service.start();});t.join();CHECK(foreign==-EPERM);
        };
        if(mode==0) {
            CHECK(!std::filesystem::exists(target));bool refused=false;
            try{service.start();}catch(const std::runtime_error& e){refused=std::string(e.what()).find("library load failed")!=std::string::npos;}
            CHECK(refused && service.closed() && !service.flags() && !service.supportsClock());unavailable();
            CHECK(service.close()==0);std::filesystem::copy_file(fixture,target);
        }
        auto module=LoadLibraryExW(target.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if(!module)throw std::runtime_error("fixture load failed: "+std::to_string(GetLastError()));
        auto configure=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(module,"service_fixture_mode"));
        auto count=reinterpret_cast<unsigned(*)(unsigned)>(GetProcAddress(module,"service_fixture_count"));CHECK(configure && count);configure(mode);
        if(mode>=1 && mode<=6) {
            bool refused=false;try{service.start();}catch(const std::runtime_error&){refused=true;}
            CHECK(refused && service.closed() && !service.flags() && !service.supportsClock());CHECK(!count(0) && !count(1));unavailable();
            CHECK(service.close()==0);configure(0);
        } else if(mode>=7) {
            CHECK(service.start()==-EAGAIN);CHECK(count(0)==1 && count(1)==(mode==8?1u:0u));
            CHECK(service.closed()==(mode==7));unavailable();
        }
        CHECK(service.start()==0);CHECK(service.start()==-EALREADY);CHECK(!service.closed());
        CHECK(count(0)==(mode==7?2u:1u) && count(1)==(mode==8?2u:1u));
        CHECK(service.supportsClock()==(cores==1));
        LqCpuServiceTimeSample sample{};CHECK(service.sampleTime(0,sample)==0 && sample.generation==123);
        CHECK(service.close()==-EAGAIN && !service.closed());CHECK(service.close()==0 && service.closed());
        CHECK(service.close()==0 && service.start()==-EBUSY && count(2)==2);
        std::cout<<"SERVICE_HOST_RECOVERY mode="<<mode<<" cores="<<cores<<" recovered=1 ownerPreserved=1 outputsPreserved=1 partialCapabilities=0 creates="<<count(0)<<" starts="<<count(1)<<" closeRetried=1\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
