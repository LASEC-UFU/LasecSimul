// Private read-only timing probe; not an ISA executor or production capability.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <algorithm>
#include <cstdint>

namespace irq_readonly_plan {
// Only the caller's explicitly mapped, side-effect-free backing may be read.
// Register values and a bounded store journal are private local predictions.
// Unknown operations/conditions stop BEFORE that instruction. No state is
// committed, no host callback is dispatched and no exception is simulated.
template<class Memory,class Writable,class Register>
uint64_t count(Memory&& memory,Writable&& writable,Register&& reg,uint64_t limit)
{
    if(!limit)return 0;
    uint32_t pc=0,psr=0;
    if(!reg(15,pc) || !reg(25,psr) || !(psr&(1u<<24)) || (psr&0x0600fc00u))return 0;
    pc&=~1u;
    std::array<uint32_t,16> values{};uint32_t known=0;
    const auto get=[&](unsigned r,uint32_t& value){
        if(r>=15)return false;
        if(!(known&(1u<<r))){if(!reg(r,values[r]))return false;known|=1u<<r;}
        value=values[r];return true;
    };
    const auto set=[&](unsigned r,uint32_t value){values[r]=value;known|=1u<<r;};
    struct Byte {uint32_t address;uint8_t value;};
    std::array<Byte,256> journal{};size_t written=0;
    const auto load=[&](uint32_t address,unsigned size,uint32_t& value){
        if(!memory(address,size,false,value))return false;
        for(size_t i=0;i<written;++i)if(journal[i].address>=address && journal[i].address-address<size){
            const auto shift=8*(journal[i].address-address);
            value=(value&~(0xffu<<shift))|(uint32_t(journal[i].value)<<shift);
        }
        return true;
    };
    uint64_t completed=0;
    for(;completed<std::min<uint64_t>(limit,64);++completed){
        uint32_t raw=0;if(pc>UINT32_MAX-4 || !memory(pc,2,true,raw))break;
        const auto op=uint16_t(raw);const unsigned rd=(op>>8)&7;unsigned width=2;
        if((op&~0x0410u)==0xf04fu){
            uint32_t second=0;if(!memory(pc+2,2,true,second) || (second&0x8000))break;
            const unsigned dest=(second>>8)&15;if(dest==15)break;
            const uint32_t imm=((op>>10)&1)*0x800+((second>>12)&7)*0x100+(second&255);
            uint32_t value=imm&255;
            if((imm&0xc00)==0){
                switch((imm>>8)&3){
                case 1:if(!value)return completed;value|=value<<16;break;
                case 2:if(!value)return completed;value=(value<<8)|(value<<24);break;
                case 3:if(!value)return completed;value*=0x01010101;break;
                }
            }else {
                value=0x80|(imm&0x7f);const unsigned rotate=(imm>>7)&31;
                value=(value>>rotate)|(value<<(32-rotate));
            }
            set(dest,value);width=4;
        }else if(op==0xf3ef){
            uint32_t second=0;if(!memory(pc+2,2,true,second) || (second&0xf0ff)!=0x8005)break;
            const unsigned dest=(second>>8)&15;if(dest==15)break;
            set(dest,psr&0x1ff);width=4; // IPSR, no system-register mutation
        }else if((op&0xf800)==0x4800){
            uint32_t value=0;const uint32_t address=((pc+4)&~3u)+4*(op&255);
            if(address<pc || !load(address,4,value))break;set(rd,value);
        }else if((op&0xf800)==0x2000)set(rd,op&255);
        else if((op&0xf800)==0x3000 || (op&0xf800)==0x3800){
            uint32_t value=0;if(!get(rd,value))break;
            set(rd,(op&0xf800)==0x3000?value+(op&255):value-(op&255));
        }else if((op&0xe000)==0x6000 || (op&0xf000)==0x8000){
            const bool half=(op&0xf000)==0x8000,byte=!half && (op&0x1000);
            const unsigned size=half?2:byte?1:4,r=op&7,rn=(op>>3)&7;
            uint32_t base=0;if(!get(rn,base))break;
            const uint32_t offset=((op>>6)&31)*size;if(base>UINT32_MAX-offset)break;
            const auto address=base+offset;if(address%size)break;
            uint32_t value=0;
            if(op&0x0800){if(!load(address,size,value))break;set(r,value);}
            else {
                if(written+size>journal.size() || !writable(address,size) || !get(r,value))break;
                for(unsigned i=0;i<size;++i)journal[written++]={address+i,uint8_t(value>>(8*i))};
            }
        }else if(op!=0xbf00)break; // includes branch, WFI, IT, system and wide operations
        pc+=width;
    }
    return completed;
}
}
