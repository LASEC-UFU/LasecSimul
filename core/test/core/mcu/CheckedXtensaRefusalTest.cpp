// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include "CheckedMcuTestBoard.hpp"
#include "simulation/Scheduler.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul::mcu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int wmain(int argc,wchar_t** argv){
    try{
        CHECK(argc==5);unsigned callbacks=0;
        auto descriptor=readCheckedChipDescriptorFile(argv[2]);
        const std::string model=std::filesystem::path(argv[4]).string();
        CheckedFirmwareFile options;options.library=argv[1];options.descriptor=argv[2];options.firmware=argv[3];
        auto image=loadCheckedFirmwareFile(options);CHECK(image.model==model && image.entryPoint);
        lasecsimul::simulation::Scheduler scheduler(1,[]{return false;});
        auto board=std::make_shared<DeviceState>();board->scheduler=&scheduler;
        McuComponent component(std::make_unique<Adapter>(board),scheduler);
        CHECK(!component.validateCheckedFirmware(image));
        for(bool missing:{false,true}){
            auto invalid=image;if(missing)invalid.entryPoint.reset();else invalid.entryPoint=0;
            bool refused=false;
            try{component.validateCheckedFirmware(invalid);}catch(const std::invalid_argument&){refused=true;}
            CHECK(refused && !component.firmwareRunning() && !board->reads && !board->writes);
        }
        lqemu::CheckedCpuSession session(argv[1],model,descriptor,{
            [&](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{++callbacks;return 0;},
            [&](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){++callbacks;}});
        bool refused=false;
        try{session.start();}catch(const std::runtime_error& error){
            refused=std::string(error.what()).find("incomplete or incompatible v2 table")!=std::string::npos;
        }
        CHECK(refused && session.closed() && !callbacks);
        std::cout<<"XTENSA HOST preflight=1 entryRefusals=2 engine=tcg-xtensa old-arm-table=refused callbacks=0\n";return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
