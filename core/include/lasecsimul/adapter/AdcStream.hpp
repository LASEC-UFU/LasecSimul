/* As conversoes de um ADC que roda sozinho, com DMA: o I2S0 do ESP32 no modo ADC, o controlador digital (APB_SARADC) do
 * ESP32-S3, e o ADC com DMA do STM32 ou o modo livre do AVR quando vierem. O firmware (no QEMU) diz quando comeca (t0), o
 * periodo como uma fracao exata de ns (num / den: sem deriva numa captura longa) e a sequencia de pinos; o Core le a
 * tensao do pino k % len em t0 + ceil(k num / den) e devolve as tensoes, em 0,1 mV, em lotes de ate' tres. O QEMU converte
 * cada uma com a curva do chip e a poe na memoria no instante dela.
 *
 * O adaptador: start/stop quando o QEMU manda; advance no despertar do modulo (dueNs()), com a ultima tensao de cada pino;
 * popBatch() enquanto pending(), para o evento do QEMU. */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

namespace lasecsimul::adapter {

class AdcStream {
public:
    static constexpr size_t kMaxPattern = 32;
    static constexpr size_t kMaxPending = size_t(1) << 16;
    static constexpr uint64_t kNever = std::numeric_limits<uint64_t>::max();

    void reset() { *this = AdcStream(); }

    // Comeca (ou muda): a amostra 0 em t0, as seguintes a cada num / den ns, nos pinos `pins` em ciclo.
    void start(uint64_t t0, uint64_t num, uint64_t den, const uint8_t* pins, uint32_t len) {
        m_on = true;
        m_t0 = t0;
        m_num = std::max<uint64_t>(num, 1);
        m_den = std::max<uint64_t>(den, 1);
        m_len = std::clamp<uint32_t>(len, 1, kMaxPattern);
        std::copy_n(pins, m_len, m_pins.begin());
        m_next = 0;
        m_dueNs = t0;
    }

    void stop() {
        m_on = false;
        m_dueNs = kNever;
    }

    // As amostras vencidas ate' `nowNs`. `voltageOf(pin)`: a ultima tensao do pino.
    template <class VoltageOf>
    void advance(uint64_t nowNs, VoltageOf&& voltageOf) {
        while (m_on && m_dueNs <= nowNs) {
            const double volts = static_cast<double>(voltageOf(m_pins[m_next % m_len]));
            if (m_out.size() < kMaxPending) m_out.push_back(static_cast<uint16_t>(std::lround(std::clamp(volts, 0.0, 6.5535) * 10000.0)));
            ++m_next;
            m_dueNs = m_t0 + mulDivCeil(m_next, m_num, m_den);
        }
    }

    uint64_t dueNs() const { return m_on ? m_dueNs : kNever; }
    bool pending() const { return !m_out.empty(); }

    // Ate' tres amostras: [15:0], [31:16], [47:32]; quantas em [50:48]; o bit 63 diz que ha' amostra. 0: nenhuma.
    uint64_t popBatch() {
        if (m_out.empty()) return 0;
        uint64_t v = 0;
        unsigned n = 0;
        for (; n < 3 && !m_out.empty(); ++n) {
            v |= uint64_t(m_out.front()) << (16 * n);
            m_out.pop_front();
        }
        return v | (uint64_t(n) << 48) | (uint64_t(1) << 63);
    }

    // ceil(a * b / d), com o produto em 128 bits (o quociente cabe em 64).
    static uint64_t mulDivCeil(uint64_t a, uint64_t b, uint64_t d) {
#if defined(_MSC_VER) && !defined(__clang__)
        uint64_t hi = 0;
        const uint64_t lo = _umul128(a, b, &hi);
        const uint64_t sum = lo + (d - 1);
        if (sum < lo) ++hi;
        uint64_t rem = 0;
        return _udiv128(hi, sum, d, &rem);
#else
        return static_cast<uint64_t>((static_cast<unsigned __int128>(a) * b + d - 1) / d);
#endif
    }

private:
    bool m_on = false;
    uint64_t m_t0 = 0, m_num = 1, m_den = 1;
    uint32_t m_len = 1;
    std::array<uint8_t, kMaxPattern> m_pins{};
    uint64_t m_next = 0;
    uint64_t m_dueNs = kNever;
    std::deque<uint16_t> m_out; // 0,1 mV, ainda nao entregues
};

} // namespace lasecsimul::adapter
