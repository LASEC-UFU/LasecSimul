#pragma once

#include <cstdint>
#include <functional>
#include <stdexcept>

namespace lasecsimul::components {

/** Owner-thread protection of the oldest unacknowledged native row. */
struct HistoryRetentionGuard {
    bool retaining = false;
    bool watching = false;
    uint64_t generation = 0;
    uint64_t protectedFromSeq = 0;
    uint64_t capacity = 0;
    std::function<uint64_t()> clock;
    std::function<void()> beforeChange;

    void beforeRecord(uint64_t epoch, uint64_t nextSeq, uint64_t timestampNs) const {
        if (!retaining) return;
        if (epoch != generation || nextSeq < protectedFromSeq || nextSeq - protectedFromSeq >= capacity)
            throw std::logic_error("historico nativo tentou sobrescrever linha nao confirmada");
        if (clock && timestampNs > clock())
            throw std::logic_error("historico nativo recebeu amostra alem do tempo aceito do Core");
    }

    void changingHistory() { if (watching && beforeChange) beforeChange(); }
};

} // namespace lasecsimul::components
