/* Checked ABI/lifecycle/Harvard/IRQ/IO tests; no chip/board acceptance.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/cpu_checked.h"
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>
#include <cerrno>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);
struct Bus {
    const LqCpuEngineChecked *api=nullptr;LqCpu *cpu=nullptr,*peer=nullptr;
    unsigned writes=0,reads=0,size=0;uint32_t address=0,value=0;uint64_t cycle=0;
    int reentry=0,closeReentry=0,peerReentry=0,peerStart=0;bool preserved=false;
};
static void write_host(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    auto& b=*static_cast<Bus*>(opaque);++b.writes;b.address=address;b.value=value;b.size=size;b.cycle=cycle;
    uint64_t v=0x1234;b.reentry=b.api->cycles(b.cpu,&v);b.preserved=v==0x1234;
    LqCpu *copy=b.cpu;b.closeReentry=b.api->close(&copy);b.preserved=b.preserved && copy==b.cpu;
    if(b.peer){uint64_t count=71;b.peerReentry=b.api->cycles(b.peer,&count);b.peerStart=b.api->start(b.peer);b.preserved=b.preserved && count==71;}
    result->repeatable=true;result->holds_until=UINT64_MAX;result->exit=false;
}
static uint32_t read_host(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    auto& b=*static_cast<Bus*>(opaque);++b.reads;b.address=address;b.size=size;b.cycle=cycle;
    result->exit=false;return 0x5a;
}
static uint64_t reg(const LqCpuEngineChecked *api,LqCpu *cpu,unsigned index,unsigned width)
{uint64_t value=UINT64_MAX;unsigned bits=0;CHECK(!api->get_reg(cpu,index,&value,&bits) && bits==width);return value;}
static void io_space(Lookup lookup,const std::vector<uint8_t>& descriptor,const char* model){
    const auto* api=lookup("avr-experimental",2);CHECK(api);LqCpu* cpu=nullptr;Bus bus;bus.api=api;LqCpuHost host{&bus,read_host,write_host};
    LqCpuCreateInfo info{2,model,descriptor.data(),descriptor.size()};std::array<uint8_t,32768> flash{};std::vector<uint8_t> ram(std::string(model)=="atmega32u4"?2560:2048);
    CHECK(!api->create(&info,&host,&cpu) && !api->start(cpu));bus.cpu=cpu;CHECK(!api->map(cpu,0,32768,flash.data(),5) && !api->map(cpu,0x800100,uint32_t(ram.size()),ram.data(),3));
    CHECK(api->map(cpu,0x80001f,1,nullptr,3)==-ENOTSUP && api->map(cpu,0x8000ff,2,nullptr,3)==-ENOTSUP);
    for(unsigned a=0x20;a<0x100;a+=2)CHECK(!api->map(cpu,0x800000+a,1,nullptr,1+a%3));
    // A failed overlap must not claim the previously free prefix at 0x21.
    CHECK(api->map(cpu,0x800021,3,nullptr,3)==-EEXIST);
    for(unsigned a=0x21;a<0x100;a+=2)CHECK(!api->map(cpu,0x800000+a,1,nullptr,1+a%3));
    CHECK(api->map(cpu,0x800020,224,nullptr,3)==-EEXIST);
    unsigned accesses=0;
    for(unsigned a=0x20;a<0x100;++a){
        if(a==0x5d || a==0x5e || a==0x5f)continue; // CPU-owned SP/SREG aliases precede MMIO.
        for(unsigned write=0;write<2;++write){
            const unsigned op=(write?0x9200:0x9000)|((write?17:16)<<4);flash[0]=uint8_t(op);flash[1]=uint8_t(op>>8);flash[2]=uint8_t(a);flash[3]=0;
            CHECK(!api->reset(cpu,LQ_RESET_SYSTEM) && !api->set_reg(cpu,17,0x73));bus.reads=bus.writes=0;LqCpuCheckedRun output{};
            const int result=api->run(cpu,2,&output);const bool allowed=((1+a%3)&(write?2:1))!=0;
            if(allowed){CHECK(!result && output.has_stop && output.result.stop==LQ_STOP_EXIT && output.result.cycles==2 && output.result.instructions==1 && output.result.pc==4);
                CHECK(bus.address==0x800000+a && bus.size==1 && (write?bus.writes==1 && !bus.reads && bus.value==0x73:bus.reads==1 && !bus.writes && reg(api,cpu,16,8)==0x5a));
            }else CHECK(result==LQ_CPU_RUN_SERVICE && output.native_service==-ENOTSUP && !output.has_stop && !output.result.cycles && !output.result.instructions && !bus.reads && !bus.writes);
            ++accesses;
        }
    }
    CHECK(!api->close(&cpu) && !cpu);std::cout<<"AVR checked IO: windows=224 accesses="<<accesses<<" permissions=perByte overlap=atomic CPUaliases=excluded\n";
}
static void suite(Lookup lookup,const std::vector<uint8_t>& descriptor,const char *model)
{
    io_space(lookup,descriptor,model);
    const auto *api=lookup("avr-experimental",LQ_CPU_CHECKED_API_VERSION);
    CHECK(api && api->api_version==2 && !api->exclusive_native_runtime && !api->cycles_per_instruction_exact);
    CHECK(!lookup("avr-experimental",1) && !lookup("avr-experimental",3) && !lookup(nullptr,2) && !lookup("avr",2));
    const size_t bytes=std::string(model)=="atmega32u4"?2560:2048;
    std::array<uint8_t,32768> flash;flash.fill(0xff);std::vector<uint8_t> ram(bytes,0xa5),otherRam(bytes,0xcc);
    auto word=[&](unsigned at,unsigned value){flash[2*at]=uint8_t(value);flash[2*at+1]=uint8_t(value>>8);};
    Bus bus;bus.api=api;LqCpuHost host{&bus,read_host,write_host};
    LqCpuCreateInfo info{2,model,descriptor.data(),descriptor.size()};LqCpu *cpu=nullptr;
    CHECK(api->create(nullptr,&host,&cpu)==-EINVAL && !cpu);
    auto badInfo=info;badInfo.api_version=1;CHECK(api->create(&badInfo,&host,&cpu)==-EINVAL && !cpu);
    badInfo=info;badInfo.model="atmega2560";CHECK(api->create(&badInfo,&host,&cpu)==-ENOTSUP && !cpu);
    badInfo=info;badInfo.model=bytes==2560?"atmega328p":"atmega32u4";CHECK(api->create(&badInfo,&host,&cpu)==-ENOTSUP && !cpu);
    badInfo=info;badInfo.descriptor_size=10;CHECK(api->create(&badInfo,&host,&cpu)==-EINVAL && !cpu);
    // Validation consumes/copies the descriptor; caller bytes/host table can retire.
    auto transient=descriptor;info.descriptor=transient.data();CHECK(!api->create(&info,&host,&cpu));
    transient.assign(transient.size(),0);host={};info.descriptor=descriptor.data();bus.cpu=cpu;
    CHECK(!api->request_exit(nullptr) && !api->request_exit(cpu));
    CHECK(api->map(cpu,0,32768,flash.data(),5)==-EBUSY);
    CHECK(!api->start(cpu) && api->start(cpu)==-EALREADY);
    CHECK(api->reset(cpu,LQ_RESET_POWER)==-EBUSY);
    CHECK(api->map(cpu,0,32768,flash.data(),7)==-ENOTSUP);
    CHECK(!api->map(cpu,0,32768,flash.data(),5));
    CHECK(api->map(cpu,0x800100,uint32_t(bytes),flash.data(),3)==-EINVAL);
    CHECK(api->map(cpu,0x800101,uint32_t(bytes),ram.data(),3)==-ENOTSUP);
    CHECK(!api->map(cpu,0x800100,uint32_t(bytes),ram.data(),3));
    CHECK(!api->map(cpu,0x800023,3,nullptr,3));
    CHECK(api->map(cpu,0x800024,1,nullptr,3)==-EEXIST);
    CHECK(api->map(cpu,0x800023,1,nullptr,4)==-ENOTSUP);
    CHECK(api->map(cpu,0xfffffffe,4,nullptr,3)==-EINVAL);
    CHECK(api->reset(cpu,static_cast<LqReset>(99))==-EINVAL);
    word(0,0);word(1,0xe402);word(2,0xcfff);
    CHECK(!api->reset(cpu,LQ_RESET_POWER) && ram[0]==0xa5 && ram.back()==0xa5);
    CHECK(api->map(cpu,0x800028,3,nullptr,3)==-EBUSY);
    LqCpuCheckedRun run{};CHECK(!api->run(cpu,3,&run));
    CHECK(run.has_stop && run.result.stop==LQ_STOP_BUDGET && run.result.cycles==2 && run.result.instructions==2 && run.result.pc==4);
    CHECK(reg(api,cpu,16,8)==0x42 && reg(api,cpu,34,32)==4 && reg(api,cpu,33,16)==0x100+bytes-1);
    CHECK(!api->run(cpu,1,&run) && !run.result.cycles && !run.result.instructions && run.result.pc==4);
    CHECK(!api->run(cpu,2,&run) && run.result.cycles==2 && run.result.instructions==1 && run.result.pc==4);
    CHECK(!api->set_reg(cpu,31,0xaf) && reg(api,cpu,31,8)==0xaf);
    CHECK(api->set_reg(cpu,31,256)==-ERANGE && reg(api,cpu,31,8)==0xaf);
    CHECK(api->set_reg(cpu,34,3)==-ERANGE && reg(api,cpu,34,32)==4);
    CHECK(api->set_reg(cpu,34,32768)==-ERANGE);
    uint64_t value=42;unsigned bits=17;CHECK(api->get_reg(cpu,35,&value,&bits)==-EINVAL && value==42 && bits==17);
    std::memset(&run,0xa5,sizeof(run));const auto marker=run;
    CHECK(api->run(cpu,UINT64_MAX,&run)==-ERANGE && !std::memcmp(&run,&marker,sizeof(run)));
    uint8_t byte=0x61;CHECK(!api->debug_access(cpu,0x800100+uint32_t(bytes)-1,&byte,1,true) && ram.back()==0x61);
    CHECK(api->debug_access(cpu,0x800100+uint32_t(bytes)-1,&byte,2,false)==-ENOTSUP && byte==0x61);
    CHECK(api->debug_access(cpu,0x800023,&byte,1,false)==-ENOTSUP && !bus.reads);
    CHECK(!api->invalidate(cpu,0,2) && api->invalidate(cpu,32767,2)==-EINVAL);
    size_t needed=71;CHECK(api->save(cpu,nullptr,0,&needed)==-ENOTSUP && needed==71);
    CHECK(api->load(cpu,&byte,1)==-ENOTSUP && api->watchpoint(cpu,0,1,1,true)==-ENOTSUP);
    LqCpuIdleResult idle{42,true};CHECK(api->idle(cpu,7,&idle)==-ENOTSUP && idle.cycles==42 && idle.wakeup);
    CHECK(!api->breakpoint(cpu,4,true) && !api->run(cpu,10,&run) && run.result.stop==LQ_STOP_BREAKPOINT && !run.result.cycles);
    CHECK(!api->breakpoint(cpu,4,false) && api->breakpoint(cpu,3,true)==-EINVAL);
    // A second live handle has independent CPU/IRQ/counters and the same readonly code.
    LqCpu *other=nullptr;CHECK(!api->create(&info,nullptr,&other) && !api->start(other));
    CHECK(!api->map(other,0,32768,flash.data(),5) && !api->map(other,0x800100,uint32_t(bytes),otherRam.data(),3));
    CHECK(!api->reset(other,LQ_RESET_POWER) && reg(api,other,16,8)==0 && reg(api,cpu,16,8)==0x42);
    bus.peer=other;
    int wrongCycles=0,wrongClose=0,wrongRun=0,wrongStart=0;bool exitAccepted=false,outputsPreserved=false;
    std::thread wrong([&]{
        uint64_t count=51;LqCpu *copy=cpu;LqCpuCheckedRun output{};output.result.cycles=77;
        wrongCycles=api->cycles(cpu,&count);wrongClose=api->close(&copy);wrongRun=api->run(cpu,1,&output);wrongStart=api->start(cpu);
        outputsPreserved=count==51 && copy==cpu && output.result.cycles==77;exitAccepted=api->request_exit(cpu);
    });wrong.join();
    CHECK(wrongCycles==-EPERM && wrongClose==-EPERM && wrongRun==-EPERM && wrongStart==-EPERM && outputsPreserved && exitAccepted);
    CHECK(!api->run(cpu,0,&run) && run.result.stop==LQ_STOP_EXIT && !run.result.cycles);
    // Yield after each IO despite a large budget and repeatable=false/true hints.
    word(0,0xe007);word(1,0xb905);word(2,0xb115);word(3,0xcfff); // OUT/IN PORTB
    CHECK(!api->reset(cpu,LQ_RESET_SYSTEM));
    CHECK(!api->run(cpu,100,&run) && run.result.stop==LQ_STOP_EXIT && run.result.cycles==2 && run.result.instructions==2 && run.result.pc==4);
    CHECK(bus.writes==1 && bus.address==0x800025 && bus.value==7 && bus.size==1 && bus.cycle==1);
    CHECK(bus.reentry==-EBUSY && bus.closeReentry==-EBUSY && bus.preserved);
    CHECK(bus.peerReentry==-EBUSY && bus.peerStart==-EBUSY);
    CHECK(!api->run(cpu,100,&run) && run.result.stop==LQ_STOP_EXIT && run.result.cycles==1 && run.result.instructions==1 && bus.reads==1 && bus.cycle==2);
    CHECK(reg(api,cpu,17,8)==0x5a);
    CHECK(!api->close(&other) && !other && !api->close(&other));bus.peer=nullptr;
    // Held level is reasserted after RETI and its one-instruction delay.
    word(0,0x9478);word(1,0);word(2,0);word(3,0);word(4,0x9518);
    CHECK(!api->reset(cpu,LQ_RESET_POWER) && !api->set_irq(cpu,1,true));
    CHECK(!api->run(cpu,1,&run) && run.result.instructions==1);
    CHECK(!api->run(cpu,1,&run) && run.result.instructions==1);
    CHECK(!api->run(cpu,4,&run) && !run.result.instructions && run.result.cycles==4 && run.result.pc==8);
    CHECK(reg(api,cpu,33,16)==0x100+bytes-3);
    CHECK(!api->run(cpu,4,&run) && run.result.instructions==1 && run.result.pc==4);
    CHECK(!api->run(cpu,1,&run) && run.result.pc==6);
    CHECK(!api->run(cpu,4,&run) && !run.result.instructions && run.result.pc==8);
    CHECK(!api->set_irq(cpu,1,false) && !api->run(cpu,4,&run) && run.result.pc==6);
    CHECK(api->set_irq(cpu,99,true)==-EINVAL);
    if(bytes==2560)CHECK(api->set_irq(cpu,4,true)==-EINVAL);
    // The unsupported instruction reports all earlier progress, then requires reset.
    word(0,0);word(1,0xffff);CHECK(!api->reset(cpu,LQ_RESET_POWER));
    CHECK(api->run(cpu,100,&run)==LQ_CPU_RUN_SERVICE && !run.has_stop && run.native_service==-ENOTSUP && !run.time_status);
    CHECK(run.result.cycles==1 && run.result.instructions==1 && run.result.pc==2);
    std::memset(&run,0xa5,sizeof(run));const auto failedMarker=run;
    CHECK(api->run(cpu,1,&run)==-EIO && !std::memcmp(&run,&failedMarker,sizeof(run)));
    word(0,0xcfff);CHECK(!api->reset(cpu,LQ_RESET_POWER));
    // An otherwise enormous loop must be interruptible from another thread.
    std::thread requester([&]{std::this_thread::sleep_for(std::chrono::milliseconds(10));exitAccepted=api->request_exit(cpu);});
    const int loopStatus=api->run(cpu,UINT64_C(1)<<40,&run);requester.join();
    CHECK(!loopStatus && exitAccepted && run.result.stop==LQ_STOP_EXIT && run.result.cycles<(UINT64_C(1)<<40));
    CHECK(!api->close(&cpu) && !cpu && !api->close(&cpu));
    // Failed initialization is always closable; repeated sessions need no globals.
    for(unsigned i=0;i<32;++i){CHECK(!api->create(&info,nullptr,&cpu));CHECK(!api->close(&cpu));}
    std::array<std::exception_ptr,2> errors{};
    auto independent=[&](unsigned index){try{
        std::vector<uint8_t> ownRam(bytes,uint8_t(index+1));
        for(unsigned epoch=0;epoch<16;++epoch){
            LqCpu *own=nullptr;CHECK(!api->create(&info,nullptr,&own) && !api->start(own));
            CHECK(!api->map(own,0,32768,flash.data(),5) && !api->map(own,0x800100,uint32_t(bytes),ownRam.data(),3));
            CHECK(!api->reset(own,LQ_RESET_POWER) && !api->set_reg(own,17,index+5));
            LqCpuCheckedRun output{};CHECK(!api->run(own,128,&output));
            CHECK(output.has_stop && output.result.cycles==128 && output.result.instructions==64 && output.result.pc==0);
            CHECK(reg(api,own,17,8)==index+5 && ownRam.front()==index+1 && ownRam.back()==index+1);
            CHECK(!api->close(&own) && !own);
        }
    }catch(...){errors[index]=std::current_exception();}};
    std::thread first(independent,0),second(independent,1);first.join();second.join();
    for(const auto& error:errors)if(error)std::rethrow_exception(error);
}
int main(int argc,char **argv)
{
    try{
        CHECK(argc==3 || argc==4);std::ifstream file(argv[1],std::ios::binary);
        std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(file)),{});CHECK(!descriptor.empty());
        if(argc==3)suite(lq_cpu_engine_checked,descriptor,argv[2]);
        else for(unsigned iteration=0;iteration<3;++iteration){
#ifdef _WIN32
            auto module=LoadLibraryA(argv[3]);CHECK(module);
            const auto symbol=GetProcAddress(module,"lq_cpu_engine_checked");Lookup lookup=nullptr;
            static_assert(sizeof(lookup)==sizeof(symbol));std::memcpy(&lookup,&symbol,sizeof(lookup));CHECK(lookup);
            suite(lookup,descriptor,argv[2]);CHECK(FreeLibrary(module));CHECK(!GetModuleHandleA(argv[3]));
#else
            auto module=dlopen(argv[3],RTLD_NOW|RTLD_LOCAL);CHECK(module);
            auto lookup=reinterpret_cast<Lookup>(dlsym(module,"lq_cpu_engine_checked"));CHECK(lookup);
            suite(lookup,descriptor,argv[2]);CHECK(!dlclose(module));
#endif
        }
        std::cout<<"AVR checked: model="<<argv[2]<<" mode="<<(argc==4?"dll-three-load-close-unload":"static")
                 <<" owner=reentry=exit=harvard=budget=irq-level=io-yield=refusals=passed\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
