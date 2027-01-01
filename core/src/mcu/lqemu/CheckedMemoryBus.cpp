// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMemoryBus.hpp"
#include <algorithm>
#include <stdexcept>
namespace lasecsimul::mcu::lqemu {
void CheckedMemoryBus::setAccessGuard(CheckedMemorySource::AccessGuard guard){
    if(m_bus)throw std::logic_error("checked memory guard must precede binding");
    m_accessGuard=std::move(guard);
}
void CheckedMemoryBus::guardAccess(bool writing) const {
    if(!m_bus)return;
    if(m_owner!=std::this_thread::get_id())throw std::logic_error("checked memory guard lost owner");
    if(m_accessGuard)m_accessGuard(writing);
}
void CheckedMemoryBus::bind(std::span<const CheckedMemoryRegion> regions){
    if(m_bus || regions.empty())throw std::invalid_argument("checked memory bus already bound or empty");
    std::unique_ptr<LqMemory,decltype(&lq_memory_destroy)> next(lq_memory_create(),lq_memory_destroy);
    if(!next)throw std::bad_alloc();
    std::vector<CheckedMemoryRegion> leases(regions.begin(),regions.end());
    for(const auto& r:leases)if(!r.owner || !r.host || reinterpret_cast<uintptr_t>(r.host)>UINTPTR_MAX-r.size || lq_memory_map_direct(next.get(),r.base,r.size,r.host,r.access)!=LQ_MEM_OK)
        throw std::invalid_argument("invalid/overlapping checked peripheral memory map");
    m_regions=std::move(leases);m_bus=std::move(next);m_owner=std::this_thread::get_id();
}
void CheckedMemoryBus::release() noexcept {m_writes.clear();m_bus.reset();m_regions.clear();m_owner={};m_accessGuard={};}
bool CheckedMemoryBus::inputWindowReady() const {
    return m_bus && m_owner==std::this_thread::get_id() && m_accessGuard && m_writes.empty();
}
LqMemStatus CheckedMemoryBus::read(uint32_t address,unsigned size,uint32_t& value){
    if(!m_bus)return LQ_MEM_UNMAPPED;
    if(m_owner!=std::this_thread::get_id())return LQ_MEM_DENIED;
    if(size!=1 && size!=2 && size!=4)return LQ_MEM_ARGUMENT;
    if(address%size)return LQ_MEM_ALIGNMENT;
    void* host=nullptr;const auto status=lq_memory_translate(m_bus.get(),address,size,LQ_ACCESS_READ,&host);
    if(status!=LQ_MEM_OK)return status;
    if(!host)return LQ_MEM_UNMAPPED;
    guardAccess(false);
    // This bus is bound only to direct memory. translate() already checked
    // the complete range, permissions and contiguous backing, so calling
    // lq_memory_read() here would repeat the same page walk before copying.
    const auto* bytes=static_cast<const uint8_t*>(host);value=0;
    for(unsigned i=0;i<size;++i)value|=uint32_t(bytes[i])<<(8*i);
    return LQ_MEM_OK;
}
LqMemStatus CheckedMemoryBus::write(uint32_t address,unsigned size,uint32_t value){
    if(!m_bus)return LQ_MEM_UNMAPPED;
    if(m_owner!=std::this_thread::get_id())return LQ_MEM_DENIED;
    if(size!=1 && size!=2 && size!=4)return LQ_MEM_ARGUMENT;
    if(address%size)return LQ_MEM_ALIGNMENT;
    void* host=nullptr;const auto status=lq_memory_translate(m_bus.get(),address,size,LQ_ACCESS_WRITE,&host);
    if(status!=LQ_MEM_OK)return status;
    if(!host)return LQ_MEM_UNMAPPED;
    guardAccess(true);
    // Allocate/log before the store: an allocation failure cannot leave an
    // unreported executable-memory change. Include every guest view of the
    // same host bytes, even when a read-only alias has its own native RAMBlock.
    if(m_regions.size()>m_writes.max_size()-m_writes.size())throw std::length_error("checked memory write log exhausted");
    m_writes.reserve(m_writes.size()+m_regions.size());
    const auto remember=[&](uint32_t base,size_t length){
        const uint64_t end=uint64_t(base)+length;
        for(auto& prior:m_writes)if(base<=uint64_t(prior.address)+prior.size && end>=prior.address){
            const uint64_t finish=std::max(end,uint64_t(prior.address)+prior.size);
            prior.address=std::min(base,prior.address);prior.size=static_cast<size_t>(finish-prior.address);return;
        }
        m_writes.push_back({base,length});
    };
    const uintptr_t changed=reinterpret_cast<uintptr_t>(host);
    for(const auto& r:m_regions){const uintptr_t start=reinterpret_cast<uintptr_t>(r.host);
        const uintptr_t first=std::max(changed,start),last=std::min(changed+size,start+r.size);
        if(first<last)remember(r.base+static_cast<uint32_t>(first-start),last-first);
    }
    auto* bytes=static_cast<uint8_t*>(host);for(unsigned i=0;i<size;++i)bytes[i]=static_cast<uint8_t>(value>>(8*i));
    return LQ_MEM_OK;
}
std::vector<CheckedMemoryRange> CheckedMemoryBus::takeWrites(){
    if(m_bus && m_owner!=std::this_thread::get_id())throw std::logic_error("checked memory invalidation drain lost owner");
    guardAccess(false);
    std::vector<CheckedMemoryRange> out;out.swap(m_writes);return out;
}
}
