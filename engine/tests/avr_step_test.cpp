/* Atomic begin/finish protocol and IRQ/IO boundary tests.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/cpu_step.h"
#include "lqemu/cpu_step_events.h"
#include <thread>
#include <array>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);
using Steps=const LqCpuStepApi*(*)(const char*,uint32_t);
using Events=const LqCpuStepEventsApi*(*)(const char*,uint32_t);
struct Bus {unsigned reads=0,writes=0;uint8_t input=0;uint64_t cycle=0;const LqCpuStepEventsApi* events=nullptr;LqCpu* cpu=nullptr;int receiptReentry=0;bool receiptPreserved=false;};
static uint32_t read_host(void *p,uint32_t,unsigned,uint64_t cycle,LqMmioResult*)
{auto& b=*static_cast<Bus*>(p);++b.reads;b.cycle=cycle;uint32_t value=0x12345678;
 b.receiptReentry=b.events->completed_irq(b.cpu,1,&value);b.receiptPreserved=value==0x12345678;return b.input;}
static void write_host(void *p,uint32_t,uint32_t,unsigned,uint64_t cycle,LqMmioResult*)
{auto& b=*static_cast<Bus*>(p);++b.writes;b.cycle=cycle;}
int main(int argc,char **argv)
{
    try{
        CHECK(argc==3 || argc==4);Lookup lookup=lq_cpu_engine_checked;Steps steps=lq_cpu_step_api;Events events=lq_cpu_step_events_api;
#ifdef _WIN32
        HMODULE module=nullptr;if(argc==4){module=LoadLibraryA(argv[3]);CHECK(module);
            auto symbol=GetProcAddress(module,"lq_cpu_engine_checked");std::memcpy(&lookup,&symbol,sizeof(lookup));
            symbol=GetProcAddress(module,"lq_cpu_step_api");std::memcpy(&steps,&symbol,sizeof(steps));
            symbol=GetProcAddress(module,"lq_cpu_step_events_api");std::memcpy(&events,&symbol,sizeof(events));}
#else
        void *module=nullptr;if(argc==4){module=dlopen(argv[3],RTLD_NOW|RTLD_LOCAL);CHECK(module);
            lookup=reinterpret_cast<Lookup>(dlsym(module,"lq_cpu_engine_checked"));steps=reinterpret_cast<Steps>(dlsym(module,"lq_cpu_step_api"));events=reinterpret_cast<Events>(dlsym(module,"lq_cpu_step_events_api"));}
#endif
        CHECK(lookup && steps);const auto *api=lookup("avr-experimental",2);const auto *phase=steps("avr-experimental",1);
        CHECK(api && phase && phase->struct_size==sizeof(LqCpuStepApi));CHECK(!steps(nullptr,1) && !steps("tcg-arm",1) && !steps("avr-experimental",3));
        const auto* phased=steps("avr-experimental",2);CHECK(phased && phased->api_version==2 && phased->struct_size==sizeof(LqCpuStepApi));
        CHECK(events);const auto* notify=events("avr-experimental",1);CHECK(notify && notify->struct_size==sizeof(LqCpuStepEventsApi));
        CHECK(!events(nullptr,1) && !events("tcg-arm",1) && !events("avr-experimental",2));
        std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(f)),{});CHECK(!descriptor.empty());
        const uint32_t bytes=std::string(argv[2])=="atmega32u4"?2560:2048;
        std::array<uint8_t,32768> flash;flash.fill(0xff);std::vector<uint8_t> ram(bytes,0xa5);Bus bus;
        auto word=[&](unsigned index,unsigned value){flash[2*index]=uint8_t(value);flash[2*index+1]=uint8_t(value>>8);};
        word(0,0xe007);word(1,0x9300);word(2,0x25);word(3,0x9110);word(4,0x23);word(5,0xcfff);
        LqCpuCreateInfo info{2,argv[2],descriptor.data(),descriptor.size()};LqCpuHost host{&bus,read_host,write_host};LqCpu *cpu=nullptr;
        CHECK(!api->create(&info,&host,&cpu) && !api->start(cpu));
        bus.events=notify;bus.cpu=cpu;
        CHECK(!api->map(cpu,0,32768,flash.data(),5) && !api->map(cpu,0x800100,bytes,ram.data(),3));
        CHECK(!api->map(cpu,0x800023,3,nullptr,3) && !api->reset(cpu,LQ_RESET_POWER));
        auto count=[&]{uint64_t n=UINT64_MAX;CHECK(!api->cycles(cpu,&n));return n;};
        auto reg=[&](unsigned index){uint64_t n=UINT64_MAX;unsigned bits=0;CHECK(!api->get_reg(cpu,index,&n,&bits));return n;};
        LqCpuStepPlan plan{};LqCpuCheckedRun run{};
        uint32_t irqLine=0x12345678;
        CHECK(notify->completed_irq(cpu,0,&irqLine)==-EINVAL && irqLine==0x12345678);
        CHECK(notify->completed_irq(cpu,1,&irqLine)==-ENOENT && irqLine==0x12345678);
        auto expectIrq=[&](uint64_t token,uint32_t line){uint32_t actual=0x12345678;CHECK(!notify->completed_irq(cpu,token,&actual) && actual==line);};
        CHECK(!phase->begin(cpu,&plan) && plan.token && plan.cycles==1 && !plan.start_cycles && !plan.pc);
        CHECK(!count() && !reg(16) && !bus.reads && !bus.writes);
        const auto first=plan;LqCpuStepPlan marker;std::memset(&marker,0xa5,sizeof(marker));const auto original=marker;
        CHECK(phase->begin(cpu,&marker)==-EBUSY && !std::memcmp(&marker,&original,sizeof(marker)));
        CHECK(api->run(cpu,1,&run)==-EBUSY && api->reset(cpu,LQ_RESET_SYSTEM)==-EBUSY && api->set_reg(cpu,16,9)==-EBUSY);
        uint8_t byte=0;CHECK(api->debug_access(cpu,0x800100,&byte,1,true)==-EBUSY && !api->debug_access(cpu,0x800100,&byte,1,false) && byte==0xa5);
        CHECK(phase->finish(cpu,plan.token+1,&run)==-EINVAL && !count());
        CHECK(!phase->finish(cpu,plan.token,&run) && run.result.cycles==1 && run.result.instructions==1 && reg(16)==7);
        expectIrq(plan.token,LQ_CPU_STEP_NO_IRQ);expectIrq(plan.token,LQ_CPU_STEP_NO_IRQ);
        int foreign=0;std::thread wrongOwner([&]{uint32_t value=0x12345678;foreign=notify->completed_irq(cpu,plan.token,&value);if(value!=0x12345678)foreign=0;});wrongOwner.join();CHECK(foreign==-EPERM);
        CHECK(phase->finish(cpu,plan.token,&run)==-EINVAL);
        CHECK(!phase->begin(cpu,&plan) && plan.cycles==2 && plan.start_cycles==1 && plan.pc==2 && !bus.writes);
        CHECK(!phase->finish(cpu,plan.token,&run) && run.result.cycles==2 && run.result.stop==LQ_STOP_EXIT && bus.writes==1 && bus.cycle==2);
        bus.input=0x11;CHECK(!phase->begin(cpu,&plan) && plan.cycles==2 && !bus.reads);bus.input=0x5a;
        CHECK(!phase->finish(cpu,plan.token,&run) && run.result.cycles==2 && bus.reads==1 && bus.cycle==4 && reg(17)==0x5a);
        CHECK(bus.receiptReentry==-EBUSY && bus.receiptPreserved);
        CHECK(!phase->begin(cpu,&plan) && plan.cycles==2);const auto canceled=plan;
        CHECK(!phase->cancel(cpu,plan.token) && count()==5 && phase->cancel(cpu,plan.token)==-EINVAL);
        CHECK(!phase->begin(cpu,&plan) && plan.token>canceled.token && api->request_exit(cpu));
        CHECK(!phase->finish(cpu,plan.token,&run) && !run.result.cycles && run.result.stop==LQ_STOP_EXIT && count()==5);
        CHECK(!api->breakpoint(cpu,10,true) && !phase->begin(cpu,&plan) && !plan.cycles);
        CHECK(!phase->finish(cpu,plan.token,&run) && !run.result.cycles && run.result.stop==LQ_STOP_BREAKPOINT);
        CHECK(!api->breakpoint(cpu,10,false) && !api->reset(cpu,LQ_RESET_POWER));
        word(0,0);word(1,0);word(8,0x9518);CHECK(!api->set_reg(cpu,32,0x80));
        CHECK(!phase->begin(cpu,&plan) && plan.cycles==1 && plan.token>first.token);
        CHECK(!api->set_irq(cpu,3,true) && !phase->finish(cpu,plan.token,&run) && run.result.pc==2 && run.result.instructions==1);
        CHECK(!phase->begin(cpu,&plan) && plan.cycles==4 && reg(33)==0x100+bytes-1 && ram.back()==0xa5);
        CHECK(!api->set_irq(cpu,3,false)); // cannot revoke the entry already admitted at begin
        CHECK(!api->set_irq(cpu,1,true)); // higher priority after admission belongs to a later plan
        irqLine=0x12345678;CHECK(notify->completed_irq(cpu,plan.token,&irqLine)==-ENOENT && irqLine==0x12345678);
        CHECK(!phase->finish(cpu,plan.token,&run) && run.result.pc==16 && !run.result.instructions && run.result.cycles==4);
        const auto irqToken=plan.token;expectIrq(irqToken,3);
        CHECK(reg(33)==0x100+bytes-3 && count()==5);
        CHECK(!phase->begin(cpu,&plan) && plan.cycles==4 && !phase->finish(cpu,plan.token,&run) && run.result.pc==2);
        expectIrq(plan.token,LQ_CPU_STEP_NO_IRQ);irqLine=0x12345678;CHECK(notify->completed_irq(cpu,irqToken,&irqLine)==-ENOENT && irqLine==0x12345678);
        CHECK(!phase->begin(cpu,&plan) && plan.cycles==1 && !phase->cancel(cpu,plan.token));
        irqLine=0x12345678;CHECK(notify->completed_irq(cpu,plan.token,&irqLine)==-ENOENT && irqLine==0x12345678);
        CHECK(!api->reset(cpu,LQ_RESET_POWER));CHECK(notify->completed_irq(cpu,irqToken,&irqLine)==-ENOENT && irqLine==0x12345678);
        for(unsigned set=0;set<2;++set)for(unsigned bit=0;bit<8;++bit)for(unsigned taken=0;taken<2;++taken)for(unsigned wide=0;wide<2;++wide){
            CHECK(!api->reset(cpu,LQ_RESET_POWER));word(0,(set?0x9b00:0x9900)|(3<<3)|bit);word(1,wide?0x9200:0xffff);word(2,0x25);
            const unsigned reads=bus.reads,writes=bus.writes;bus.input=uint8_t((taken==set?1:0)<<bit);
            LqCpuStepPlan refused;std::memset(&refused,0xa5,sizeof(refused));const auto preserved=refused;
            CHECK(phase->begin(cpu,&refused)==-ENOTSUP && !std::memcmp(&refused,&preserved,sizeof(refused)) && bus.reads==reads);
            CHECK(!phased->begin(cpu,&plan) && plan.cycles==1 && !plan.start_cycles && !plan.pc && bus.reads==reads);
            CHECK(!phased->finish(cpu,plan.token,&run) && run.result.cycles==1 && run.result.instructions==(taken?0u:1u));
            CHECK(bus.reads==reads+1 && bus.writes==writes && !bus.cycle && reg(34)==(taken?0u:2u));expectIrq(plan.token,LQ_CPU_STEP_NO_IRQ);
            if(taken){
                CHECK(api->set_reg(cpu,34,10)==-EBUSY);uint8_t data=0;CHECK(api->debug_access(cpu,0x800100,&data,1,true)==-EBUSY);
                bus.input^=0xff;CHECK(!api->set_irq(cpu,3,true));
                CHECK(!phased->begin(cpu,&plan) && plan.cycles==1+wide && plan.start_cycles==1 && !plan.pc);
                CHECK(!phased->cancel(cpu,plan.token) && count()==1);
                CHECK(!phased->begin(cpu,&plan) && api->request_exit(cpu));
                CHECK(!phased->finish(cpu,plan.token,&run) && !run.result.cycles && run.result.stop==LQ_STOP_EXIT && count()==1);
                CHECK(!phased->begin(cpu,&plan) && plan.cycles==1+wide);
                CHECK(!phased->finish(cpu,plan.token,&run) && run.result.cycles==1+wide && run.result.instructions==1 && reg(34)==4+2*wide);
                CHECK(bus.reads==reads+1 && bus.writes==writes && count()==2+wide);expectIrq(plan.token,LQ_CPU_STEP_NO_IRQ);
            }
        }
        // An enabled IRQ arriving after the sample waits until skip retirement.
        CHECK(!api->reset(cpu,LQ_RESET_POWER) && !api->set_reg(cpu,32,0x80));word(0,0x9b18);word(1,0x9200);word(2,0x25);bus.input=1;
        CHECK(!phased->begin(cpu,&plan) && !phased->finish(cpu,plan.token,&run) && !run.result.instructions);
        CHECK(!api->set_irq(cpu,3,true) && !phased->begin(cpu,&plan) && plan.cycles==2);
        CHECK(!phased->finish(cpu,plan.token,&run) && run.result.instructions==1 && run.result.pc==6);expectIrq(plan.token,LQ_CPU_STEP_NO_IRQ);
        CHECK(!phased->begin(cpu,&plan) && plan.cycles==4 && !phased->finish(cpu,plan.token,&run) && !run.result.instructions);expectIrq(plan.token,3);
        CHECK(!api->reset(cpu,LQ_RESET_POWER));
        CHECK(!api->set_reg(cpu,32,0x80) && !api->set_reg(cpu,33,0x100) && !api->set_irq(cpu,3,true));
        CHECK(!phase->begin(cpu,&plan) && plan.cycles==4 && phase->finish(cpu,plan.token,&run)==LQ_CPU_RUN_SERVICE);
        CHECK(notify->completed_irq(cpu,plan.token,&irqLine)==-ENOENT && irqLine==0x12345678);
        CHECK(!api->close(&cpu) && !cpu);
#ifdef _WIN32
        if(module){CHECK(FreeLibrary(module));CHECK(!GetModuleHandleA(argv[3]));}
#else
        if(module)CHECK(!dlclose(module));
#endif
        std::cout<<"AVR planned completion: model="<<argv[2]<<" route="<<(argc==4?"dll":"static")
                 <<" begin=pure io=completion-sampled irq=admission-frozen receipt=committed-token cancel=side-effect-free token=monotonic\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
