#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include "Types.hpp"
#include "mcu_abi.h"

namespace lasecsimul {

/**
 * Espelho fiel de `QemuModule` (C:\SourceCode\simulide_2\src\microsim\cores\qemu\qemumodule.h) --
 * intérprete de registrador MMIO de UM periférico concreto (GPIO, IOMUX, I2C, SPI, USART de um
 * chip específico). `memStart`/`memEnd` = faixa de endereço absoluta que esse módulo cobre (ver
 * `IMcuAdapter::memoryRegions()`); `McuComponent`/`QemuArenaBridge::dispatch()` usam isso pra
 * achar qual módulo é dono de cada `regAddr` recebido via `SIM_READ`/`SIM_WRITE`
 * (qemu_arena_abi.h).
 *
 * Deliberadamente CHIP-ESPECÍFICO: cada subclasse concreta (ex: Esp32GpioModule) conhece os
 * offsets de registrador exatos daquele periférico naquele chip -- isso não é generalizável
 * (confirmado lendo hw/gpio/esp32_gpio.c do fork QEMU real: o offset 0x04 só significa
 * "GPIO_OUT_REG" porque é assim que o ESP32 define seu mapa de registradores, nada nisso é
 * universal entre chips). Só `Scheduler`/`BusController`/`Netlist`/IPC/UI precisam ser neutros
 * quanto a chip -- ver `IMcuAdapter.hpp`.
 */
class QemuModule {
public:
    static constexpr uint64_t kNoWakeup = std::numeric_limits<uint64_t>::max();

    /** `kind`/`index` identificam este módulo do MESMO jeito que `MemoryRegion`/`PinMapping` já
     * fazem (ex: ModuleKind::Gpio, índice 0) -- é assim que `McuComponent` acha qual `QemuModule`
     * corresponde a um `PinMapping`, sem precisar perguntar "que chip é esse" pra ninguém. */
    QemuModule(ModuleKind kind, uint32_t index, uint64_t memStart, uint64_t memEnd)
        : m_kind(kind), m_index(index), m_memStart(memStart), m_memEnd(memEnd) {}
    virtual ~QemuModule() = default;

    ModuleKind kind() const { return m_kind; }
    uint32_t index() const { return m_index; }
    uint64_t memStart() const { return m_memStart; }
    uint64_t memEnd() const { return m_memEnd; }
    bool owns(uint64_t address) const { return address >= m_memStart && address <= m_memEnd; }

    virtual void reset() {}

    /** `address` é ABSOLUTO (mesmo espaço de `regAddr` da arena) -- subclasse subtrai `m_memStart`
     * pra achar o offset do registrador, igual ao `m_eventAddress - m_memStart` do SimulIDE real. */
    virtual void writeRegister(uint64_t address, uint64_t value) = 0;
    virtual void writeRegisterAt(uint64_t address, uint64_t value, uint64_t) { writeRegister(address, value); }
    virtual uint64_t readRegister(uint64_t address) = 0;

    /** Ponte genérica pino<->matriz elétrica, usada por `McuComponent::stamp()` -- chamada pra
     * TODO `PinMapping` cujo `moduleKind` aponta pra este módulo, independente de qual chip é.
     * Default (módulo que não é GPIO, ex: I2C/SPI/USART) nunca dirige nada -- só um módulo tipo
     * GPIO faz sentido sobrescrever; é isso que mantém `McuComponent` neutro quanto a chip (ele
     * chama estes 3 métodos genericamente, nunca sabe "é ESP32" ou o que cada bit significa). */
    virtual bool isOutputEnabled(uint32_t) const { return false; }
    virtual bool outputLevel(uint32_t) const { return false; }
    virtual void setInputLevel(uint32_t, bool) {}
    virtual void setInputLevelAt(uint32_t bitOrLine, bool level, uint64_t) { setInputLevel(bitOrLine, level); }
    /** Valor analogico do pad antes da conversao para nivel logico. Modulos antigos continuam
     * funcionando pelo fallback digital; adaptadores com ADC sobrescrevem este metodo. */
    virtual void setInputVoltageAt(uint32_t bitOrLine, double voltage, uint64_t nowNs) {
        setInputLevelAt(bitOrLine, voltage > 1.65, nowNs);
    }

