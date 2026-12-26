// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "simulation/AcceptedAccess.hpp"
#include "simulation/InputDomain.hpp"
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace lasecsimul::session {
class SimulationSession;

/** Queue storage is independent of the Core mutex. A bound queue revokes its
 * empty-source promise before ingress, transfer or direct application. Actual
 * model application retains the Session's existing owner serialization.
 * No queue/domain lock invokes a command, native API or Scheduler callback. */
class CommandQueue {
public:
    using Command=std::function<void(SimulationSession&)>;
    enum class PushResult {First,Queued,Full,Retired};

    /** Stack-owned application; must not outlive the queue. An unfinished
     * application leaves its source unknown. Commands/captures are destroyed
     * after releasing the queue mutex. Direct applications allocate no deque. */
    class Application {
    public:
        Application()=default;
        Application(const Application&)=delete;
        Application& operator=(const Application&)=delete;
        Application(Application&& other) noexcept
            :m_owner(std::exchange(other.m_owner,nullptr)),m_commands(std::move(other.m_commands)) {}
        ~Application(){if(m_owner)m_owner->finishApplication(false,0);}
        explicit operator bool() const noexcept {return m_owner!=nullptr;}
        std::deque<Command>& commands(){
            if(!m_commands)throw std::logic_error("command application has no queued batch");
            return *m_commands;
        }
        void checkAccepted() const {
            if(!m_owner)throw std::logic_error("command application has finished");
            std::lock_guard lock(m_owner->m_mutex);m_owner->checkAcceptedLocked();
        }
        bool acceptedAt(uint64_t nowNs){
            const auto owner=std::exchange(m_owner,nullptr);
            return owner && owner->finishApplication(true,nowNs);
        }
    private:
        friend class CommandQueue;
        explicit Application(CommandQueue* owner,std::unique_ptr<std::deque<Command>> commands={})
            :m_owner(owner),m_commands(std::move(commands)) {}
        CommandQueue* m_owner=nullptr;
        std::unique_ptr<std::deque<Command>> m_commands;
    };

    explicit CommandQueue(size_t capacity=1024):m_capacity(capacity){
        if(!capacity)throw std::invalid_argument("CommandQueue exige capacidade positiva");
    }
    CommandQueue(size_t capacity,simulation::InputDomain::Producer input,simulation::AcceptedAccessView access)
        :CommandQueue(capacity){
        if(!input.id() || !access.available())throw std::invalid_argument("command input requires live accepted access");
        m_input.emplace(std::move(input));m_access=std::move(access);
        if(!m_input->publishUnchangedSince(0,UINT64_MAX))throw std::logic_error("command input is retired");
    }
    PushResult push(Command command){
        std::lock_guard lock(m_mutex);
        if(m_input && (m_access.retired() || !m_input->invalidate()))return PushResult::Retired;
        if(m_commands.size()>=m_capacity)return PushResult::Full;
        const bool first=m_commands.empty();m_commands.push_back(std::move(command));
        m_hasPending.store(true,std::memory_order_release);
        return first?PushResult::First:PushResult::Queued;
    }
    /** Legacy/unbound resource-queue interface. Bound Session queues must keep
     * the application alive until all callbacks have completed. */
    std::deque<Command> takeAll(){
        if(m_input)throw std::logic_error("bound command queue requires tracked application");
        if(!hasPending())return {};
        std::lock_guard lock(m_mutex);m_hasPending.store(false,std::memory_order_release);
        return std::exchange(m_commands,{});
    }
    Application beginDirect(){
        std::lock_guard lock(m_mutex);beginApplicationLocked();return Application(this);
    }
    Application takeForApplication(){
        if(!hasPending())return {};
        auto commands=std::make_unique<std::deque<Command>>();
        std::lock_guard lock(m_mutex);
        if(m_commands.empty())return {};
        beginApplicationLocked();m_commands.swap(*commands);
        m_hasPending.store(false,std::memory_order_release);
        return Application(this,std::move(commands));
    }
    /** Explicit accepted-owner reconciliation after reset/start. No per-step
     * publication is needed: the empty predicate is independent of Core time. */
    bool acceptEmpty(uint64_t nowNs){
        std::lock_guard lock(m_mutex);return publishEmptyLocked(nowNs);
    }
    bool hasPending() const noexcept {return m_hasPending.load(std::memory_order_acquire);}
    size_t capacity() const noexcept {return m_capacity;}
    size_t size() const {std::lock_guard lock(m_mutex);return m_commands.size();}
private:
    void beginApplicationLocked(){
        if(m_input){
            const bool live=m_input->invalidate();
            if(!live || !m_access.available())throw std::logic_error("accepted commands are private or retired");
        }
        ++m_applications;
    }
    void checkAcceptedLocked(){
        if(m_input && !m_access.available()){
            (void)m_input->invalidate();
            throw std::logic_error("accepted commands are private or retired");
        }
    }
    bool publishEmptyLocked(uint64_t nowNs){
        if(m_applications || !m_commands.empty())return false;
        if(!m_input)return true;
        return nowNs!=UINT64_MAX && m_access.available() && m_input->publishUnchangedSince(nowNs,UINT64_MAX);
    }
    bool finishApplication(bool accepted,uint64_t nowNs){
        std::lock_guard lock(m_mutex);--m_applications;
        return accepted && publishEmptyLocked(nowNs);
    }
    const size_t m_capacity;
    std::atomic<bool> m_hasPending{false};
    mutable std::mutex m_mutex;
    std::deque<Command> m_commands;
    std::optional<simulation::InputDomain::Producer> m_input;
    simulation::AcceptedAccessView m_access;
    size_t m_applications=0;
};
}
