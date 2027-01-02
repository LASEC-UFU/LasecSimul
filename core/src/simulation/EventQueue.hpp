#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace lasecsimul::simulation {

/** Fila de eventos do Scheduler, por (instante, ordem de agendamento). Cada evento fica num slot fixo e o heap
 * so' move chaves de 24 bytes: um temporizador (Timer) muda de instante ou sai da fila no lugar, sem deixar para
 * tras um evento vencido que ainda custaria um passo inteiro da simulacao. Sem sincronizacao propria. */
class EventQueue {
public:
    using Callback = std::function<void()>;
    static constexpr uint32_t kNone = UINT32_MAX;
    enum class Origin : uint8_t {
        Timer, Component, ScheduleAt, ScheduleAtInWindow, ScheduleEvent,
        ScheduleEventUnlocked, ComponentCallback
    };

    /** Um despertar reutilizavel: o callback e' alocado uma vez e o dono so' troca o instante. Cabe no maximo uma
     * vez na fila. Quem o armou por ultimo e' quem tem a maior `version` (ver Scheduler::setTimer). */
    class Timer {
    public:
        explicit Timer(Callback callback,bool afterSettled=false)
            : m_callback(std::move(callback)),m_afterSettled(afterSettled) {}

    private:
        friend class EventQueue;
        friend class Scheduler;
        const Callback m_callback;
        const bool m_afterSettled;
        uint64_t m_version = 0;
        uint32_t m_slot = kNone;
    };

    struct Event {
        uint64_t timeNs = 0;
        // For a component event this is dirtied at dispatch; for an attributed
        // callback it records the origin only. markComponentDirty distinguishes the two.
        uint32_t componentIndex = kNone;
        bool markComponentDirty = false;
        Origin origin = Origin::ScheduleAt;
        bool hard = false;
        bool quiet = false;           // nao alcanca entrada de MCU nenhuma (LockstepSync::Quiet)
        Callback callback;            // evento avulso
        std::shared_ptr<Timer> timer; // ou um temporizador
    };

    bool empty() const { return m_all.keys.empty(); }
    size_t size() const { return m_all.keys.size(); }
    uint64_t nextTimeNs() const { return m_all.keys.empty() ? UINT64_MAX : m_all.keys.front().timeNs; }
    uint64_t nextHardTimeNs() const { return m_hard.keys.empty() ? UINT64_MAX : m_hard.keys.front().timeNs; }
    /** O proximo evento que pode chegar a uma entrada de MCU (todos menos os LockstepSync::Quiet). */
    uint64_t nextLoudTimeNs() const { return m_loud.keys.empty() ? UINT64_MAX : m_loud.keys.front().timeNs; }
    uint32_t nextLoudComponentIndex() const { return m_loud.keys.empty() ? kNone : m_slots[m_loud.keys.front().slot].event.componentIndex; }
    Origin nextLoudOrigin() const { return m_loud.keys.empty() ? Origin::ScheduleAt : m_slots[m_loud.keys.front().slot].event.origin; }
    bool nextLoudIsTimer() const { return !m_loud.keys.empty() && m_slots[m_loud.keys.front().slot].event.timer != nullptr; }
    bool nextLoudIsHard() const { return !m_loud.keys.empty() && m_slots[m_loud.keys.front().slot].event.hard; }
    bool nextLoudAfterSettled() const {
        return nextLoudIsTimer() && m_slots[m_loud.keys.front().slot].event.timer->m_afterSettled;
    }
    uint32_t nextComponentIndex() const { return m_slots[m_all.keys.front().slot].event.componentIndex; }
    bool nextIsTimer() const { return !m_all.keys.empty() && m_slots[m_all.keys.front().slot].event.timer != nullptr; }
    uint64_t nextTimerTimeNs() const {
        uint64_t result=UINT64_MAX;
        for(const auto& slot:m_slots)if(slot.event.timer)result=std::min(result,slot.event.timeNs);
        return result;
    }
    bool nextAfterSettled() const {
        return nextIsTimer() && m_slots[m_all.keys.front().slot].event.timer->m_afterSettled;
    }
    std::shared_ptr<Timer> nextTimer() const { return m_slots[m_all.keys.front().slot].event.timer; }

    void push(uint64_t timeNs, uint32_t componentIndex, Callback callback, bool hard, bool quiet = false,
              bool markComponentDirty=false,Origin origin=Origin::ScheduleAt) {
        insert(Event{timeNs, componentIndex, markComponentDirty, origin, hard, quiet && !hard, std::move(callback), nullptr});
    }

