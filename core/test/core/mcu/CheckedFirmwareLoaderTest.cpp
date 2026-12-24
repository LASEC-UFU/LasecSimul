// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/CheckedFirmwareLoader.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul::mcu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static uint8_t* at(CheckedFirmware& image,uint32_t address,size_t size){
    for(auto& m:image.memory){const size_t length=m.bytes?m.bytes->size():m.size;
        if(address>=m.base && uint64_t(address)+size<=uint64_t(m.base)+length)
            return (m.bytes?m.bytes->data():static_cast<uint8_t*>(m.host))+(address-m.base);}
    throw std::runtime_error("test address not mapped");
}
int main(int argc,char** argv){
    try{CHECK(argc==2);std::ifstream file{std::filesystem::u8path(argv[1])};nlohmann::json manifest;file>>manifest;unsigned good=0,bad=0;
        for(const auto& test:manifest["cases"]){
            CheckedFirmwareFile options;options.library="this-provider-must-not-load.dll";options.descriptor=std::filesystem::u8path(test.value("descriptor",manifest["descriptor"].get<std::string>()));
            options.firmware=std::filesystem::u8path(test["file"].get<std::string>());const std::string format=test.value("format",std::string{"auto"});
            if(format=="elf")options.format=CheckedFirmwareFile::Format::Elf;else if(format=="bin")options.format=CheckedFirmwareFile::Format::Raw;
            if(test.contains("base"))options.rawBase=test["base"].get<uint32_t>();
            if(test.contains("fileLimit"))options.maximumFileBytes=test["fileLimit"].get<size_t>();
            if(test.contains("memoryLimit"))options.maximumMemoryBytes=test["memoryLimit"].get<uint64_t>();
            bool refused=false;std::string error;
            try{auto image=loadCheckedFirmwareFile(options);
                CHECK(test["valid"].get<bool>());
                if(test.contains("entry"))CHECK(image.entryPoint && *image.entryPoint==test["entry"].get<uint32_t>());
                else CHECK(!image.entryPoint);
                if(test.contains("model")){
                    CHECK(image.model==test["model"].get<std::string>() && image.memory.size()==2);
                    for(const auto& probe:test["probes"]){
                        const auto bytes=probe["bytes"].get<std::vector<uint8_t>>();
                        const auto* actual=at(image,probe["address"].get<uint32_t>(),bytes.size());
                        CHECK(std::equal(bytes.begin(),bytes.end(),actual));
                    }
                }else{
                CHECK(image.model=="cortex-m4f" && image.memory.size()>=3);
                CHECK(at(image,0,8)==at(image,0x08000000,8));
                CHECK(at(image,0,8)[4]==1 && at(image,0x08000100,2)[0]==1);
                CHECK(at(image,0x20000000,8)[7]==0 && at(image,0x1fff0000,1)[0]==255);
                if(test.value("split",false)){
                    CHECK(at(image,0x08000300,4)[0]==0xde && at(image,0x08000300,4)[3]==0xef);
                    CHECK(at(image,0x20000000,4)[0]==0 && at(image,0x20000000,4)[3]==0);
                }
                if(test.value("directRam",false))CHECK(at(image,0x20000000,8)[0]==0xde && at(image,0x20000000,8)[7]==0);
                }
                if(test.contains("dump")){
                    std::ofstream output{std::filesystem::u8path(test["dump"].get<std::string>()),std::ios::binary};CHECK(output);
                    output.write("LQXP1\0\0\0",8);
                    auto u32=[&](uint32_t value){for(unsigned i=0;i<4;++i)output.put(static_cast<char>(value>>(8*i)));};
                    CHECK(image.entryPoint);u32(*image.entryPoint);u32(static_cast<uint32_t>(image.memory.size()));
                    u32(image.model=="esp32-lx6"?1:image.model=="esp32s3-lx7"?2:0);
                    for(const auto& map:image.memory){const uint32_t size=map.bytes?static_cast<uint32_t>(map.bytes->size()):map.size;
                        u32(map.base);u32(size);u32(map.access);output.write(reinterpret_cast<const char*>(at(image,map.base,size)),size);}
                    CHECK(output.good());
                }
                const std::weak_ptr<void> lease=image.memory.front().owner;CHECK(!lease.expired());image.memory.clear();CHECK(lease.expired());++good;
            }catch(const std::runtime_error& e){refused=true;error=e.what();}
            if(refused==test["valid"].get<bool>())throw std::runtime_error(test["file"].get<std::string>()+": "+(refused?error:"unexpectedly accepted"));
            if(refused){CHECK(error.find("checked firmware:")!=std::string::npos);
                if(test.contains("error"))CHECK(error.find(test["error"].get<std::string>())!=std::string::npos);
                ++bad;}
        }
        std::cout<<"Checked firmware files: valid="<<good<<" refused="<<bad<<" aliases=shared splitLma=preserved ram=zero leases=retired dll=not-loaded\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