    /** Pull-up/pull-down INTERNO do pino (ex: IO_MUX FUN_PU/FUN_PD do ESP32) -- consultado por
     * `McuComponent::stamp()` SO' quando `isOutputEnabled()` for falso (pino flutuando do ponto de
     * vista do modulo), pra decidir entre puxar fraco pra VDD, pra GND, ou manter o floating
     * generico de sempre (nenhum pull configurado). `PullState::UpAndDown` e' fisicamente valido
     * (dois resistores fracos em direcoes opostas -- resultado real e' so' um divisor de tensao
     * mais forte, nao um erro). Default `None` -- so' um modulo GPIO-like faz sentido sobrescrever;
     * mesma neutralidade de chip que `isOutputEnabled()`/`outputLevel()` ja tem. */
    enum class PullState { None, Up, Down, UpAndDown };
    virtual PullState pullState(uint32_t) const { return PullState::None; }

    /** Estado elétrico de várias linhas de uma vez (mesmos bits de `LSDN_PIN_STATE_*` em
     * mcu_abi.h): `McuComponent` lê assim todo pino deste módulo a cada stamp e antes/depois de
     * cada evento. Default: os métodos por linha acima, `pullState()` só com a linha não dirigida.
     * `QemuModuleProxy` troca por uma chamada só ao plugin quando ele tem `get_pin_states`. */
    static constexpr uint8_t kPinOutputEnabled = 1u << 0;
    static constexpr uint8_t kPinOutputHigh = 1u << 1;
    static constexpr uint8_t kPinPullUp = 1u << 2;
    static constexpr uint8_t kPinPullDown = 1u << 3;
    /** A linha e' dirigida por uma fonte analogica (ver `pinAnalog`), nao pela saida digital. */
    static constexpr uint8_t kPinAnalog = 1u << 4;
    virtual void pinStates(std::span<const uint32_t> bitsOrLines, std::span<uint8_t> out) const {
        for (size_t i = 0; i < bitsOrLines.size() && i < out.size(); ++i) {
            const uint32_t bitOrLine = bitsOrLines[i];
            if (isOutputEnabled(bitOrLine)) {
                out[i] = static_cast<uint8_t>(kPinOutputEnabled | (outputLevel(bitOrLine) ? kPinOutputHigh : 0u));
                continue;
            }
            const PullState pull = pullState(bitOrLine);
            out[i] = static_cast<uint8_t>(
                (pull == PullState::Up || pull == PullState::UpAndDown ? kPinPullUp : 0u) |
                (pull == PullState::Down || pull == PullState::UpAndDown ? kPinPullDown : 0u));
        }
    }
    /** Tensão de vários pads não dirigidos, aplicada na ordem dada -- mesmo efeito de
     * `setInputVoltageAt()` linha a linha (o default). */
    virtual void setInputVoltagesAt(std::span<const uint32_t> bitsOrLines, std::span<const double> voltages,
                                    uint64_t nowNs) {
        for (size_t i = 0; i < bitsOrLines.size() && i < voltages.size(); ++i) {
            setInputVoltageAt(bitsOrLines[i], voltages[i], nowNs);
        }
    }

    /** Modulos com protocolo temporizado (UART/SPI/I2C, timers, PWM) podem pedir um wakeup de
     * simulacao. O Core agenda a chamada e re-estampa o MCU; o modulo continua sem conhecer
     * Scheduler/Netlist e sem depender de built-in. */
    virtual uint64_t nextWakeupDelayNs() const { return kNoWakeup; }
    virtual uint64_t nextWakeupDelayNs(uint64_t) const { return nextWakeupDelayNs(); }
    virtual void onWakeup(uint64_t) {}

    /** Drena UM byte do buffer de MONITOR fora da banda (independente do FIFO real de hardware --
     * ver `UsartState::txMonitor`/`rxMonitor` no adaptador ESP32) -- `tx=true` = lado saída
     * (dispositivo transmitiu), `tx=false` = lado entrada (dispositivo recebeu). Devolve `false`
     * quando o buffer está vazio (`outByte` não tocado). Default "sem monitor nenhum" -- só módulos
     * USART (via `QemuModuleProxy`, que repassa pro `drain_monitor_byte` opcional do `mcu_abi.h`)
     * sobrescrevem de verdade. Usado por `McuComponent::propertyDescriptors()`
     * (`uart{N}_tx_monitor_hex`/`uart{N}_rx_monitor_hex`) pra alimentar "Abrir monitor serial" sem
     * exigir fio nenhum -- mesmo papel do `UsartModule::byteReceived`/`frameSent` reais do SimulIDE
     * (`gui/serial/serialmon.cpp`), só que via polling em vez de callback (não há canal de evento
     * assíncrono Core->Extension pra isto hoje). */
    virtual bool drainMonitorByte(bool /*tx*/, uint8_t& /*outByte*/) { return false; }
    /** Optional atomic batch for a property/RPC drain. Implementations with
     * fallible storage can retain the whole prefix if reading/formatting fails.
     * Legacy modules keep their existing destructive per-byte contract. */
    virtual void beginMonitorDrain(bool /*tx*/) {}
    virtual void endMonitorDrain(bool /*tx*/, bool /*commit*/) {}