    /** Arma (ou rearma) o temporizador; `timeNs` UINT64_MAX o tira da fila. */
    void set(const std::shared_ptr<Timer>& timer, uint64_t timeNs, bool hard, bool quiet = false) {
        const uint32_t slot = timer->m_slot;
        quiet = quiet && !hard;
        if (timeNs == UINT64_MAX) {
            if (slot != kNone) take(slot);
            return;
        }
        if (slot == kNone) {
            timer->m_slot = insert(Event{timeNs, kNone, false, Origin::Timer, hard, quiet, {}, timer});
            return;
        }
        Slot& entry = m_slots[slot];
        const uint64_t sequence = m_nextSequence++;
        entry.event.timeNs = timeNs;
        m_all.move(m_slots, slot, timeNs, sequence, &Slot::position);
        if (hard && entry.event.hard) m_hard.move(m_slots, slot, timeNs, sequence, &Slot::hardPosition);
        else if (hard) m_hard.insert(m_slots, slot, timeNs, sequence, &Slot::hardPosition);
        else if (entry.event.hard) m_hard.remove(m_slots, slot, &Slot::hardPosition);
        entry.event.hard = hard;
        if (!quiet && !entry.event.quiet) m_loud.move(m_slots, slot, timeNs, sequence, &Slot::loudPosition);
        else if (!quiet) m_loud.insert(m_slots, slot, timeNs, sequence, &Slot::loudPosition);
        else if (!entry.event.quiet) m_loud.remove(m_slots, slot, &Slot::loudPosition);
        entry.event.quiet = quiet;
    }

    Event popNext() { return take(m_all.keys.front().slot); }

    void clear() {
        for (Slot& slot : m_slots)
            if (slot.event.timer) slot.event.timer->m_slot = kNone;
        m_slots.clear();
        m_free.clear();
        m_all.keys.clear();
        m_hard.keys.clear();
        m_loud.keys.clear();
        m_nextSequence = 0;
    }

private:
    struct Slot {
        Event event;
        uint32_t position = kNone;
        uint32_t hardPosition = kNone;
        uint32_t loudPosition = kNone;
    };
    struct Key {
        uint64_t timeNs;
        uint64_t sequence;
        uint32_t slot;
        bool before(const Key& other) const {
            return timeNs != other.timeNs ? timeNs < other.timeNs : sequence < other.sequence;
        }
    };
    /** Heap binario que anota em cada slot onde a chave dele esta'. */
    struct Heap {
        using Position = uint32_t Slot::*;
        std::vector<Key> keys;

        void place(std::vector<Slot>& slots, size_t at, const Key& key, Position position) {
            keys[at] = key;
            slots[key.slot].*position = static_cast<uint32_t>(at);
        }
        void settle(std::vector<Slot>& slots, size_t at, const Key& key, Position position) {
            while (at > 0) {
                const size_t parent = (at - 1) / 2;
                if (!key.before(keys[parent])) break;
                place(slots, at, keys[parent], position);
                at = parent;
            }
            for (;;) {
                size_t child = 2 * at + 1;
                if (child >= keys.size()) break;
                if (child + 1 < keys.size() && keys[child + 1].before(keys[child])) ++child;
                if (!keys[child].before(key)) break;
                place(slots, at, keys[child], position);
                at = child;
            }
            place(slots, at, key, position);
        }
        void insert(std::vector<Slot>& slots, uint32_t slot, uint64_t timeNs, uint64_t sequence, Position position) {
            const Key key{timeNs, sequence, slot};
            keys.push_back(key);
            settle(slots, keys.size() - 1, key, position);
        }
        void move(std::vector<Slot>& slots, uint32_t slot, uint64_t timeNs, uint64_t sequence, Position position) {
            settle(slots, slots[slot].*position, Key{timeNs, sequence, slot}, position);
        }
        void remove(std::vector<Slot>& slots, uint32_t slot, Position position) {
            const size_t at = slots[slot].*position;
            const Key last = keys.back();
            keys.pop_back();
            slots[slot].*position = kNone;
            if (last.slot != slot) settle(slots, at, last, position);
        }
    };

    uint32_t insert(Event event) {
        uint32_t slot;
        if (m_free.empty()) {
            slot = static_cast<uint32_t>(m_slots.size());
            m_slots.emplace_back();
        } else {
            slot = m_free.back();
            m_free.pop_back();
        }
        const uint64_t sequence = m_nextSequence++;
        m_slots[slot].event = std::move(event);
        const Event& stored = m_slots[slot].event;
        m_all.insert(m_slots, slot, stored.timeNs, sequence, &Slot::position);
        if (stored.hard) m_hard.insert(m_slots, slot, stored.timeNs, sequence, &Slot::hardPosition);
        if (!stored.quiet) m_loud.insert(m_slots, slot, stored.timeNs, sequence, &Slot::loudPosition);
        return slot;
    }

    Event take(uint32_t slot) {
        Slot& entry = m_slots[slot];
        m_all.remove(m_slots, slot, &Slot::position);
        if (entry.event.hard) m_hard.remove(m_slots, slot, &Slot::hardPosition);
        if (!entry.event.quiet) m_loud.remove(m_slots, slot, &Slot::loudPosition);
        Event event = std::move(entry.event);
        entry.event = {};
        if (event.timer) event.timer->m_slot = kNone;
        m_free.push_back(slot);
        return event;
    }

    std::vector<Slot> m_slots;
    std::vector<uint32_t> m_free;
    Heap m_all;
    Heap m_hard; // so' os rigidos (ver LockstepSync): o proximo deles limita o horizonte do guest
    Heap m_loud; // todos menos os quietos: com uma interrupcao armada, o proximo deles limita o horizonte
    uint64_t m_nextSequence = 0;
};

} // namespace lasecsimul::simulation
