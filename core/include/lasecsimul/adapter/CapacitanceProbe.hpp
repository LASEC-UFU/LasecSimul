/* A medicao da capacitancia que o circuito pendura em pinos: um botao capacitivo, um dedo (um capacitor por uma
 * chave), um capacitor. Serve a qualquer adaptador de MCU com sensor de toque: o ESP32 e o ESP32-S3 (mcu-adapters/
 * espressif-common), e o TSC do STM32 e o QTouch do AVR quando vierem. O adaptador so' liga cada slot a um pino.
 *
 * Cada medicao dirige o pino por 1 us para longe da tensao em que esta', atraves de 1 MOhm (uma fonte limitada, como a
 * do chip), e le a tensao em T0, T0 + H e T0 + 2H (H = 0,5 us). O pino vai a V(t) = Vf + (V0 - Vf) e^(-t/tau), e
 * q = e^(-H/tau) = (V2 - V1) / (V1 - V0). Quando tau e' curto (q < 1/2), as tres leituras dao tambem o fim Vf; a
 * resistencia vista pelo pino e' a da fonte em paralelo com o que o circuito liga nele, R (Vf - V0) / (alvo - V0), e
 * C = tau / essa resistencia: a fuga de 10 MOhm de um pino de entrada nao vira capacitancia, e um pino sem capacitancia
 * chega a Vf na hora (C = 0). Quando tau e' longo, C sai da inclinacao inicial, (alvo - V0) / (R C), que a fuga nao
 * muda. Se o circuito segura o pino longe do alvo (Vf nem na metade do caminho), C e' enorme, como no chip, onde o
 * oscilador do toque para.
 *
 * As tensoes sao as que o Core entrega depois de cada solucao (voltageOf: a ultima conhecida do pino). Cada instante
 * de leitura tem a sua solucao: em T0 uma fonte desprezivel (1 POhm) e' armada so' para isso; em T0 + H e T0 + 2H o R
 * muda em 1e-9; e a leitura e' feita 1 ns depois, antes de qualquer outra solucao.
 *
 * Uso: start() quando o firmware (o QEMU) pede uma medicao; advance() no despertar do modulo (dueNs()), com a ultima
 * tensao de cada pino; depois de cada chamada, drive(slot) diz como dirigir o pino do slot. */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace lasecsimul::adapter {

template <size_t Slots>
class CapacitanceProbe {
    static_assert(Slots <= 32, "a mascara de um pedido tem 32 bits");

public:
    static constexpr double kProbeOhms = 1'000'000.0;
    static constexpr double kArmOhms = 1e15;
    static constexpr uint64_t kHalfNs = 500; // H
    static constexpr uint64_t kNever = std::numeric_limits<uint64_t>::max();

    struct Drive {
        bool active = false;
        double volts = 0.0;
        double ohms = 0.0;
    };

    explicit CapacitanceProbe(double supplyVolts = 3.3) : m_supply(supplyVolts) {}

    static constexpr size_t slots() { return Slots; }
    static constexpr uint32_t allSlots() { return Slots == 32 ? ~0u : (1u << Slots) - 1u; }

    void reset() { *this = CapacitanceProbe(m_supply); }

    // Um pedido novo encerra o anterior. `mask`: os slots a medir; `seq`: o numero que doneSeq() devolve quando acabar.
    void start(uint32_t mask, uint32_t seq, uint64_t nowNs) {
        mask &= allSlots();
        if (trace())
            std::fprintf(stderr, "[TOUCH] start seq=%u mask=%04x now=%llu\n", seq, mask, static_cast<unsigned long long>(nowNs));
        driveAll(0.0);
        m_seq = seq;
        m_mask = mask;
        if (mask == 0) {
            m_stage = Stage::Idle;
            m_dueNs = kNever;
            m_doneSeq = seq;
            return;
        }
        for (uint32_t slot = 0; slot < Slots; ++slot)
            if (mask & (1u << slot)) m_pins[slot].target = 0.0; // a fonte armada so' faz haver uma solucao em T0
        m_stage = Stage::Armed;
        m_dueNs = addDelay(nowNs, 1);
        driveAll(kArmOhms);
    }

    // As etapas no tempo. `voltageOf(slot)`: a ultima tensao que o Core entregou do pino do slot.
    template <class VoltageOf>
    void advance(uint64_t nowNs, VoltageOf&& voltageOf) {
        if (m_dueNs == kNever || nowNs < m_dueNs) return;
        const auto each = [&](auto&& f) {
            for (uint32_t slot = 0; slot < Slots; ++slot)
                if (m_mask & (1u << slot)) f(slot, m_pins[slot], static_cast<double>(voltageOf(slot)));
        };
        switch (m_stage) {
            case Stage::Armed: // V0, e liga para o trilho mais longe dela
                each([&](uint32_t, Pin& p, double v) {
                    p.v0 = v;
                    p.target = v < m_supply / 2 ? m_supply : 0.0;
                });
                m_stage = Stage::On; // a fonte liga agora, T0 + 1 ns: as leituras seguintes vem H e 2H depois disso
                m_dueNs = addDelay(nowNs, kHalfNs);
                driveAll(kProbeOhms);
                break;
            case Stage::On: // uma solucao em T0 + H
                m_stage = Stage::Half;
                m_dueNs = addDelay(nowNs, 1);
                driveAll(kProbeOhms * (1.0 + 1e-9));
                break;
            case Stage::Half: // V1, e uma solucao em T0 + 2H
                each([](uint32_t, Pin& p, double v) { p.v1 = v; });
                m_stage = Stage::Full;
                m_dueNs = addDelay(nowNs, kHalfNs - 1);
                break;
            case Stage::Full:
                m_stage = Stage::End;
                m_dueNs = addDelay(nowNs, 1);
                driveAll(kProbeOhms * (1.0 + 2e-9));
                break;
            case Stage::End: // V2: desliga e calcula
                each([&](uint32_t slot, Pin& p, double v) { p.tenthsPf = estimate(slot, p, v); });
                m_stage = Stage::Idle;
                m_dueNs = kNever;
                driveAll(0.0);
                m_doneSeq = m_seq;
                break;
            default:
                m_dueNs = kNever;
                break;
        }
    }

    bool measuring() const { return m_stage != Stage::Idle; }
    uint64_t dueNs() const { return m_dueNs; }
    uint32_t doneSeq() const { return m_doneSeq; }
    uint16_t tenthsPf(uint32_t slot) const { return slot < Slots ? m_pins[slot].tenthsPf : 0; }
    // Como dirigir o pino do slot agora (inativo: o pino fica com o circuito).
    const Drive& drive(uint32_t slot) const { return m_drives[slot]; }

private:
    enum class Stage : uint8_t { Idle, Armed, On, Half, Full, End };
    struct Pin {
        double target = 0.0;
        double v0 = 0.0, v1 = 0.0;
        uint16_t tenthsPf = 0; // a capacitancia externa da ultima medicao, 0,1 pF
    };
    static constexpr uint16_t kHuge = 65535; // 6553,5 pF: segurado

    uint16_t estimate(uint32_t slot, const Pin& p, double v2) const {
        const double swing = p.target - p.v0, d1 = p.v1 - p.v0, d2 = v2 - p.v1;
        const double halfSeconds = static_cast<double>(kHalfNs) * 1e-9;
        double farads = 0.0;
        bool held = std::abs(swing) < 1e-6 || d1 / swing < 1e-9; // nao andou
        if (!held) {
            const double q = std::max(d2 / d1, 0.0);
            if (q < 0.5) {
                // Rapido (tau < H / ln 2): os tres pontos dao o fim, e a fuga do circuito sai da resistencia.
                const double reach = d1 / (1.0 - q) / swing; // (Vf - V0) / (alvo - V0)
                held = reach < 0.5;                          // o circuito segura o pino longe do alvo
                if (!held && q > 1e-9) farads = -halfSeconds / std::log(q) / (kProbeOhms * std::min(reach, 1.0));
            } else {
                // Lento: a inclinacao inicial, (alvo - V0) / (R C), que a fuga nao muda; o fim estimado por tres pontos
                // quase em linha reta ficaria a merce do erro do integrador.
                const double ratio = (v2 - p.target) / (p.v0 - p.target);
                held = ratio >= 1.0;
                if (!held) farads = -2.0 * halfSeconds / (kProbeOhms * std::log(ratio));
            }
        }
        const uint16_t tenths = held ? kHuge : static_cast<uint16_t>(std::lround(std::clamp(farads * 1e13, 0.0, 65535.0)));
        if (trace())
            std::fprintf(stderr, "[TOUCH] slot=%u v=%.6f %.6f %.6f alvo=%.1f C=%.2f pF\n", slot, p.v0, p.v1, v2, p.target,
                         tenths / 10.0);
        return tenths;
    }

    static uint64_t addDelay(uint64_t now, uint64_t delay) { return now > kNever - delay ? kNever : now + delay; }
    static bool trace() {
        static const bool enabled = [] {
            const char* value = std::getenv("LASECSIMUL_TOUCH_TRACE");
            return value && *value && value[0] != '0';
        }();
        return enabled;
    }
    void driveAll(double ohms) {
        for (uint32_t slot = 0; slot < Slots; ++slot)
            if (m_mask & (1u << slot)) m_drives[slot] = Drive{ohms > 0.0, m_pins[slot].target, ohms};
    }

    double m_supply;
    Stage m_stage = Stage::Idle;
    std::array<Pin, Slots> m_pins{};
    std::array<Drive, Slots> m_drives{};
    uint32_t m_mask = 0;
    uint32_t m_seq = 0;     // o pedido em curso
    uint32_t m_doneSeq = 0; // o ultimo pedido medido
    uint64_t m_dueNs = kNever;
};

} // namespace lasecsimul::adapter
