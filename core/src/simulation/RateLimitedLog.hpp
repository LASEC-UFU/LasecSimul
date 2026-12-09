#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

namespace lasecsimul::simulation {

/**
 * Porteiro de aviso em caminho quente (solve/stamp/settle): deixa passar no máximo uma ocorrência
 * por intervalo e conta as que segurou, para a próxima linha emitida dizer quantas foram omitidas.
 *
 * Achado 2026-12-09: um grupo dado como singular imprimia uma linha de stderr a CADA solução --
 * centenas de milhares por segundo. A Extension repassa o stderr do Core ao console do VS Code;
 * o fluxo afogou o Extension Host e o renderer (~20 MB de log em 5 min), travou a máquina, e o
 * `fprintf` bloqueado no pipe cheio segurava o mutex do Scheduler, então nem o "Parar" respondia.
 *
 * Thread-safe e sem lock: os grupos são resolvidos em paralelo pelo ThreadPool.
 */
class RateLimitedLog {
public:
    explicit RateLimitedLog(std::chrono::steady_clock::duration interval = std::chrono::seconds(5))
        : m_intervalNs(std::chrono::duration_cast<std::chrono::nanoseconds>(interval).count()) {}

    /** `true` = emita agora; `suppressed` recebe quantas ocorrências foram seguradas desde a última
     * emitida. `false` = só contou esta ocorrência. */
    bool shouldEmit(uint64_t& suppressed) {
        const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        int64_t last = m_lastEmitNs.load(std::memory_order_relaxed);
        if ((last != kNever && now - last < m_intervalNs) ||
            !m_lastEmitNs.compare_exchange_strong(last, now, std::memory_order_acq_rel)) {
            m_suppressed.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        suppressed = m_suppressed.exchange(0, std::memory_order_acq_rel);
        return true;
    }

    /** Intervalo em segundos, para a mensagem ("... nos últimos N s"). */
    double intervalSeconds() const { return static_cast<double>(m_intervalNs) / 1e9; }

private:
    static constexpr int64_t kNever = INT64_MIN;
    const int64_t m_intervalNs;
    std::atomic<int64_t> m_lastEmitNs{kNever};
    std::atomic<uint64_t> m_suppressed{0};
};

} // namespace lasecsimul::simulation
