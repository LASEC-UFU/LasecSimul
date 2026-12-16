#pragma once

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include "lasecsimul/QemuModule.hpp"
#include "lasecsimul/mcu_abi.h"
#include "CrashGuard.hpp"

namespace lasecsimul::plugins {

inline ModuleKind toCoreModuleKind(LsdnModuleKind kind) {
    switch (kind) {
        case LSDN_MODULE_GPIO: return ModuleKind::Gpio;
        case LSDN_MODULE_IOMUX: return ModuleKind::IoMux;
        case LSDN_MODULE_I2C: return ModuleKind::I2c;
        case LSDN_MODULE_SPI: return ModuleKind::Spi;
        case LSDN_MODULE_USART: return ModuleKind::Usart;
        case LSDN_MODULE_TIMER: return ModuleKind::Timer;
        case LSDN_MODULE_RESET: return ModuleKind::Reset;
        case LSDN_MODULE_ADC: return ModuleKind::Adc;
        case LSDN_MODULE_PWM: return ModuleKind::Pwm;
        default: throw std::runtime_error("LsdnModuleKind desconhecido");
    }
}

/**
 * Adapta um LsdnQemuModuleHandle (estado opaco + vtable C, vindo de um plugin de MCU via
 * mcu_abi.h) para QemuModule -- mesmo papel que NativeDeviceProxy já faz para IComponentModel.
 * Cada chamada virtual aqui é uma indireção a mais sobre um ponteiro de função C: mesmo custo de
 * uma chamada virtual C++ comum, sem fronteira de processo/serialização (o plugin roda no mesmo
 * processo do Core) -- por isso um QemuModule via plugin tem o mesmo desempenho de um built-in.
 * `is_output_enabled`/`output_level`/`set_input_level` são opcionais na ABI (ponteiro pode ser
 * nulo, ex: módulo que não é GPIO-like) -- tratado aqui como "nunca dirige nada", mesmo default de
 * QemuModule.
 *
 * Contenção de crash (achado de auditoria arquitetural 2026-07-09): toda chamada pra dentro do
 * plugin passa por `CrashGuard::call` SEM watchdog de thread (`timeoutMs` implícito = 0, mesmo
 * caminho direto de `PluginWatchdog::call` quando não há orçamento declarado) -- de propósito,
 * porque `McuComponent` chama estes métodos conforme o passo temporal configurado no Scheduler
 * (`McuComponent.hpp`); no Windows x64, `CrashGuard`/SEH table-based não tem custo mensurável no
 * caminho feliz (sem exceção), então isso fecha a mesma lacuna de robustez que `NativeDeviceProxy`
 * já tinha pra dispositivos ABI comuns, sem competir com o orçamento de tempo real do MCU. Uma
 * thread de watchdog COM timeout aqui custaria dezenas de microssegundos só pra criar/destruir --
 * maior que o próprio período de poll -- por isso reservada só pras chamadas frias de
 * `NativeMcuAdapterProxy` (create/get_memory_regions/get_pin_map/create_modules/destroy, uma vez
 * por instância, nunca por poll). Ver `docs/25-auditoria-arquitetural-core-2026-07-09.md` seção 8.1.
 */
class QemuModuleProxy final : public QemuModule {
public:
    /** `pluginAbiMinor`: minor de mcu_abi.h que o plugin declarou -- os slots de lote (3.2) só são
     * lidos de uma vtable que os tem. */
    QemuModuleProxy(LsdnQemuModuleHandle handle, uint64_t memStart, uint64_t memEnd,
                    uint32_t pluginAbiMinor = LSDN_MCU_ABI_VERSION_MINOR,
                    std::shared_ptr<uint64_t> stateEpoch = std::make_shared<uint64_t>(1))
        : QemuModule(toCoreModuleKind(handle.moduleKind), handle.moduleIndex, memStart, memEnd),
          m_handle(handle), m_label("qemu-module#" + std::to_string(handle.moduleIndex)),
          m_getPinStates(pluginAbiMinor >= 2 ? handle.vtable->get_pin_states : nullptr),
          m_setInputVoltagesAt(pluginAbiMinor >= 2 ? handle.vtable->set_input_voltages_at : nullptr),
          m_drainSpiByte(pluginAbiMinor >= 3 ? handle.vtable->drain_spi_byte : nullptr),
          m_uartTxOnLine(pluginAbiMinor >= 4 ? handle.vtable->uart_tx_on_line : nullptr),
          m_getPinAnalog(pluginAbiMinor >= 5 ? handle.vtable->get_pin_analog : nullptr),
          m_drainSpiBytes(pluginAbiMinor >= 7 ? handle.vtable->drain_spi_bytes : nullptr),
          m_stateEpoch(std::move(stateEpoch)) {}

