/* Uma porta serial do MCU sem pinos: o CDC de um USB de dispositivo (o USB Serial/JTAG e o OTG do ESP32-S3; o USB do STM32 e do
 * ATmega32U4 quando vierem). O monitor serial do LasecSimul a abre como qualquer USART (`uart{N}_*` no Core), e o que o
 * firmware manda nao passa por fio nenhum: no USB de verdade os bytes vao em pacotes ao computador.
 *
 * O contrato com o QEMU, igual para qualquer chip:
 *  - o QEMU escreve no endereco da porta (o adaptador escolhe um livre) o que o firmware mandou, ate' 7 bytes por escrita:
 *    os bytes em [55:0], o primeiro em [7:0], e quantos em [59:56] (packTx);
 *  - o que o monitor injeta vai ao firmware como bytes de USART com o indice da porta (LSDN_GUEST_EVENT_UART_RX, o
 *    evento de C2A 2 no QEMU), sem tempo de bit: o modelo do USB no QEMU guarda e entrega em pacotes.
 *
 * O adaptador liga as funcoes do modulo (mcu_abi.h) a estas: fromGuest na escrita, drainMonitor e dropped no monitor,
 * inject na injecao, e esvazia pendingRx() em drain_guest_events. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

namespace lasecsimul::adapter {

class VirtualSerial {
public:
    static constexpr size_t kMonitorLimit = 64 * 1024; // o monitor e' lido a cada 0,5 s; o excesso e' contado
    static constexpr size_t kRxLimit = 4096;           // o que ainda nao foi ao QEMU

    static constexpr uint64_t packTx(const uint8_t* bytes, unsigned count) {
        uint64_t word = static_cast<uint64_t>(count > 7 ? 7 : count) << 56;
        for (unsigned i = 0; i < count && i < 7; ++i) word |= static_cast<uint64_t>(bytes[i]) << (8 * i);
        return word;
    }

    void reset() { *this = VirtualSerial(); }

    // Uma escrita do QEMU: o que o firmware mandou.
    void fromGuest(uint64_t word) {
        const unsigned count = static_cast<unsigned>((word >> 56) & 0xFu);
        for (unsigned i = 0; i < count && i < 7; ++i) push(m_txMonitor, m_txDropped, static_cast<uint8_t>(word >> (8 * i)));
    }

    // O monitor manda bytes ao firmware; devolve quantos couberam.
    size_t inject(const uint8_t* bytes, size_t count) {
        size_t accepted = 0;
        for (; accepted < count && m_rx.size() < kRxLimit; ++accepted) {
            m_rx.push_back(bytes[accepted]);
            push(m_rxMonitor, m_rxDropped, bytes[accepted]);
        }
        return accepted;
    }

    bool drainMonitor(bool tx, uint8_t& out) {
        std::deque<uint8_t>& monitor = tx ? m_txMonitor : m_rxMonitor;
        if (monitor.empty()) return false;
        out = monitor.front();
        monitor.pop_front();
        return true;
    }

    uint32_t dropped(bool tx) const { return tx ? m_txDropped : m_rxDropped; }
    std::deque<uint8_t>& pendingRx() { return m_rx; }

private:
    static void push(std::deque<uint8_t>& monitor, uint32_t& dropped, uint8_t byte) {
        if (monitor.size() >= kMonitorLimit) {
            monitor.pop_front();
            ++dropped;
        }
        monitor.push_back(byte);
    }

    std::deque<uint8_t> m_txMonitor, m_rxMonitor, m_rx;
    uint32_t m_txDropped = 0, m_rxDropped = 0;
};

} // namespace lasecsimul::adapter
