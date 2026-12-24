// SPDX-License-Identifier: GPL-3.0-or-later
#include "plugins/CrashGuard.hpp"
#include "platform/WindowsThreadHandle.hpp"
#include <atomic>
#include <iostream>
#include <stdexcept>
#include <thread>
using lasecsimul::plugins::CrashGuard;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
namespace {
volatile unsigned char* inaccessible=nullptr;
void fault(){const volatile auto byte=*inaccessible;(void)byte;}
struct Cleanup {int* count;~Cleanup(){++*count;}};
}
int main(int argc,char** argv){
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    inaccessible=static_cast<volatile unsigned char*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_NOACCESS));
    if(!inaccessible)return 2;
    if(argc==2 && std::string(argv[1])=="--outside"){
        CrashGuard::call("before-outside",[]{});fault();return 3;
    }
    try{
        int count=0;CHECK(CrashGuard::call("normal",[&]{++count;}));CHECK(count==1);
        CHECK(!CrashGuard::call("actual-noaccess",fault));
        const std::function<void()> erased=fault;CHECK(!CrashGuard::call("erased",erased));
        int cleaned=0;
        CHECK(!CrashGuard::call("cpp",[&]{Cleanup cleanup{&cleaned};throw std::runtime_error("guest");}));
        CHECK(cleaned==1);
        bool innerReturned=false;
        CHECK(!CrashGuard::call("outer",[&]{
            CHECK(!CrashGuard::call("inner",fault));innerReturned=true;fault();
        }));CHECK(innerReturned);
        CHECK(!CrashGuard::call("illegal",[]{RaiseException(EXCEPTION_ILLEGAL_INSTRUCTION,0,0,nullptr);}));
        CHECK(!CrashGuard::call("divide",[]{RaiseException(EXCEPTION_INT_DIVIDE_BY_ZERO,0,0,nullptr);}));
        std::atomic<unsigned> caught{0};
        auto thread=[&]{for(unsigned i=0;i<64;++i){if(!CrashGuard::call("thread",fault))++caught;}};
        std::thread first(thread),second(thread);first.join();second.join();CHECK(caught==128);
        for(unsigned i=0;i<4096;++i)CHECK(CrashGuard::call("after-fault",[&]{++count;}));
        CHECK(count==4097);
        HANDLE release=CreateEventW(nullptr,TRUE,FALSE,nullptr);CHECK(release);
        std::atomic<DWORD> id{0};
        std::thread waiting([&]{id=GetCurrentThreadId();WaitForSingleObject(release,INFINITE);});
        while(!id.load())std::this_thread::yield();
        auto handle=lasecsimul::platform::windowsThreadHandle(waiting);
        const bool live=handle && GetThreadId(handle)==id.load() && WaitForSingleObject(handle,0)==WAIT_TIMEOUT;
        SetEvent(release);const bool exited=WaitForSingleObject(handle,2000)==WAIT_OBJECT_0;
        waiting.join();CloseHandle(release);CHECK(live && exited);
        VirtualFree(const_cast<unsigned char*>(inaccessible),0,MEM_RELEASE);
        std::cout<<"WINDOWS CRASH GUARD actualAV=contained erased=contained cpp=unwound nested=restored threads=128 normal=4097 native-handle=exact\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