    ~QemuModuleProxy() override {
        if (m_handle.vtable && m_handle.vtable->destroy) {
            CrashGuard::call(m_label, [&] { m_handle.vtable->destroy(m_handle.module); });
        }
    }

    QemuModuleProxy(const QemuModuleProxy&) = delete;
    QemuModuleProxy& operator=(const QemuModuleProxy&) = delete;

    void reset() override {
        touched();
        if (!m_handle.vtable->reset) return;
        if (!CrashGuard::call(m_label, [&] { m_handle.vtable->reset(m_handle.module); })) m_health = PluginHealthStatus::Faulted;
    }

    void writeRegister(uint64_t address, uint64_t value) override {
        touched();
        const bool ok = CrashGuard::call(m_label, [&] {
            if (m_handle.vtable->write_register_at) m_handle.vtable->write_register_at(m_handle.module, address, value, 0);
            else m_handle.vtable->write_register(m_handle.module, address, value);
        });
        if (!ok) m_health = PluginHealthStatus::Faulted;
    }

    void writeRegisterAt(uint64_t address, uint64_t value, uint64_t nowNs) override {
        touched();
        const bool ok = CrashGuard::call(m_label, [&] {
            if (m_handle.vtable->write_register_at) m_handle.vtable->write_register_at(m_handle.module, address, value, nowNs);
            else m_handle.vtable->write_register(m_handle.module, address, value);
        });
        if (!ok) m_health = PluginHealthStatus::Faulted;
    }

    uint64_t readRegister(uint64_t address) override {
        touched();
        uint64_t value = 0;
        const bool ok = CrashGuard::call(m_label, [&] { value = m_handle.vtable->read_register(m_handle.module, address); });
        if (!ok) m_health = PluginHealthStatus::Faulted;
        return value;
    }

    bool isOutputEnabled(uint32_t bitOrLine) const override {
        if (!m_handle.vtable->is_output_enabled) return false;
        bool result = false;
        const bool ok = CrashGuard::call(
            m_label, [&] { result = m_handle.vtable->is_output_enabled(m_handle.module, bitOrLine) != 0; });
        if (!ok) m_health = PluginHealthStatus::Faulted;
        return result;
    }

    bool outputLevel(uint32_t bitOrLine) const override {
        if (!m_handle.vtable->output_level) return false;
        bool result = false;
        const bool ok = CrashGuard::call(m_label, [&] { result = m_handle.vtable->output_level(m_handle.module, bitOrLine) != 0; });
        if (!ok) m_health = PluginHealthStatus::Faulted;
        return result;
    }

    void setInputLevel(uint32_t bitOrLine, bool level) override {
        touched();
        const bool ok = CrashGuard::call(m_label, [&] {
            if (m_handle.vtable->set_input_level_at) m_handle.vtable->set_input_level_at(m_handle.module, bitOrLine, level ? 1 : 0, 0);
            else if (m_handle.vtable->set_input_level) m_handle.vtable->set_input_level(m_handle.module, bitOrLine, level ? 1 : 0);
        });
        if (!ok) m_health = PluginHealthStatus::Faulted;
    }

    void setInputLevelAt(uint32_t bitOrLine, bool level, uint64_t nowNs) override {
        touched();
        const bool ok = CrashGuard::call(m_label, [&] {
            if (m_handle.vtable->set_input_level_at) {
                m_handle.vtable->set_input_level_at(m_handle.module, bitOrLine, level ? 1 : 0, nowNs);
            } else if (m_handle.vtable->set_input_level) {
                m_handle.vtable->set_input_level(m_handle.module, bitOrLine, level ? 1 : 0);
            }
        });
        if (!ok) m_health = PluginHealthStatus::Faulted;
    }

    void setInputVoltageAt(uint32_t bitOrLine, double voltage, uint64_t nowNs) override {
        touched();
        const bool ok = CrashGuard::call(m_label, [&] {
            if (m_handle.vtable->set_input_voltage_at) {
                m_handle.vtable->set_input_voltage_at(m_handle.module, bitOrLine, voltage, nowNs);
            } else if (m_handle.vtable->set_input_level_at) {
                m_handle.vtable->set_input_level_at(m_handle.module, bitOrLine, voltage > 1.65 ? 1 : 0, nowNs);
            } else if (m_handle.vtable->set_input_level) {
                m_handle.vtable->set_input_level(m_handle.module, bitOrLine, voltage > 1.65 ? 1 : 0);
            }
        });
        if (!ok) m_health = PluginHealthStatus::Faulted;
    }

