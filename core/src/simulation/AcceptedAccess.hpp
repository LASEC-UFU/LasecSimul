// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <memory>
#include <thread>

namespace lasecsimul::mcu { struct CheckedMemoryStorageTestAccess; }
namespace lasecsimul::simulation {
class Scheduler;
class AcceptedAccessPermit;

/** Metadata only, never a lease on a model. Callers retain owner serialization. */
class AcceptedAccessView {
public:
    AcceptedAccessView()=default;
    bool available() const noexcept {return m_state && m_state->load(std::memory_order_acquire)==Accepted;}
    bool retired() const noexcept {return !m_state || m_state->load(std::memory_order_acquire)==Retired;}
    bool sameDomain(const AcceptedAccessView& other) const noexcept {return m_state && m_state==other.m_state;}
private:
    friend class Scheduler;
    friend class AcceptedAccessPermit;
    friend struct lasecsimul::mcu::CheckedMemoryStorageTestAccess;
    enum State : unsigned char {Accepted, Reserved, Retired};
    explicit AcceptedAccessView(std::shared_ptr<const std::atomic<State>> state):m_state(std::move(state)) {}
    std::shared_ptr<const std::atomic<State>> m_state;
};

/** Explicit per-call authority for one reserved probe, including rollback retry.
 * Cancellation requests rollback; it does not revoke the authority to restore.
 * Successful retirement revokes it before accepted observers are admitted.
 * It retains metadata only and cannot authorize another Scheduler or thread. */
class AcceptedAccessPermit {
public:
    AcceptedAccessPermit()=default;
    bool allows(const AcceptedAccessView& view) const noexcept {
        return m_state && m_state==view.m_state && m_owner==std::this_thread::get_id() &&
            m_active && m_active->load(std::memory_order_acquire) &&
            m_state->load(std::memory_order_acquire)==AcceptedAccessView::Reserved;
    }
private:
    friend class Scheduler;
    AcceptedAccessPermit(const AcceptedAccessView& view,std::shared_ptr<const std::atomic<bool>> active)
        :m_state(view.m_state),m_active(std::move(active)),m_owner(std::this_thread::get_id()) {}
    std::shared_ptr<const std::atomic<AcceptedAccessView::State>> m_state;
    std::shared_ptr<const std::atomic<bool>> m_active;
    std::thread::id m_owner;
};
}
