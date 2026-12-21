#pragma once

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include "InstrumentHistorySnapshot.hpp"
#include "components/meters/HistoryRetentionGuard.hpp"

namespace lasecsimul::session {

struct InstrumentCaptureView {
    uint32_t subscriptionId = 0;
    bool ready = false, closed = false;
    uint64_t startSeq = 0, acknowledgedToSeq = 0, deliveredToSeq = 0;
    std::shared_ptr<const InstrumentHistorySnapshot> snapshot;
    uint64_t requiredUntilNs = 0;
};

/** Owner-thread leases. Reading never releases rows; only a delivered-prefix ACK does. */
class InstrumentHistoryCaptures {
    struct Epoch;
    struct Subscription {
        std::shared_ptr<Epoch> epoch;
        bool ready = false;
        uint64_t start = 0, acknowledged = 0, delivered = 0;
        std::string key;
        uint64_t requiredUntil = 0;
    };
    struct Epoch {
        uint32_t component = 0;
        uint64_t reservedBytes = 0, capacity = 0;
        std::function<ComponentTelemetryHistoryStats()> stats;
        std::function<InstrumentHistorySnapshot()> read;
        std::shared_ptr<components::HistoryRetentionGuard> guard;
        std::shared_ptr<const InstrumentHistorySnapshot> frozen;
        std::vector<uint32_t> subscriptions;
    };
public:
    explicit InstrumentHistoryCaptures(uint64_t budgetBytes = 0):m_budget(budgetBytes) {}

    struct Registration { uint32_t id;std::shared_ptr<components::HistoryRetentionGuard> guard;bool created=false; };
    Registration subscribe(uint32_t component,uint64_t capacity,uint64_t maximumStateBytes,
        std::function<ComponentTelemetryHistoryStats()> stats,std::function<InstrumentHistorySnapshot()> read,
        std::function<uint64_t()> clock,bool closed,const std::string& key = {},uint64_t issuedUntil = 0) {
        if(key.size()>128) throw std::invalid_argument("chave de captura excede 128 bytes");
        if(!key.empty()) {
            if(const auto found=m_keys.find(key);found!=m_keys.end()) {
                const auto& sub=find(found->second);
                if(sub.epoch->component!=component) throw std::invalid_argument("chave pertence a outro instrumento");
                return {found->second,sub.epoch->guard};
            }
        }
        if(m_subscriptions.size()>=4096 || m_nextId==UINT32_MAX)
            throw std::runtime_error("limite de assinaturas de historico nativo atingido");
        std::shared_ptr<Epoch> epoch;
        if(const auto found=m_current.find(component);found!=m_current.end()) epoch=found->second;
        else {
            if(capacity<2 || !maximumStateBytes || maximumStateBytes>m_budget-m_reserved)
                throw std::runtime_error("captura nativa excede scopeHistoryBytes do ResourceBudget");
            epoch=std::make_shared<Epoch>();epoch->component=component;epoch->capacity=capacity;
            epoch->reservedBytes=maximumStateBytes;epoch->stats=std::move(stats);epoch->read=std::move(read);
            epoch->guard=std::make_shared<components::HistoryRetentionGuard>();epoch->guard->capacity=capacity;
            epoch->guard->clock=std::move(clock);epoch->guard->watching=true;
            epoch->guard->beforeChange=[this,weak=std::weak_ptr<Epoch>(epoch)] {
                if(const auto active=weak.lock()) close(active);
            };
            m_reserved+=maximumStateBytes;m_current.emplace(component,epoch);
        }
        const uint32_t id=++m_nextId;
        m_subscriptions.emplace(id,Subscription{epoch,false,0,0,0,key,issuedUntil});epoch->subscriptions.push_back(id);
        ++m_pending;
        if(!key.empty()) m_keys.emplace(key,id);
        if(closed) close(epoch);
        return {id,epoch->guard,true};
    }

