/* Real Core cold loader -> checked AVR API -> own CRT/GPIO fixtures.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "mcu/CheckedFirmwareLoader.hpp"
#include "lqemu/cpu_checked.h"
extern "C" {
#include "gpio.h"
}
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <cerrno>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
using namespace lasecsimul::mcu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
using Lookup=const LqCpuEngineChecked*(*)(const char*,uint32_t);
struct Trace {
    LqAvrGpio gpio{};unsigned count=0,reads=0;int error=0;
    std::array<uint32_t,3> addresses{},values{};std::array<uint64_t,3> cycles{};
};
static uint32_t read_host(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult*)
{
    auto& t=*static_cast<Trace*>(opaque);uint8_t value=0;++t.reads;
    if(size!=1 || address<0x800000 || address>=0x800100)t.error=-EINVAL;
    else t.error=lq_avr_gpio_read(&t.gpio,uint16_t(address-0x800000),cycle,&value);
    return value;
}
static void write_host(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult*)
{
    auto& t=*static_cast<Trace*>(opaque);
    if(size!=1 || address<0x800000 || address>=0x800100 || value>255 || t.count>=3){t.error=-EINVAL;return;}
    t.error=lq_avr_gpio_write(&t.gpio,uint16_t(address-0x800000),uint8_t(value),cycle);
    t.addresses[t.count]=address;t.values[t.count]=value;t.cycles[t.count]=cycle;++t.count;
}
int main(int argc,char **argv)
{
    try{
        CHECK(argc==5 || argc==6);const bool gpio=std::string(argv[4])=="gpio",logic=std::string(argv[4])=="logic",
            indirect=std::string(argv[4])=="indirect";
        CHECK(gpio || logic || indirect || std::string(argv[4])=="crt");
        Lookup lookup=lq_cpu_engine_checked;
#ifdef _WIN32
        HMODULE module=nullptr;
        if(argc==6){module=LoadLibraryA(argv[5]);CHECK(module);const auto symbol=GetProcAddress(module,"lq_cpu_engine_checked");
            static_assert(sizeof(lookup)==sizeof(symbol));std::memcpy(&lookup,&symbol,sizeof(lookup));}
#else
        void *module=nullptr;
        if(argc==6){module=dlopen(argv[5],RTLD_NOW|RTLD_LOCAL);CHECK(module);lookup=reinterpret_cast<Lookup>(dlsym(module,"lq_cpu_engine_checked"));}
#endif
        CHECK(lookup);const auto *api=lookup("avr-experimental",2);CHECK(api);
        CheckedFirmwareFile options;options.library=argc==6?argv[5]:"static-experiment";options.descriptor=argv[1];options.firmware=argv[2];
        auto image=loadCheckedFirmwareFile(options);CHECK(image.model==argv[3] && image.memory.size()==2);
        uint8_t *flash=nullptr,*ram=nullptr;uint32_t ramSize=0;
        for(auto& map:image.memory){if(map.base==0)flash=static_cast<uint8_t*>(map.host);else if(map.base==0x800100){ram=static_cast<uint8_t*>(map.host);ramSize=map.size;}}
        CHECK(flash && ram);LqCpuCreateInfo info{2,image.model.c_str(),image.descriptor.data(),image.descriptor.size()};
        Trace trace;LqCpuHost host{&trace,read_host,write_host};LqCpu *cpu=nullptr;
        CHECK(!api->create(&info,&host,&cpu) && !api->start(cpu));
        for(auto& map:image.memory)CHECK(!api->map(cpu,map.base,map.size,map.host,map.access));
        if(gpio || logic)CHECK(!api->map(cpu,0x800023,0x0f,nullptr,3));
        unsigned runs=0;uint64_t logicCycles=0,logicInstructions=0;
        for(unsigned input=0;input<(gpio?1u:256u);++input)for(unsigned quantum=1;quantum<=19;++quantum){
            std::memset(ram,0xa5,ramSize);ram[16]=uint8_t(input);trace={};CHECK(!lq_avr_gpio_init(&trace.gpio,argv[3]));
            if(logic)ram[17]=uint8_t(input*73+19);
            if(indirect)for(unsigned i=0;i<8;++i)ram[9+i]=uint8_t(input+i*17);
            CHECK(!api->reset(cpu,LQ_RESET_POWER) && !api->set_reg(cpu,1,0xa5));
            uint64_t pending=0,cycles=0,instructions=0;unsigned turns=0,yields=0;LqCpuCheckedRun out{};int status;
            do{
                pending+=quantum;status=api->run(cpu,pending,&out);CHECK(status>=0 && !out.time_status && out.result.cycles<=pending);
                pending-=out.result.cycles;cycles+=out.result.cycles;instructions+=out.result.instructions;
                CHECK(!trace.error && ++turns<5000);
                if(!status){CHECK(out.has_stop && (out.result.stop==LQ_STOP_BUDGET || out.result.stop==LQ_STOP_EXIT));
                    if(out.result.stop==LQ_STOP_EXIT){++yields;CHECK(yields==trace.count);}}
            }while(!status);
            CHECK(status==LQ_CPU_RUN_SERVICE && !out.has_stop && out.native_service==-ENOTSUP);
            CHECK(out.result.pc<32767 && flash[out.result.pc]==0xff && flash[out.result.pc+1]==0xff);
            uint64_t value=0,count=0;unsigned bits=0;CHECK(!api->cycles(cpu,&count) && count==cycles);
            CHECK(!api->get_reg(cpu,1,&value,&bits) && bits==8 && !value);
            if(gpio){
                CHECK(cycles==17 && instructions==12 && trace.count==3 && yields==3 && !trace.reads);
                CHECK((trace.addresses==std::array<uint32_t,3>({0x800024,0x800025,0x800025})));
                CHECK((trace.values==std::array<uint32_t,3>({32,32,0})));
                CHECK((trace.cycles==std::array<uint64_t,3>({14,15,16})));
                CHECK(trace.gpio.ddr[0]==32 && !trace.gpio.port[0]);
            }else if(logic){
                const unsigned a=input^0xa5,b=uint8_t(input*73+19)^0x3c;
                const std::array<uint8_t,7> expected{uint8_t(a&b),uint8_t(a|b),uint8_t(a^b),uint8_t(a&0x5a),uint8_t(a|0xa5),uint8_t(255-a),uint8_t((a%16)*16+a/16)};
                CHECK(ram[0]==0xa5 && ram[1]==0x3c && !std::memcmp(ram+2,expected.data(),expected.size()));
                CHECK(trace.count==2 && yields==2 && !trace.reads && cycles<1000 && instructions>30);
                CHECK((trace.addresses==std::array<uint32_t,3>{0x800024,0x800025,0}));
                CHECK((trace.values==std::array<uint32_t,3>{32,expected[6],0}));
                CHECK(trace.cycles[0]<trace.cycles[1] && trace.cycles[1]<cycles);
                CHECK(trace.gpio.ddr[0]==32 && trace.gpio.port[0]==expected[6]);
                CHECK(ram[16]==input && ram[17]==uint8_t(input*73+19));
                if(!runs){logicCycles=cycles;logicInstructions=instructions;}
                CHECK(cycles==logicCycles && instructions==logicInstructions);
            }else if(indirect){
                for(unsigned i=0;i<8;++i){CHECK(ram[i]==uint8_t(uint8_t(input+i*17)^0x5a));CHECK(ram[9+i]==uint8_t(input+i*17));}
                CHECK(ram[8]==uint8_t(input+uint8_t(input+17)+uint8_t(input+34)));
                CHECK(!trace.count && !trace.reads && !yields && cycles<1000 && instructions>100);
                CHECK(!api->get_reg(cpu,33,&value,&bits) && bits==16 && value==0x100+ramSize-3);
                for(unsigned i=17;i<ramSize-80;++i)CHECK(ram[i]==0xa5);
                if(!runs){logicCycles=cycles;logicInstructions=instructions;}
                CHECK(cycles==logicCycles && instructions==logicInstructions);
            }else{
                const unsigned n=input?input:256,expected=3+n*(n+1)/2;
                CHECK(cycles==4*n+63 && instructions==3*n+43 && ram[17]==uint8_t(expected));
                CHECK(ram[0]==3 && !ram[1] && !ram[2] && ram[16]==input && !trace.count && !trace.reads);
                CHECK(!api->get_reg(cpu,33,&value,&bits) && bits==16 && value==0x100+ramSize-3);
                for(unsigned i=3;i<ramSize-2;++i)if(i!=16 && i!=17)CHECK(ram[i]==0xa5);
            }
            ++runs;
        }
        CHECK(!api->close(&cpu) && !cpu);
#ifdef _WIN32
        if(module){CHECK(FreeLibrary(module));CHECK(!GetModuleHandleA(argv[5]));}
#else
        if(module)CHECK(!dlclose(module));
#endif
        std::cout<<"Core ELF -> checked AVR: model="<<argv[3]<<" payload="<<argv[4]<<" route="<<(argc==6?"dll":"static")
                 <<" runs="<<runs<<" outputs=cycles=instructions=io-frontiers=verified\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