    uint64_t nextWakeupDelayNs() const override {
        if (!m_handle.vtable->next_wakeup_delay_ns_at && !m_handle.vtable->next_wakeup_delay_ns) return QemuModule::kNoWakeup;
        uint64_t value = QemuModule::kNoWakeup;
        const bool ok = CrashGuard::call(m_label, [&] {
            if (m_handle.vtable->next_wakeup_delay_ns_at) value = m_handle.vtable->next_wakeup_delay_ns_at(m_handle.module, 0);
            else value = m_handle.vtable->next_wakeup_delay_ns(m_handle.module);
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return QemuModule::kNoWakeup; }
        return value;
    }

    uint64_t nextWakeupDelayNs(uint64_t nowNs) const override {
        if (!m_handle.vtable->next_wakeup_delay_ns_at && !m_handle.vtable->next_wakeup_delay_ns) return QemuModule::kNoWakeup;
        uint64_t value = QemuModule::kNoWakeup;
        const bool ok = CrashGuard::call(m_label, [&] {
            if (m_handle.vtable->next_wakeup_delay_ns_at) value = m_handle.vtable->next_wakeup_delay_ns_at(m_handle.module, nowNs);
            else value = m_handle.vtable->next_wakeup_delay_ns(m_handle.module);
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return QemuModule::kNoWakeup; }
        return value;
    }

    void onWakeup(uint64_t nowNs) override {
        touched();
        if (!m_handle.vtable->on_wakeup) return;
        if (!CrashGuard::call(m_label, [&] { m_handle.vtable->on_wakeup(m_handle.module, nowNs); })) {
            m_health = PluginHealthStatus::Faulted;
        }
    }

    bool drainMonitorByte(bool tx, uint8_t& outByte) override {
        if (!m_handle.vtable->drain_monitor_byte) return false;
        bool result = false;
        uint8_t byte = 0;
        const bool ok = CrashGuard::call(m_label, [&] {
            result = m_handle.vtable->drain_monitor_byte(m_handle.module, tx ? 1 : 0, &byte) != 0;
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return false; }
        if (result) { outByte = byte; touched(); }
        return result;
    }

    uint32_t monitorDroppedCount(bool tx) const override {
        if (!m_handle.vtable->monitor_dropped_count) return 0;
        uint32_t result = 0;
        const bool ok = CrashGuard::call(m_label, [&] {
            result = m_handle.vtable->monitor_dropped_count(m_handle.module, tx ? 1 : 0);
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return 0; }
        return result;
    }

    bool hasWireTap() const override { return m_handle.vtable->drain_wire_tap_byte != nullptr; }

    bool drainSpiByte(uint8_t& outByte, uint32_t& outClockPin, uint32_t& outDataPin) override {
        if (!m_drainSpiByte) return false;
        int32_t result = 0;
        uint8_t byte = 0;
        uint32_t clockPin = 0, dataPin = 0;
        const bool ok = CrashGuard::call(m_label, [&] {
            result = m_drainSpiByte(m_handle.module, &byte, &clockPin, &dataPin);
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return false; }
        if (!result) return false;
        touched();
        outByte = byte;
        outClockPin = clockPin;
        outDataPin = dataPin;
        return true;
    }

    bool announcesSpiBytes() const override { return m_drainSpiBytes != nullptr; }

    size_t drainSpiBytes(std::span<LsdnSpiWireByte> out) override {
        if (!m_drainSpiBytes) return 0;
        uint32_t count = 0;
        const bool ok = CrashGuard::call(m_label, [&] {
            count = m_drainSpiBytes(m_handle.module, out.data(), static_cast<uint32_t>(out.size()));
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return 0; }
        if (count != 0) touched();
        return std::min<size_t>(count, out.size());
    }

    bool drainWireTapByte(uint8_t& outByte) override {
        if (!m_handle.vtable->drain_wire_tap_byte) return false;
        bool result = false;
        uint8_t byte = 0;
        const bool ok = CrashGuard::call(m_label, [&] {
            result = m_handle.vtable->drain_wire_tap_byte(m_handle.module, &byte) != 0;
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return false; }
        if (result) { outByte = byte; touched(); }
        return result;
    }

    PullState pullState(uint32_t bitOrLine) const override {
        if (!m_handle.vtable->get_pull_state) return PullState::None;
        int32_t result = 0;
        const bool ok = CrashGuard::call(m_label, [&] {
            result = m_handle.vtable->get_pull_state(m_handle.module, bitOrLine);
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return PullState::None; }
        const bool up = (result & static_cast<int32_t>(LSDN_PULL_UP)) != 0;
        const bool down = (result & static_cast<int32_t>(LSDN_PULL_DOWN)) != 0;
        if (up && down) return PullState::UpAndDown;
        if (up) return PullState::Up;
        if (down) return PullState::Down;
        return PullState::None;
    }

    void pinStates(std::span<const uint32_t> bitsOrLines, std::span<uint8_t> out) const override {
        if (!m_getPinStates) {
            QemuModule::pinStates(bitsOrLines, out);
            return;
        }
        const uint32_t count = static_cast<uint32_t>(std::min(bitsOrLines.size(), out.size()));
        const bool ok = CrashGuard::call(m_label, [&] {
            m_getPinStates(m_handle.module, bitsOrLines.data(), count, out.data());
        });
        if (!ok) {
            // Mesmo resultado das chamadas por linha que falham: nenhuma linha dirigida, sem pull.
            m_health = PluginHealthStatus::Faulted;
            std::fill(out.begin(), out.begin() + count, uint8_t{0});
        }
    }

    void setInputVoltagesAt(std::span<const uint32_t> bitsOrLines, std::span<const double> voltages,
                            uint64_t nowNs) override {
        touched();
        if (!m_setInputVoltagesAt) {
            QemuModule::setInputVoltagesAt(bitsOrLines, voltages, nowNs);
            return;
        }
        const uint32_t count = static_cast<uint32_t>(std::min(bitsOrLines.size(), voltages.size()));
        const bool ok = CrashGuard::call(m_label, [&] {
            m_setInputVoltagesAt(m_handle.module, bitsOrLines.data(), voltages.data(), count, nowNs);
        });
        if (!ok) m_health = PluginHealthStatus::Faulted;
    }

    int32_t uartTxOnLine(uint32_t bitOrLine) const override {
        if (!m_uartTxOnLine) return -1;
        uint32_t result = 0;
        const bool ok = CrashGuard::call(m_label, [&] { result = m_uartTxOnLine(m_handle.module, bitOrLine); });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return -1; }
        return result ? static_cast<int32_t>(result - 1u) : -1;
    }

    bool pinAnalog(uint32_t bitOrLine, double& volts, double& ohms) const override {
        if (!m_getPinAnalog) return false;
        int32_t result = 0;
        const bool ok = CrashGuard::call(m_label, [&] { result = m_getPinAnalog(m_handle.module, bitOrLine, &volts, &ohms); });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return false; }
        return result != 0 && ohms > 0.0;
    }

    size_t injectRxBytes(const uint8_t* bytes, size_t count) override {
        touched();
        if (!m_handle.vtable->inject_rx_bytes) return 0;
        size_t result = 0;
        const bool ok = CrashGuard::call(m_label, [&] {
            result = m_handle.vtable->inject_rx_bytes(m_handle.module, bytes, count);
        });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return 0; }
        return result;
    }

    PluginHealthStatus health() const override { return m_health; }

private:
    LsdnQemuModuleHandle m_handle;
    std::string m_label;
    decltype(LsdnQemuModuleVTable::get_pin_states) m_getPinStates;
    decltype(LsdnQemuModuleVTable::set_input_voltages_at) m_setInputVoltagesAt;
    decltype(LsdnQemuModuleVTable::drain_spi_byte) m_drainSpiByte;
    decltype(LsdnQemuModuleVTable::uart_tx_on_line) m_uartTxOnLine;
    decltype(LsdnQemuModuleVTable::get_pin_analog) m_getPinAnalog;
    decltype(LsdnQemuModuleVTable::drain_spi_bytes) m_drainSpiBytes;
    mutable PluginHealthStatus m_health = PluginHealthStatus::Ok;
    /** IMcuAdapter::stateEpoch(): avança antes de toda chamada que pode mudar o estado do plugin. */
    void touched() { ++*m_stateEpoch; }
    std::shared_ptr<uint64_t> m_stateEpoch;
};

} // namespace lasecsimul::plugins
