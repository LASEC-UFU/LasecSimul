// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "simulation/AcceptedAccess.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <utility>

namespace lasecsimul::mcu::lqemu {
/** Metadata only. Actual model access retains component/owner serialization.
 * Pure peripheral observations remain accepted: a CPU checkpoint never
 * advances these models. Mutating reads, writes, samples and wakeups revoke
 * BEFORE touching model state. No Core/native lock or callback is entered. */
class CheckedPeripheralGuard {
public:
    using Invalidate=std::function<bool()>;
    bool bind(simulation::AcceptedAccessView access,Invalidate invalidate){
        if(m_invalidate || !invalidate || !access.available())return false;
        m_access=std::move(access);m_invalidate=std::move(invalidate);return true;
    }
    bool bound() const noexcept {return static_cast<bool>(m_invalidate);}
    bool live() const noexcept {return m_invalidate && !m_access.retired();}
    void beforeMutation() const {
        if(!m_invalidate)return;
        const bool live=m_invalidate();
        if(!live || !m_access.available())throw std::logic_error("checked peripheral state is private or retired");
    }
    /** Only after successful native close, under the component owner lock.
     * Retired metadata permits cleanup; a live reservation still refuses. */
    void release(){
        if(m_invalidate && !m_access.retired())beforeMutation();
        m_invalidate={};m_access={};
    }
private:
    simulation::AcceptedAccessView m_access;
    Invalidate m_invalidate;
};

class CheckedPeripheralAccess {
public:
    using Invalidate=CheckedPeripheralGuard::Invalidate;
    virtual ~CheckedPeripheralAccess()=default;
    virtual bool bindCheckedPeripheralAccess(simulation::AcceptedAccessView,Invalidate)=0;
    virtual void releaseCheckedPeripheralAccess()=0;
    /** Pure owner query: earliest modeled input/IRQ/output/DMA boundary.
     * Unknown/dirty/incomplete state returns no promise. The caller publishes
     * before opening a probe; every mutation must retain the installed guard.
     * This is not electrical/solver stability or authorization to advance it. */
    virtual std::optional<uint64_t> checkedPeripheralDeadline(uint64_t acceptedNs) const=0;
};
}