    std::optional<uint64_t> advanceLimit(uint64_t now,uint64_t accepted,uint64_t issuedUntil = 0) {
        std::optional<uint64_t> deadline;
        for(const auto& [component,epoch]:m_current) {
            const auto stats=epoch->stats();
            const uint64_t interval=std::max<uint64_t>(1,stats.sampleIntervalNs);
            for(uint32_t id:epoch->subscriptions) {
                auto& sub=m_subscriptions.at(id);
                if(sub.ready)continue;
                sub.requiredUntil=std::max(sub.requiredUntil,issuedUntil);
                const uint64_t delta=sub.requiredUntil>stats.latestNs ? sub.requiredUntil-stats.latestNs : 0;
                const uint64_t required=std::max<uint64_t>(1,delta/interval+(delta%interval!=0));
                if(now==accepted && stats.bufferedSamples && stats.latestNs<=now && required<epoch->capacity) {
                    // Keep the newest row and enough free slots for previously
                    // issued work. Do not promise prehistory that needs those slots.
                    const uint64_t retained=epoch->capacity-required;
                    const uint64_t start=std::max(stats.fromSeq,stats.toSeq>retained ? stats.toSeq-retained : 0);
                    sub.ready=true;sub.start=sub.acknowledged=sub.delivered=start;
                    --m_pending;
                } else {
                    uint64_t limit=std::max(now,sub.requiredUntil);
                    // Empty initialization may progress by one sampling period;
                    // every permission it receives is included in admission.
                    if(limit==now && now==accepted)
                        limit=interval>UINT64_MAX-now ? UINT64_MAX : now+interval;
                    sub.requiredUntil=std::max(sub.requiredUntil,limit);
                    deadline=deadline?std::min(*deadline,limit):limit;
                }
            }
            if(epoch->guard->retaining && stats.generation!=epoch->guard->generation)
                throw std::logic_error("epoca de captura nativa mudou sem fechamento");
            updateGuard(epoch,stats.generation);
            if(!epoch->guard->retaining) continue;
            if(stats.generation!=epoch->guard->generation || stats.toSeq<epoch->guard->protectedFromSeq)
                throw std::logic_error("epoca de captura nativa mudou sem fechamento");
            const uint64_t used=stats.toSeq-epoch->guard->protectedFromSeq;
            if(used>epoch->capacity) throw std::logic_error("credito de captura nativa ultrapassado");
            const uint64_t available=epoch->capacity-used;
            uint64_t limit=available>(UINT64_MAX-stats.latestNs)/interval ? UINT64_MAX : stats.latestNs+available*interval;
            // A CPU completes whole cycles. Previously issued work can finish
            // just after the nominal sample boundary; catching up inside the
            // unused interval does not acquire or overwrite another row.
            if(issuedUntil>limit) {
                if(interval<=UINT64_MAX-limit && issuedUntil>=limit+interval)
                    throw std::logic_error("trabalho emitido ultrapassou a proxima amostra protegida");
                limit=issuedUntil;
            }
            deadline=deadline?std::min(*deadline,limit):limit;
        }
        return deadline;
    }

    InstrumentCaptureView view(uint32_t id) {
        auto& sub=find(id);const auto& epoch=sub.epoch;
        InstrumentCaptureView result{id,sub.ready,static_cast<bool>(epoch->frozen),sub.start,sub.acknowledged,sub.delivered,{}};
        result.requiredUntilNs=sub.requiredUntil;
        if(sub.ready) result.snapshot=epoch->frozen ? epoch->frozen : std::make_shared<InstrumentHistorySnapshot>(epoch->read());
        return result;
    }

    void delivered(uint32_t id,uint64_t generation,uint64_t from,uint64_t to) {
        auto& sub=find(id);const auto& epoch=sub.epoch;
        const auto stats=epoch->frozen?epoch->frozen->stats:epoch->stats();
        if(!sub.ready || generation!=stats.generation || from<sub.start || from>sub.delivered ||
            to<from || to>stats.sealedToSeq)
            throw std::invalid_argument("faixa entregue nao pertence ao prefixo fechado da captura");
        sub.delivered=std::max(sub.delivered,to);
    }

