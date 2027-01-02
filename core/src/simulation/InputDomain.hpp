// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace lasecsimul::simulation {
/** Declared producer boundaries for bounded execution windows. This ledger
 * does not advance Core time, reserve arbitrary raw pointers, or discover
 * unregistered writers. Actual model mutations still use Scheduler/owner
 * protocols. A producer invalidates BEFORE changing inputs and publishes only
 * AFTER an accepted state, promising no change strictly before stableUntilNs. */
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
        std::condition_variable leasesChanged;
        std::map<uint64_t,Record> records;
        struct ActiveLease { std::weak_ptr<std::atomic<bool>> cancelled;std::thread::id owner;uint64_t deadlineNs;std::function<void()> interrupt; };
        std::map<uint64_t,ActiveLease> leases;
        std::atomic<size_t> activeLeaseCount{0};
        std::atomic<uint64_t> revision{0};
        uint64_t serial=0,leaseSerial=0;
        size_t revocationWaiters=0;
        bool ownerRevocationPending=false;
        bool closed=false,exhausted=false,revoking=false;
        std::atomic<std::shared_ptr<std::atomic<bool>>> ticket{};
        void changed() noexcept {
            const auto value=revision.load(std::memory_order_relaxed);
            if(value==UINT64_MAX)exhausted=true;
            else revision.store(value+1,std::memory_order_release);
            if(const auto poll=ticket.load(std::memory_order_acquire))poll->store(true,std::memory_order_release);
        }
        void revokeAndWait(std::unique_lock<std::mutex>& lock) {
            if(leases.empty())return;
            const bool ownerWouldWait=ownsLease();
            revoking=true;
            std::vector<std::function<void()>> interrupts;
            for(auto it=leases.begin();it!=leases.end();) {
                if(const auto flag=it->second.cancelled.lock()) {
                    flag->store(true,std::memory_order_release);
                    if(it->second.interrupt)try{interrupts.push_back(it->second.interrupt);}catch(...){/* cancelled flag remains authoritative */}
                    ++it;
                } else {it=leases.erase(it);activeLeaseCount.fetch_sub(1,std::memory_order_release);}
            }
            lock.unlock();
            for(auto& interrupt:interrupts)try{interrupt();}catch(...){/* cancellation must still drain */}
            lock.lock();
            if(ownerWouldWait){ownerRevocationPending=true;throw std::logic_error("input producer cannot mutate from inside its active execution lease");}
            ++revocationWaiters;
            leasesChanged.wait(lock,[this]{return leases.empty();});
            --revocationWaiters;
            if(!revocationWaiters){ownerRevocationPending=false;revoking=false;}
        }
        void interruptLeases() noexcept {
            try {
                std::vector<std::function<void()>> interrupts;
                {
                    std::lock_guard lock(mutex);
                    if(leases.empty())return;
                    revoking=true;
                    for(auto it=leases.begin();it!=leases.end();) {
                        if(const auto flag=it->second.cancelled.lock()) {
                            flag->store(true,std::memory_order_release);
                            if(it->second.interrupt)try{interrupts.push_back(it->second.interrupt);}catch(...){/* cancelled flag remains authoritative */}
                            ++it;
                        } else {it=leases.erase(it);activeLeaseCount.fetch_sub(1,std::memory_order_release);}
                    }
                    if(leases.empty() && !revocationWaiters)revoking=false;
                }
                for(auto& interrupt:interrupts)try{interrupt();}catch(...){/* cancellation is best effort */}
            } catch(...) {/* the cancelled flag remains authoritative */}
        }
        bool ownsLease() const noexcept {
            for(const auto& [id,lease]:leases)if(lease.owner==std::this_thread::get_id())return true;
            return false;
        }
        void cancelLeases() noexcept {
            for(auto it=leases.begin();it!=leases.end();) {
                if(const auto flag=it->second.cancelled.lock()) { flag->store(true,std::memory_order_release);++it; }
                else {it=leases.erase(it);activeLeaseCount.fetch_sub(1,std::memory_order_release);}
            }
        }
        void releaseLease(uint64_t id) noexcept {
            std::lock_guard lock(mutex);
            if(leases.erase(id)) {
                activeLeaseCount.fetch_sub(1,std::memory_order_release);
                if(leases.empty() && !revocationWaiters){revoking=false;ownerRevocationPending=false;}
                leasesChanged.notify_all();
            }
        }
    };
    std::shared_ptr<State> m_state=std::make_shared<State>();
    static Snapshot sampleLocked(const State& state,uint64_t acceptedNs,uint64_t requestedNs,uint32_t requiredKinds) {
        Snapshot result{state.revision.load(std::memory_order_acquire),acceptedNs,requestedNs,requiredKinds};
        result.producers=state.records.size();result.exhausted=state.exhausted || result.revision==UINT64_MAX;
        for(const auto& [id,row]:state.records){
            if(!row.known){++result.unknown;continue;}
            if(row.acceptedNs!=acceptedNs && (!row.continuous || row.acceptedNs>acceptedNs)){++result.stale;continue;}
            result.coveredKinds|=bit(row.kind);result.deadlineNs=std::min(result.deadlineNs,row.untilNs);
        }
        result.missingKinds=requiredKinds&~result.coveredKinds;
        result.closed=!state.closed && !state.revoking && !result.exhausted && result.producers && !result.unknown && !result.stale &&
            !result.missingKinds && result.deadlineNs>acceptedNs;
        if(!result.closed)result.deadlineNs=acceptedNs;
        return result;
    }
