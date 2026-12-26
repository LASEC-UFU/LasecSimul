// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/CheckedFirmwareLoader.hpp"
#include "mcu/CheckedMemoryStorage.hpp"
#include "lqemu/chip_cpu.h"
extern "C" {
#include "lqemu/chip_memory.h"
}
#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
namespace lasecsimul::mcu {
namespace {
using Bytes=std::vector<uint8_t>;
[[noreturn]] void bad(const char* why){throw std::runtime_error(std::string("checked firmware: ")+why);}
Bytes read(const std::filesystem::path& path,size_t maximum){
    std::ifstream file(path,std::ios::binary|std::ios::ate);if(!file)bad("cannot open input file");
    const auto end=file.tellg();if(end<=0 || static_cast<uint64_t>(end)>maximum)bad("input size exceeds profile limit or is empty");
    Bytes data(static_cast<size_t>(end));file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(data.data()),static_cast<std::streamsize>(data.size())))bad("short input read");return data;
}
uint32_t word(const Bytes& b,size_t p,unsigned n=4){
    if(p>b.size() || n>b.size()-p)bad("truncated ELF");uint32_t v=0;
    for(unsigned i=0;i<n;++i)v|=static_cast<uint32_t>(b[p+i])<<(8*i);return v;
}
uint32_t word(const void* p){const auto* b=static_cast<const uint8_t*>(p);return b[0]|uint32_t(b[1])<<8|uint32_t(b[2])<<16|uint32_t(b[3])<<24;}
const LqChipMemoryRegion* region(LqChipMemory* memory,uint32_t base,uint32_t size,unsigned access=0){
    if(!size || uint64_t(base)+size>uint64_t(UINT32_MAX)+1)bad("address range overflows");
    for(uint32_t i=0;i<lq_chip_memory_count(memory);++i){const auto* r=lq_chip_memory_region(memory,i);
        if(base>=r->base && uint64_t(base)+size<=uint64_t(r->base)+r->size && (r->access&access)==access)return r;}
    bad("range is outside descriptor storage/permissions");
}
void* pointer(const LqChipMemoryRegion* r,uint32_t base){return static_cast<uint8_t*>(r->host)+(base-r->base);}
struct Segment {uint32_t address,size;const uint8_t* file;uint32_t fileSize;uint32_t vma,memSize,flags;};
}
std::vector<uint8_t> readCheckedChipDescriptorFile(const std::filesystem::path& path){
    auto bytes=read(path,16u*1024*1024);LqChipCpuConfig cpu{};
    if(!lq_chip_cpu_config(bytes.data(),bytes.size(),&cpu))bad("unsupported or invalid CPU descriptor");
    return bytes;
}
CheckedFirmware loadCheckedFirmwareFile(const CheckedFirmwareFile& options){
    CheckedFirmware image;image.library=options.library;
    if(image.library.empty() || !options.maximumMemoryBytes)bad("missing library or memory budget");
    image.descriptor=read(options.descriptor,16u*1024*1024);
    LqChipView view{};LqChipCpuConfig cpu{};
    if(!lq_chip_open(&view,image.descriptor.data(),image.descriptor.size()) ||
       !lq_chip_cpu_config(image.descriptor.data(),image.descriptor.size(),&cpu))bad("unsupported or invalid CPU descriptor");
    const bool avr=std::string(cpu.model)=="atmega328p" || std::string(cpu.model)=="atmega32u4";
    const bool xtensa=std::string(cpu.model)=="esp32-lx6" || std::string(cpu.model)=="esp32s3-lx7";
    const bool m3=std::string(cpu.model)=="cortex-m3";
    if(xtensa && !lq_chip_cpu_xtensa_config(image.descriptor.data(),image.descriptor.size(),&cpu))bad("unsupported Xtensa CPU descriptor");
    if(m3 && (cpu.format!=3 || std::string(cpu.architecture)!="armv7m" || !cpu.reset_hz ||
              cpu.priority_bits<3 || cpu.priority_bits>8 || cpu.external_irqs>496))bad("unsupported Cortex-M3 CPU descriptor");
    if(!avr && !xtensa && !m3 && std::string(cpu.model)!="cortex-m4f")bad("unsupported or invalid CPU descriptor");
    if(avr){
        const bool u4=std::string(cpu.model)=="atmega32u4";unsigned flash=0,ram=0;
        if(cpu.format!=3 || std::string(cpu.architecture)!="avre" || cpu.reset_hz!=16000000 || cpu.external_irqs!=(u4?42u:25u) || cpu.priority_bits || lq_chip_count(&view,LQ_CHIP_MEMORY)!=2)
            bad("unsupported AVR CPU storage profile");
        for(uint32_t i=0;i<2;++i){const auto* r=lq_chip_record(&view,LQ_CHIP_MEMORY,i);
            const auto base=lq_chip_word(r,1),size=lq_chip_word(r,2),access=lq_chip_word(r,3),kind=lq_chip_word(r,4);
            if(base==0 && size==32768 && access==5 && kind==3)++flash;
            else if(base==0x800100 && size==(u4?2560u:2048u) && access==3 && kind==1)++ram;
            else bad("unsupported AVR Harvard storage layout");
        }
        if(flash!=1 || ram!=1)bad("unsupported AVR Harvard storage layout");
    }
    image.model=cpu.model;uint64_t bytes=0;
    for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_MEMORY);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_MEMORY,i);
        if(lq_chip_word(r,4)!=4){bytes+=((uint64_t(lq_chip_word(r,2))+4095u)&~uint64_t(4095))+4095u;if(bytes>options.maximumMemoryBytes)bad("descriptor storage exceeds memory budget");}
        else if(lq_chip_word(r,3)&2)bad("writable aliases need native alias coherence acceptance");
    }
    std::shared_ptr<LqChipMemory> memory(avr?lq_chip_memory_create_storage(&view):lq_chip_memory_create(&view),lq_chip_memory_destroy);
    if(!memory)bad("descriptor memory allocation/map failed");
    const auto file=read(options.firmware,options.maximumFileBytes);
    auto format=options.format;
    const bool magic=file.size()>=4 && file[0]==0x7f && file[1]=='E' && file[2]=='L' && file[3]=='F';
    if(format==CheckedFirmwareFile::Format::Auto){
        auto extension=options.firmware.extension().wstring();std::transform(extension.begin(),extension.end(),extension.begin(),[](wchar_t c){return c>=L'A'&&c<=L'Z'?c+(L'a'-L'A'):c;});
        format=magic || extension==L".elf" || extension==L".axf" || extension==L".out"?CheckedFirmwareFile::Format::Elf:CheckedFirmwareFile::Format::Raw;
    }
    std::vector<Segment> plan;std::vector<std::pair<uintptr_t,uint32_t>> runtime;uint32_t entry=0;
    if(format==CheckedFirmwareFile::Format::Raw){
        if(xtensa)bad("Xtensa direct entry requires static ELF; ROM/SPI raw boot is unsupported");
        uint32_t base=0;unsigned flashCount=0;
        for(uint32_t i=0;i<lq_chip_memory_count(memory.get());++i){const auto* r=lq_chip_memory_region(memory.get(),i);if(r->kind==3){base=r->base;++flashCount;}}
        if(options.rawBase)base=*options.rawBase;else if(flashCount!=1)bad("raw image requires explicit base when flash is not unique");
        if(avr && (base || file.size()<2 || file.size()%2))bad("AVR raw reset image requires whole words at Flash zero");
        if(file.size()>UINT32_MAX)bad("raw image is too large");
        const auto* r=region(memory.get(),base,static_cast<uint32_t>(file.size()),1);
        if(r->access&2)bad("raw reset image must target read-only program storage");
        plan.push_back({base,static_cast<uint32_t>(file.size()),file.data(),static_cast<uint32_t>(file.size()),base,static_cast<uint32_t>(file.size()),5});
    }else{
        if(options.rawBase)bad("raw base is not an ELF relocation option");
        if(!magic || file.size()<52 || file[4]!=1 || file[5]!=1 || file[6]!=1 || word(file,16,2)!=2 || word(file,18,2)!=(avr?83u:xtensa?94u:40u) || word(file,20)!=1 || word(file,40,2)!=52)
            bad(avr?"requires static ELF32 little-endian AVR executable":xtensa?"requires static ELF32 little-endian Xtensa executable":"requires static ELF32 little-endian ARM executable");
        if(avr && (word(file,36)&0x7f)!=5)bad("requires AVR5 ELF architecture");
        const uint32_t ph=word(file,28),count=word(file,44,2);
        if(!count || count>4096 || ph<52 || word(file,42,2)!=32 || uint64_t(ph)+uint64_t(count)*32>file.size())bad("invalid program header table");
        entry=word(file,24);
        if(avr && entry)bad("AVR CPU reset profile requires ELF entry zero; boot fuses are unsupported");
        for(uint32_t i=0;i<count;++i){size_t at=ph+size_t(i)*32;const auto type=word(file,at);
            if(type==2 || type==3 || type==7)bad("dynamic/interpreter/TLS segments are unsupported");
            if(type!=1)continue;
            const uint32_t offset=word(file,at+4),vma=word(file,at+8),lma=word(file,at+12),files=word(file,at+16),size=word(file,at+20),flags=word(file,at+24),align=word(file,at+28);
            if(files>size || uint64_t(offset)+files>file.size() || flags&~7u ||
               (align>1 && ((align&(align-1)) || vma%align!=offset%align)))bad("invalid load segment");
            if(!size)continue;
            if(avr && (flags&1) && (lma!=vma || (vma|files|size)&1u))
                bad("AVR executable segments require whole words at their Flash address");
            if(xtensa && (flags&1) && lma!=vma)bad("Xtensa direct executable segments require identical LMA/VMA; Flash MMU boot is unsupported");
            const unsigned access=((flags&4)?1:0)|((flags&2)?2:0)|((flags&1)?4:0);
            const auto* virtualRegion=region(memory.get(),vma,size,access);
            const auto virtualHost=reinterpret_cast<uintptr_t>(pointer(virtualRegion,vma));
            for(const auto& [other,length]:runtime)if(virtualHost<other+length && other<virtualHost+size)bad("overlapping runtime segments, including aliases");
            runtime.emplace_back(virtualHost,size);
            if(lma!=vma && size>files){const auto* r=region(memory.get(),vma,size,2);if(r->kind!=1)bad("split LMA/VMA zero-fill requires RAM");}
            const uint32_t loadSize=lma==vma?size:files;
            if(!loadSize)continue;
            region(memory.get(),lma,loadSize,1);
            plan.push_back({lma,loadSize,file.data()+offset,files,vma,size,flags});
        }
        if(plan.empty())bad("ELF has no loadable data");
        if(xtensa){bool executable=false;
            for(const auto& s:plan)if((s.flags&1) && entry>=s.vma && uint64_t(entry)<uint64_t(s.vma)+s.fileSize)executable=true;
            if(!executable)bad("Xtensa entry is outside executable loaded bytes");
            image.entryPoint=entry;
        }else if(entry){bool executable=false;for(const auto& s:plan)if((s.flags&1) && (entry&~1u)>=s.vma && uint64_t(entry&~1u)<uint64_t(s.vma)+s.memSize)executable=true;
            if(!executable)bad("ELF entry is outside executable load segments");}
    }
    // Compare actual backing ranges, not guest addresses: boot aliases share
    // storage and cannot hide conflicting/overlapping segment writes.
    for(size_t i=0;i<plan.size();++i){const auto* a=region(memory.get(),plan[i].address,plan[i].size);const auto begin=reinterpret_cast<uintptr_t>(pointer(a,plan[i].address));
        for(size_t j=0;j<i;++j){const auto* b=region(memory.get(),plan[j].address,plan[j].size);const auto other=reinterpret_cast<uintptr_t>(pointer(b,plan[j].address));
            if(begin<other+plan[j].size && other<begin+plan[i].size)bad("overlapping load segments, including aliases");}
    }
    for(const auto& s:plan){auto* target=static_cast<uint8_t*>(pointer(region(memory.get(),s.address,s.size),s.address));
        if(s.fileSize)std::memcpy(target,s.file,s.fileSize);if(s.size>s.fileSize)std::memset(target+s.fileSize,0,s.size-s.fileSize);
    }
    if(avr){
        bool resetLoaded=false;
        for(const auto& s:plan)if(s.address==0 && s.fileSize>=2 && (s.flags&1))resetLoaded=true;
        if(!resetLoaded)bad("AVR reset word is not executable loaded data");
    }else if(!xtensa) {
    const auto* boot=region(memory.get(),0,8,1);const auto* vectors=static_cast<const uint8_t*>(pointer(boot,0));
    const uint32_t sp=word(vectors),pc=word(vectors+4);
    if(sp<4 || sp%4 || !(pc&1))bad("invalid Cortex-M reset vectors");
    region(memory.get(),sp-4,4,2);const auto* code=region(memory.get(),pc&~1u,2,4);
    bool loaded=false;const auto reset=reinterpret_cast<uintptr_t>(pointer(code,pc&~1u));
    for(const auto& s:plan){const auto begin=reinterpret_cast<uintptr_t>(pointer(region(memory.get(),s.address,s.size),s.address));if(reset>=begin && reset+2<=begin+s.fileSize)loaded=true;}
    if(!loaded)bad("reset PC does not point into loaded bytes");
    }
    if(options.managedMemory){
        std::vector<CheckedMemoryStorage::Region> regions;
        for(uint32_t i=0;i<lq_chip_memory_count(memory.get());++i){const auto* r=lq_chip_memory_region(memory.get(),i);
            regions.push_back({r->base,r->size,r->access,static_cast<uint8_t*>(r->host)});}
        auto storage=std::shared_ptr<CheckedMemoryStorage>(new CheckedMemoryStorage(memory,std::move(regions)));
        for(uint32_t i=0;i<storage->regions();++i){const auto r=storage->info(i);CheckedFirmware::Mapping map{};
            map.base=r.base;map.access=r.access;map.size=r.size;map.managed=storage;map.managedRegion=i;image.memory.push_back(std::move(map));}
    }else for(uint32_t i=0;i<lq_chip_memory_count(memory.get());++i){const auto* r=lq_chip_memory_region(memory.get(),i);
        image.memory.push_back({r->base,{},r->access,memory,r->host,r->size});}
    return image;
}
}