    bool acknowledge(uint32_t id,uint64_t generation,uint64_t to) {
        const auto found=m_subscriptions.find(id);if(found==m_subscriptions.end()) return false;
        auto& sub=found->second;const auto& epoch=sub.epoch;
        const auto stats=epoch->frozen?epoch->frozen->stats:epoch->stats();
        if(!sub.ready || generation!=stats.generation || to<sub.acknowledged || to>sub.delivered) return false;
        sub.acknowledged=to;
        if(!epoch->frozen) updateGuard(epoch,stats.generation);
        return true;
    }

    bool unsubscribe(uint32_t id) {
        const auto found=m_subscriptions.find(id);if(found==m_subscriptions.end()) return false;
        auto epoch=found->second.epoch;
        if(!found->second.ready)--m_pending;
        if(!found->second.key.empty()) m_keys.erase(found->second.key);
        m_subscriptions.erase(found);
        std::erase(epoch->subscriptions,id);
        if(epoch->subscriptions.empty()) {
            epoch->guard->retaining=epoch->guard->watching=false;m_reserved-=epoch->reservedBytes;
            const auto current=m_current.find(epoch->component);
            if(current!=m_current.end() && current->second==epoch) m_current.erase(current);
        } else if(!epoch->frozen) updateGuard(epoch,epoch->stats().generation);
        return true;
    }

    bool unsubscribe(const std::string& key) {
        const auto found=m_keys.find(key);
        return found!=m_keys.end() && unsubscribe(found->second);
    }

    void closeComponent(uint32_t component) {
        const auto found=m_current.find(component);if(found!=m_current.end()) close(found->second);
    }
    void closeAll() { while(!m_current.empty()) close(m_current.begin()->second); }
    uint64_t reservedBytes() const { return m_reserved; }
    bool hasPending() const { return m_pending!=0; }
    bool hasActive() const { return !m_current.empty(); }

private:
    Subscription& find(uint32_t id) {
        const auto found=m_subscriptions.find(id);
        if(found==m_subscriptions.end()) throw std::invalid_argument("assinatura de historico nativo ausente");
        return found->second;
    }
    void updateGuard(const std::shared_ptr<Epoch>& epoch,uint64_t generation) {
        uint64_t minimum=UINT64_MAX;
        for(uint32_t id:epoch->subscriptions) {
            const auto& sub=m_subscriptions.at(id);if(sub.ready) minimum=std::min(minimum,sub.acknowledged);
        }
        epoch->guard->generation=generation;epoch->guard->protectedFromSeq=minimum;
        epoch->guard->retaining=minimum!=UINT64_MAX;
    }
    void close(std::shared_ptr<Epoch> epoch) {
        if(epoch->frozen) return;
        auto frozen=std::make_shared<InstrumentHistorySnapshot>(epoch->read());
        if(frozen->state.size()>epoch->reservedBytes)
            throw std::logic_error("snapshot nativo excedeu a reserva da captura");
        frozen->stats.sealedToSeq=frozen->stats.toSeq;
        for(uint32_t id:epoch->subscriptions) {
            auto& sub=m_subscriptions.at(id);
            if(!sub.ready) {sub.ready=true;--m_pending;sub.start=sub.acknowledged=sub.delivered=frozen->stats.fromSeq;}
        }
        epoch->frozen=std::move(frozen);epoch->guard->retaining=epoch->guard->watching=false;
        const auto current=m_current.find(epoch->component);
        if(current!=m_current.end() && current->second==epoch) m_current.erase(current);
    }
    uint64_t m_budget=0,m_reserved=0;
    uint32_t m_nextId=0;
    uint32_t m_pending=0;
    std::map<uint32_t,std::shared_ptr<Epoch>> m_current;
    std::map<uint32_t,Subscription> m_subscriptions;
    std::map<std::string,uint32_t> m_keys;
};

} // namespace lasecsimul::session