public:
    /** Move-only reservation of a validated producer horizon. A producer
     * revokes every live lease before mutation and waits for owners to stop;
     * native work must poll cancelled() at a bounded quantum and release the
     * lease before the producer changes accepted state. The optional interrupt
     * is called at most once per revocation attempt, outside the domain mutex;
     * it must be thread-safe, non-blocking, idempotent, and safe if the owner
     * has just completed. This reserves only registered producers, not raw
     * writers. */
    class Lease final {
        friend class InputDomain;
        std::shared_ptr<State> m_state;
        std::shared_ptr<std::atomic<bool>> m_cancelled;
        uint64_t m_id=0;
        std::thread::id m_owner{};
        uint64_t m_deadlineNs=0;
        Lease(std::shared_ptr<State> state,std::shared_ptr<std::atomic<bool>> cancelled,uint64_t id,
              std::thread::id owner,uint64_t deadlineNs)
            :m_state(std::move(state)),m_cancelled(std::move(cancelled)),m_id(id),m_owner(owner),m_deadlineNs(deadlineNs) {}
    public:
        Lease()=default;
        Lease(const Lease&)=delete;
        Lease& operator=(const Lease&)=delete;
        Lease(Lease&& other) noexcept:m_state(std::move(other.m_state)),m_cancelled(std::move(other.m_cancelled)),m_id(std::exchange(other.m_id,0)),m_owner(std::exchange(other.m_owner,std::thread::id{})),m_deadlineNs(std::exchange(other.m_deadlineNs,0)) {}
        Lease& operator=(Lease&& other) noexcept {if(this!=&other){close();m_state=std::move(other.m_state);m_cancelled=std::move(other.m_cancelled);m_id=std::exchange(other.m_id,0);m_owner=std::exchange(other.m_owner,std::thread::id{});m_deadlineNs=std::exchange(other.m_deadlineNs,0);}return *this;}
        ~Lease(){close();}
        explicit operator bool() const noexcept {return m_id!=0;}
        bool cancelled() const noexcept {return !m_cancelled || m_cancelled->load(std::memory_order_acquire);}
        bool ownedByCurrentThread() const noexcept {return m_id && m_owner==std::this_thread::get_id();}
        uint64_t deadlineNs() const noexcept {return m_deadlineNs;}
        void close() noexcept {const auto id=std::exchange(m_id,0);if(m_state && id)m_state->releaseLease(id);m_state.reset();m_cancelled.reset();m_owner={};m_deadlineNs=0;}
    };
    struct Window { Snapshot inputs;Lease lease; };
    InputDomain()=default;
    InputDomain(const InputDomain&)=delete;
    InputDomain& operator=(const InputDomain&)=delete;
    ~InputDomain(){close();}
    /** Move-only registration. May outlive Scheduler destruction, but does
     * not keep Scheduler/model storage alive. Publication uses only its own
     * metadata mutex, so it is also safe from accepted callbacks under Core
     * locks. It never invokes native callbacks or takes the Scheduler mutex.
     * The producer and its backing model must outlive all leases they revoke. */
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
            std::unique_lock lock(state->mutex);const auto row=state->records.find(m_id);
            if(state->closed || row==state->records.end())return false;
            row->second.known=false;state->changed();state->revokeAndWait(lock);
            const auto current=state->records.find(m_id);if(state->closed || current==state->records.end())return false;
            current->second.known=false;state->changed();return true;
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
            std::unique_lock lock(state->mutex);const auto row=state->records.find(m_id);
            if(state->closed || row==state->records.end())return false;
            row->second.known=false;state->changed();
            state->revokeAndWait(lock);
            if(acceptedNs==UINT64_MAX || stableUntilNs<acceptedNs)
                throw std::invalid_argument("invalid input stability interval");
            const auto current=state->records.find(m_id);if(state->closed || current==state->records.end())return false;
            auto& value=current->second;
            value.acceptedNs=acceptedNs;value.untilNs=stableUntilNs;value.continuous=continuous;value.known=true;return true;
        }
    public:
        void close() noexcept {
            const auto state=m_state.lock();const auto id=std::exchange(m_id,0);m_state.reset();
            if(!state || !id)return;
            std::unique_lock lock(state->mutex);
            if(state->records.contains(id) && state->ownsLease()) {
                state->revoking=true;state->ownerRevocationPending=true;state->cancelLeases();
                if(const auto row=state->records.find(id);row!=state->records.end())row->second.known=false;
                state->changed();return;
            }
            if(state->records.contains(id))state->revokeAndWait(lock);
            if(state->records.erase(id))state->changed();
        }
    };
    Producer registerProducer(Kind kind) {
        const uint32_t value=bit(kind);
        if(!value || (value&(value-1)) || (value&~allKinds))throw std::invalid_argument("invalid input producer kind");
        std::unique_lock lock(m_state->mutex);
        if(!m_state->leases.empty())m_state->revokeAndWait(lock);
        if(m_state->closed)throw std::logic_error("input domain is closed");
        if(m_state->serial==UINT64_MAX){m_state->exhausted=true;m_state->changed();throw std::overflow_error("input producer identity exhausted");}
        const auto id=++m_state->serial;m_state->records.emplace(id,Record{kind});m_state->changed();
        return Producer(m_state,id);
    }
    uint64_t revision() const noexcept { return m_state->revision.load(std::memory_order_acquire); }
    Snapshot sample(uint64_t acceptedNs,uint64_t requestedNs,uint32_t requiredKinds) const {
        if(requestedNs<acceptedNs || (requiredKinds&~allKinds))throw std::invalid_argument("invalid input domain query");
        std::lock_guard lock(m_state->mutex);
        return sampleLocked(*m_state,acceptedNs,requestedNs,requiredKinds);
    }
    Window reserve(uint64_t acceptedNs,uint64_t requestedNs,uint32_t requiredKinds,std::function<void()> interrupt={}) {
        if(requestedNs<acceptedNs || (requiredKinds&~allKinds))throw std::invalid_argument("invalid input domain reservation");
        std::unique_lock lock(m_state->mutex);
        auto inputs=sampleLocked(*m_state,acceptedNs,requestedNs,requiredKinds);
        if(!inputs.closed || m_state->revoking)return {inputs,{}};
        if(m_state->leaseSerial==UINT64_MAX){m_state->exhausted=true;m_state->changed();inputs.exhausted=true;inputs.closed=false;inputs.deadlineNs=acceptedNs;return {inputs,{}};}
        const auto id=++m_state->leaseSerial;
        auto cancelled=std::make_shared<std::atomic<bool>>(false);
        m_state->leases.emplace(id,State::ActiveLease{cancelled,std::this_thread::get_id(),inputs.deadlineNs,std::move(interrupt)});
        m_state->activeLeaseCount.fetch_add(1,std::memory_order_release);
        return {inputs,Lease(m_state,std::move(cancelled),id,std::this_thread::get_id(),inputs.deadlineNs)};
    }
    /** Cancel active execution windows before an external event ingress and
     * wait until their owners leave the bounded quantum. Fast path is atomic
     * when no lease exists; no Scheduler mutex is acquired here. */
    void revokeLeases() {
        if(!m_state->activeLeaseCount.load(std::memory_order_acquire))return;
        std::unique_lock lock(m_state->mutex);
        if(!m_state->leases.empty())m_state->revokeAndWait(lock);
    }
    /** Request live quanta to stop without waiting. Use this for notifications
     * whose caller may hold a component lock; protected mutations still use a
     * producer's blocking revoke path. */
    void interruptLeases() noexcept {m_state->interruptLeases();}
    size_t activeLeaseCount() const noexcept {return m_state->activeLeaseCount.load(std::memory_order_acquire);}
    std::optional<uint64_t> ownerLeaseDeadline() const {
        std::lock_guard lock(m_state->mutex);
        std::optional<uint64_t> result;
        const auto owner=std::this_thread::get_id();
        for(const auto& [id,lease]:m_state->leases)if(lease.owner==owner)result=result?std::min(*result,lease.deadlineNs):lease.deadlineNs;
        return result;
    }
    void attachTicket(const std::shared_ptr<std::atomic<bool>>& ticket) noexcept {m_state->ticket.store(ticket,std::memory_order_release);}
    void retireTicket() noexcept {m_state->ticket.store({},std::memory_order_release);}
    void invalidateKind(Kind kind) {
        std::unique_lock lock(m_state->mutex);
        if(!m_state->leases.empty())m_state->revokeAndWait(lock);
        for(auto& [id,row]:m_state->records)if(row.kind==kind)row.known=false;
        m_state->changed();
    }
    void reset() {
        std::unique_lock lock(m_state->mutex);
        if(!m_state->leases.empty())m_state->revokeAndWait(lock);
        for(auto& [id,row]:m_state->records)row.known=false;
        m_state->changed();
    }
    void close() noexcept {
        std::unique_lock lock(m_state->mutex);
        if(m_state->ownsLease())m_state->cancelLeases();
        else if(!m_state->leases.empty())m_state->revokeAndWait(lock);
        m_state->closed=true;m_state->records.clear();m_state->changed();
        m_state->ticket.store({},std::memory_order_release);
    }
};
}
