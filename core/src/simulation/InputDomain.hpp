// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace lasecsimul::simulation {
/** Declared producer boundaries for private CPU probes. This ledger does not
 * advance Core time, reserve arbitrary raw pointers, or discover unregistered
 * writers. Actual model mutations still use the Scheduler/owner protocols.
 * A producer invalidates BEFORE changing inputs and publishes only AFTER an
 * accepted state, promising no change strictly before stableUntilNs. */
class InputDomain final {
public:
    enum class Kind : uint32_t {
        NativeCpu=1u<<0, BorrowedMemory=1u<<1, Settle=1u<<2,
        StepBegin=1u<<3, StepCommit=1u<<4, AcceptedInputs=1u<<5,
        StableStep=1u<<6, Commands=1u<<7, AdvanceLimits=1u<<8,
        BeforeExecution=1u<<9, TimeSettled=1u<<10, Rest=1u<<11,
        Artifact=1u<<12, FlowControl=1u<<13, OtherInput=1u<<14
    };
    static constexpr uint32_t bit(Kind kind) { return static_cast<uint32_t>(kind); }
    static constexpr uint32_t allKinds=(1u<<15)-1;
    struct Snapshot {
        uint64_t revision=0,openedNs=0,deadlineNs=0;
        uint32_t requiredKinds=0,coveredKinds=0,missingKinds=0;
        size_t producers=0,unknown=0,stale=0;
        bool exhausted=false,closed=false;
    };
private:
    friend struct InputDomainTestAccess;
    struct Record { Kind kind; bool known=false;uint64_t acceptedNs=0,untilNs=0;bool continuous=false; };
    struct State {
        std::mutex mutex;
        std::map<uint64_t,Record> records;
        std::atomic<uint64_t> revision{0};
        uint64_t serial=0;
        bool closed=false,exhausted=false;
        std::atomic<std::shared_ptr<std::atomic<bool>>> ticket{};
        void changed() noexcept {
            const auto value=revision.load(std::memory_order_relaxed);
            if(value==UINT64_MAX)exhausted=true;
            else revision.store(value+1,std::memory_order_release);
            if(const auto poll=ticket.load(std::memory_order_acquire))poll->store(true,std::memory_order_release);
        }
    };
    std::shared_ptr<State> m_state=std::make_shared<State>();
public:
    InputDomain()=default;
    InputDomain(const InputDomain&)=delete;
    InputDomain& operator=(const InputDomain&)=delete;
    ~InputDomain(){close();}
    /** Move-only registration. May outlive Scheduler destruction, but does
     * not keep Scheduler/model storage alive. Publication uses only its own
     * metadata mutex, so it is also safe from accepted callbacks under Core
     * locks. It never invokes native callbacks or takes the Scheduler mutex. */
    class Producer final {
        friend class InputDomain;
        std::weak_ptr<State> m_state;
        uint64_t m_id=0;
        Producer(const std::shared_ptr<State>& state,uint64_t id):m_state(state),m_id(id) {}
    public:
        Producer()=default;
        Producer(const Producer&)=delete;
        Producer& operator=(const Producer&)=delete;
        Producer(Producer&& other) noexcept:m_state(std::move(other.m_state)),m_id(std::exchange(other.m_id,0)) {}
        Producer& operator=(Producer&& other) noexcept {
            if(this!=&other){close();m_state=std::move(other.m_state);m_id=std::exchange(other.m_id,0);}return *this;
        }
        ~Producer(){close();}
        uint64_t id() const noexcept { return m_id; }
        bool invalidate() const {
            const auto state=m_state.lock();if(!state || !m_id)return false;
            std::lock_guard lock(state->mutex);const auto row=state->records.find(m_id);
            if(state->closed || row==state->records.end())return false;
            row->second.known=false;state->changed();return true;
        }
        bool publish(uint64_t acceptedNs,uint64_t stableUntilNs) const {
            return publishState(acceptedNs,stableUntilNs,false);
        }
        /** Opt-in promise about an unchanged source throughout an interval,
         * not a snapshot of one accepted instant. Every change must revoke
         * it BEFORE mutation, under the source's own serialization. Intended
         * for clock-independent predicates such as an empty command queue.
         * Ordinary publish() retains its exact-origin/stale semantics. */
        bool publishUnchangedSince(uint64_t acceptedNs,uint64_t stableUntilNs) const {
            return publishState(acceptedNs,stableUntilNs,true);
        }
    private:
        bool publishState(uint64_t acceptedNs,uint64_t stableUntilNs,bool continuous) const {
            const auto state=m_state.lock();if(!state || !m_id)return false;
            std::lock_guard lock(state->mutex);const auto row=state->records.find(m_id);
            if(state->closed || row==state->records.end())return false;
            auto& value=row->second;
            value.known=false;state->changed(); // invalid publication also revokes the old promise
            if(acceptedNs==UINT64_MAX || stableUntilNs<acceptedNs)
                throw std::invalid_argument("invalid input stability interval");
            value.acceptedNs=acceptedNs;value.untilNs=stableUntilNs;value.continuous=continuous;value.known=true;return true;
        }
    public:
        void close() noexcept {
            const auto state=m_state.lock();const auto id=std::exchange(m_id,0);m_state.reset();
            if(!state || !id)return;
            std::lock_guard lock(state->mutex);
            if(state->records.erase(id))state->changed();
        }
    };
    Producer registerProducer(Kind kind) {
        const uint32_t value=bit(kind);
        if(!value || (value&(value-1)) || (value&~allKinds))throw std::invalid_argument("invalid input producer kind");
        std::lock_guard lock(m_state->mutex);
        if(m_state->closed)throw std::logic_error("input domain is closed");
        if(m_state->serial==UINT64_MAX){m_state->exhausted=true;m_state->changed();throw std::overflow_error("input producer identity exhausted");}
        const auto id=++m_state->serial;m_state->records.emplace(id,Record{kind});m_state->changed();
        return Producer(m_state,id);
    }
    uint64_t revision() const noexcept { return m_state->revision.load(std::memory_order_acquire); }
    Snapshot sample(uint64_t acceptedNs,uint64_t requestedNs,uint32_t requiredKinds) const {
        if(requestedNs<acceptedNs || (requiredKinds&~allKinds))throw std::invalid_argument("invalid input domain query");
        std::lock_guard lock(m_state->mutex);
        Snapshot result{revision(),acceptedNs,requestedNs,requiredKinds};
        result.producers=m_state->records.size();result.exhausted=m_state->exhausted || result.revision==UINT64_MAX;
        for(const auto& [id,row]:m_state->records){
            if(!row.known){++result.unknown;continue;}
            if(row.acceptedNs!=acceptedNs && (!row.continuous || row.acceptedNs>acceptedNs)){++result.stale;continue;}
            result.coveredKinds|=bit(row.kind);result.deadlineNs=std::min(result.deadlineNs,row.untilNs);
        }
        result.missingKinds=requiredKinds&~result.coveredKinds;
        result.closed=!m_state->closed && !result.exhausted && result.producers && !result.unknown && !result.stale &&
            !result.missingKinds && result.deadlineNs>acceptedNs;
        if(!result.closed)result.deadlineNs=acceptedNs;
        return result;
    }
    void attachTicket(const std::shared_ptr<std::atomic<bool>>& ticket) noexcept {m_state->ticket.store(ticket,std::memory_order_release);}
    void retireTicket() noexcept {m_state->ticket.store({},std::memory_order_release);}
    void invalidateKind(Kind kind) {
        std::lock_guard lock(m_state->mutex);
        for(auto& [id,row]:m_state->records)if(row.kind==kind)row.known=false;
        m_state->changed();
    }
    void reset() {
        std::lock_guard lock(m_state->mutex);
        for(auto& [id,row]:m_state->records)row.known=false;
        m_state->changed();
    }
    void close() noexcept {
        std::lock_guard lock(m_state->mutex);m_state->closed=true;m_state->records.clear();m_state->changed();
        m_state->ticket.store({},std::memory_order_release);
    }
};
}