    /** Quantos bytes o buffer de monitor descartou por overflow desde o último drain completo do
     * lado pedido (`tx=true`/saída, `tx=false`/entrada) -- só informativo. Default 0. */
    virtual uint32_t monitorDroppedCount(bool /*tx*/) const { return 0; }

    /** Drena UM byte de uma fila TX byte-exata reservada aos receptores UART ligados no circuito.
     * E' deliberadamente independente de drainMonitorByte(): LasecPlot/terminal e a janela de
     * monitor da MCU podem observar a mesma transmissao sem competir pelo mesmo buffer. Adaptador
     * sem ABI minor 9 devolve false e o Core continua usando o receptor eletrico normal. */
    virtual bool drainWireTapByte(uint8_t& /*outByte*/) { return false; }
    /** true quando drainWireTapByte() é realmente suportado, sem consumir nada. */
    virtual bool hasWireTap() const { return false; }

    /** Drena UM byte que um SPI mestre transmitiu sem bordas (ver
     * `LsdnQemuModuleVTable::drain_spi_byte`): byte na ordem do fio e o par de pinos (espaço de
     * `pinMap()`) por onde saiu. Default: nenhum. */
    virtual bool drainSpiByte(uint8_t& /*outByte*/, uint32_t& /*outClockPin*/, uint32_t& /*outDataPin*/) {
        return false;
    }

    /** Os bytes que um SPI mestre vai transmitir sem bordas, anunciados quando o bloco começa (ver
     * `LsdnQemuModuleVTable::drain_spi_bytes`); devolve quantos. `false` em announcesSpiBytes(): o módulo
     * só conhece `drainSpiByte`. */
    virtual bool announcesSpiBytes() const { return false; }
    virtual size_t drainSpiBytes(std::span<LsdnSpiWireByte> /*out*/) { return 0; }

    /** Índice da USART cujo TX sai agora pela linha `bitOrLine` deste módulo (ver
     * `LsdnQemuModuleVTable::uart_tx_on_line`), ou -1. Default: nenhuma. */
    virtual int32_t uartTxOnLine(uint32_t /*bitOrLine*/) const { return -1; }

    /** A fonte analogica que dirige a linha (estado `kPinAnalog`): `volts` atras de `ohms`. Ver
     * `LsdnQemuModuleVTable::get_pin_analog`. Default: nenhuma. */
    virtual bool pinAnalog(uint32_t /*bitOrLine*/, double& /*volts*/, double& /*ohms*/) const { return false; }

    /** Injeta `count` bytes como se tivessem chegado pela entrada real do periférico (ex: RX de
     * uma USART) -- bypassa qualquer temporização elétrica bit-a-bit de propósito (ferramenta de
     * monitor/dev, não simulação de fio: equivalente a digitar no SerialMonitor real do SimulIDE,
     * `gui/serial/serialmon.cpp`, que também escreve direto no buffer do UsartModule). Devolve
     * quantos bytes foram de fato aceitos (pode ser menos que `count` se o buffer de entrada real
     * estiver cheio -- mesma política de descarte que a entrada elétrica já usa). Default "não
     * aceita nada" -- só módulos USART (via `QemuModuleProxy`, repassando pro `inject_rx_bytes`
     * opcional do `mcu_abi.h`) sobrescrevem de verdade. Usado pela caixa de envio do "Abrir monitor
     * serial" (`McuComponent::propertyDescriptors()`, `uart{N}_rx_inject_hex`). */
    virtual size_t injectRxBytes(const uint8_t* /*bytes*/, size_t /*count*/) { return 0; }

    /** Default `Ok` -- só `QemuModuleProxy` (plugin de MCU via `mcu_abi.h`) sobrescreve, marcando
     * `Faulted` se uma chamada pra dentro do plugin crashar (ver `CrashGuard`). Mesmo padrão de
     * `IComponentModel::health()`; `McuComponent::health()` agrega isto de todo módulo + do próprio
     * `IMcuAdapter::health()` (achado de auditoria arquitetural 2026-07-09: MCU não tinha contenção
     * de crash nenhuma até esta correção, ao contrário de `NativeDeviceProxy`). */
    virtual PluginHealthStatus health() const { return PluginHealthStatus::Ok; }

protected:
    ModuleKind m_kind;
    uint32_t m_index;
    uint64_t m_memStart;
    uint64_t m_memEnd;
};

} // namespace lasecsimul
