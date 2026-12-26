// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "simulation/AcceptedAccess.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <thread>
#include <vector>

namespace lasecsimul::mcu {
class McuComponent;
struct CheckedFirmware;
struct CheckedFirmwareFile;
CheckedFirmware loadCheckedFirmwareFile(const CheckedFirmwareFile&);

/** Owned storage with copy-only observations. Raw views are restricted to the
 * loader and MCU runtime that map the native CPU/controller. Bound reads run
 * on that owner, at accepted state; no public mutable view or resize exists.
 * This is an ownership capability, not a promise that guest RAM is constant. */
class CheckedMemoryStorage final {
public:
    struct Info {uint32_t base,size;unsigned access;};
    static std::shared_ptr<CheckedMemoryStorage> copy(uint32_t base,std::span<const uint8_t> bytes,unsigned access){
        if(bytes.empty() || bytes.size()>UINT32_MAX)throw std::invalid_argument("invalid owned memory size");
        auto storage=std::make_shared<std::vector<uint8_t>>(bytes.begin(),bytes.end());
        return std::shared_ptr<CheckedMemoryStorage>(new CheckedMemoryStorage(storage,
            {{base,static_cast<uint32_t>(storage->size()),access,storage->data()}}));
    }
    CheckedMemoryStorage(const CheckedMemoryStorage&)=delete;
    CheckedMemoryStorage& operator=(const CheckedMemoryStorage&)=delete;
    size_t regions() const noexcept {return m_regions.size();}
    Info info(uint32_t index) const {const auto& r=m_regions.at(index);return {r.base,r.size,r.access};}
    std::vector<uint8_t> read(uint32_t index,uint32_t offset,size_t size) const {
        std::lock_guard lock(m_mutex);const auto& r=m_regions.at(index);
        if(!(r.access&1) || offset>r.size || size>r.size-offset)throw std::out_of_range("owned memory read range/permission");
        if(m_bound){
            const bool live=m_invalidate && m_invalidate();
            if(!live || m_thread!=std::this_thread::get_id() || !m_access.available())
                throw std::logic_error("owned memory observation is private, foreign or retired");
        }
        return {r.host+offset,r.host+offset+size};
    }
private:
    friend class McuComponent;
    friend CheckedFirmware loadCheckedFirmwareFile(const CheckedFirmwareFile&);
    struct Region {uint32_t base,size;unsigned access;uint8_t* host;};
    std::shared_ptr<void> m_storage;
    std::vector<Region> m_regions;
    mutable std::mutex m_mutex;
    const void* m_runtime=nullptr;
    std::thread::id m_thread;
    simulation::AcceptedAccessView m_access;
    std::function<bool()> m_invalidate;
    bool m_bound=false;
    CheckedMemoryStorage(std::shared_ptr<void> storage,std::vector<Region> regions)
        :m_storage(std::move(storage)),m_regions(std::move(regions)){
        if(!m_storage || m_regions.empty())throw std::invalid_argument("empty owned memory storage");
        for(const auto& r:m_regions)if(!r.host || !r.size || !r.access || (r.access&~7u) ||
            uint64_t(r.base)+r.size>0x100000000ULL || reinterpret_cast<uintptr_t>(r.host)>UINTPTR_MAX-r.size)
            throw std::invalid_argument("invalid owned memory region");
    }
    bool bind(const void* runtime,simulation::AcceptedAccessView access,std::function<bool()> invalidate){
        std::lock_guard lock(m_mutex);
        if(m_bound || !runtime || !access.available() || !invalidate || !invalidate())return false;
        m_runtime=runtime;m_thread=std::this_thread::get_id();m_access=std::move(access);
        m_invalidate=std::move(invalidate);m_bound=true;return true;
    }
    bool ready(const void* runtime) const {
        std::lock_guard lock(m_mutex);
        return m_bound && m_runtime==runtime && m_thread==std::this_thread::get_id() && m_access.available() && m_invalidate;
    }
    Region nativeView(const void* runtime,uint32_t index) const {
        std::lock_guard lock(m_mutex);
        if(!m_bound || m_runtime!=runtime || m_thread!=std::this_thread::get_id() ||
           !m_access.available() || !m_invalidate || !m_invalidate())
            throw std::logic_error("owned memory mapping has no accepted runtime binding");
        return m_regions.at(index);
    }
    void release(const void* runtime){
        std::lock_guard lock(m_mutex);if(!m_bound)return;
        if(m_runtime!=runtime)throw std::logic_error("owned memory release lost runtime");
        if(!m_access.retired() && (m_thread!=std::this_thread::get_id() || !m_access.available())){
            if(m_invalidate)(void)m_invalidate();
            throw std::logic_error("owned memory release is private or foreign");
        }
        if(m_invalidate)(void)m_invalidate();
        m_bound=false;m_runtime=nullptr;m_thread={};m_access={};m_invalidate={};
    }
};
}
