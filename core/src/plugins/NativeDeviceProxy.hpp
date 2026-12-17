#pragma once

#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>
#include "lasecsimul/IComponentModel.hpp"
#include "lasecsimul/device_abi.h"
#include "../registry/ComponentParams.hpp"
#include "../simulation/Scheduler.hpp"
#include "CrashGuard.hpp"
#include "PluginModule.hpp"
#include "PluginWatchdog.hpp"

namespace lasecsimul::plugins {

class NativeDeviceProxy;

/** Estado do lado do host pra um device plugin -- inclui o backing real de `LsdnHostApi`
 * (PluginRuntime.cpp): `pendingDigitalDrive`/`pendingAnalogDrive` (pin_write/pin_write_analog,
 * aplicado na PRÓXIMA stamp() deste device -- ver NativeDeviceProxy::stamp()), `lastPinVoltage`
 * (pin_read, atualizado em TODA stamp()), `scheduler`/`componentIndex`/`owner` (now_ns/
 * schedule_event, populados por NativeDeviceProxy::onAssignedIndex). */
struct NativeDeviceHostContext {
    std::unordered_map<std::string, PropertyValue> properties;
    std::vector<std::string> pinNames;
    /** Contagem/id REAL de pino da instância -- semeado do manifesto (`ComponentMeta::pins`) ANTES
     * de `create()`/`init()` rodar (plugin que nunca chama `pin_declare` mantém o comportamento de
     * sempre); `hostPinDeclare` (PluginRuntime.cpp) escreve aqui de verdade, ao contrário de
     * `pinNames` (só nomes pra `pin_write`/`pin_read`/`pin_name`, nunca a lista elétrica real que
     * `Netlist`/`SimulationSession` usam). `NativeDeviceProxy::pins()` devolve ISTO, não
     * `ComponentMeta::pins` -- por isso um plugin pode chamar `pin_declare` de dentro do próprio
     * `set_property()` (não só `init()`) pra ganhar pino dinâmico, sem nenhuma mudança de ABI: quem
     * detecta a contagem mudou e reregistra no `Netlist` é `SimulationSession::setProperty`, olhando
     * só a `PropertySchema` (`PropertySchemaAffectsPinCount`), nunca o typeId. */
    std::vector<Pin> declaredPins;

    simulation::Scheduler* scheduler = nullptr;
    uint32_t componentIndex = 0;
    NativeDeviceProxy* owner = nullptr;
    /** `true` somente enquanto um LSDN_EVT_TIMER é entregue pelo callback do Scheduler, que roda
     * deliberadamente com o mutex liberado. Host calls devem então usar as variantes públicas
     * sincronizadas; stamp/PIN_CHANGE usam as variantes Unlocked. */
    bool inUnlockedTimerCallback = false;
    /** Timer callbacks hold the device lock. Queue their follow-up timers until onEvent()
     * returns, so scheduleEvent() never waits for the Scheduler lock under that device lock. */
    std::vector<std::pair<uint64_t, uint32_t>> deferredTimerSchedules;

    std::unordered_map<uint32_t, int32_t> pendingDigitalDrive;
    std::unordered_map<uint32_t, float> pendingAnalogDrive;
    std::unordered_map<uint32_t, double> lastPinVoltage;
};

/**
 * PluginInstance de um dispositivo: implementa IComponentModel delegando para a vtable C de um
 * PluginModule compartilhado. Guarda shared_ptr<PluginModule> — isso é o que mantém o binário
 * carregado vivo enquanto esta instância existir, e é todo o mecanismo de refcount necessário
 * (sem contagem manual). Ver .spec/archive/legacy-v2/lasecsimul-native-devices.spec, seção 2.
 */
class NativeDeviceProxy final : public IComponentModel {
public:
    NativeDeviceProxy(std::shared_ptr<PluginModule> module, LsdnDevice* handle, ComponentMeta meta,
                      std::shared_ptr<NativeDeviceHostContext> hostContext, simulation::Scheduler& scheduler)
        : m_module(std::move(module)), m_handle(handle), m_meta(std::move(meta)),
          m_hostContext(std::move(hostContext)), m_scheduler(scheduler), m_postStepWatchdog(m_meta.typeId) {}

    ~NativeDeviceProxy() override;

    const char* typeId() const override { return m_meta.typeId.c_str(); }
    /** `m_hostContext->declaredPins`, NUNCA `m_meta.pins` -- este último é só a semente do
     * manifesto (congelada na criação); o primeiro é a lista REAL, atualizada por `pin_declare`
     * (`init()` ou `set_property()`, ver `PluginRuntime.cpp::hostPinDeclare`). Os dois só divergem
     * pra um plugin que efetivamente declara pino dinâmico -- pra todo o resto, são idênticos. */
    std::span<Pin> pins() override { return m_hostContext->declaredPins; }

    void stamp(MnaMatrixView& matrix) override;
    /** `"dynamic": true` do `.lsdevice` (`ComponentMeta::dynamic`): só o device que se declara
     * dinâmico recebe `post_step` (.spec/archive/legacy-v2/lasecsimul-native-devices.spec, seção 10,
     * item 3). Hoje só servo, SSD1306 e SH1107 (rolagem) usam; nos demais (example-blinker,
     * simulide-logic/-peripherals/-sensors, LCDs e TFTs do simulide-complex) o corpo é vazio. Até
     * 2026-10-29 isto era sempre true, e cada um desses pagava uma passagem pelo watchdog a ~60 Hz
     * só pra chamar uma função vazia. */
    bool isDynamic() const override { return m_meta.dynamic; }
    void postStep(uint64_t timeNs) override;
    void onEvent(const ComponentEvent& event) override;
    bool supportsI2cTransfer() const override;
    std::optional<uint32_t> i2cPinIndex(bool sda) const override;
    I2cTransferResult transferI2c(const I2cTransfer& transfer) override;
    std::optional<uint8_t> i2cWriteAddress() const override;
    bool i2cAnswersAlone() const override;
    std::optional<SpiInputPins> spiInputPins() const override;
    std::optional<uint32_t> spiOutputPin() const override;
    std::vector<uint32_t> spiOutputPins() const override;
    bool spiBytesMoveOutputs() const override;
    uint8_t exchangeSpiByte(uint8_t byte) override;
    void writeSpiBytes(std::span<const uint8_t> bytes) override;
    void clockSpiByte(uint8_t byte) override;
    size_t getState(uint8_t* out, size_t cap) const override;
    void setState(const uint8_t* in, size_t len) override;
    std::vector<PropertyDescriptor> propertyDescriptors() override;

    /** Descobre o próprio componentIndex (chamado 1x por SimulationSession::addComponent) e
     * termina de "ligar" o host context real -- pin_write/pin_read/now_ns/schedule_event (ver
     * NativeDeviceHostContext) só funcionam a partir daqui. Mesmo hook que Clock/WaveGen
     * built-in já usam. */
    void onAssignedIndex(uint32_t index) override {
        m_hostContext->componentIndex = index;
        m_hostContext->owner = this;
        m_hostContext->scheduler = &m_scheduler;
    }

    bool faulted() const {
        std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
        return m_health == PluginHealthStatus::Faulted;
    }
    PluginHealthStatus health() const override {
        std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
        return m_health;
    }
    NativeDeviceHostContext* hostContext() { return m_hostContext.get(); }

private:
    static LsdnMatrixView toAbiView(void* context); // implementado em NativeDeviceProxy.cpp

    /** Quantos timeouts seguidos de watchdog antes de desistir e marcar `Faulted` permanente --
     * ver .spec/archive/legacy-v2/lasecsimul-native-devices.spec, seção 13, item 3 ("abandono da thread após N
     * timeouts consecutivos"). Pequeno de propósito: enquanto a thread reservada do device estiver
     * presa no plugin (nunca terminada à força), cada `post_step` seguinte volta `TimedOut` sem
     * rodar -- o device já não acompanha a simulação, não vale a pena tolerar muitos. */
    static constexpr uint32_t kMaxConsecutiveTimeouts = 3;

    std::shared_ptr<PluginModule> m_module; // mantém o binário vivo enquanto esta instância existir
    LsdnDevice* m_handle;
    ComponentMeta m_meta;
    std::shared_ptr<NativeDeviceHostContext> m_hostContext;
    simulation::Scheduler& m_scheduler;
    // mutable: getState()/o getter de propriedade são const (leitura), mas precisam marcar Faulted
    // se o plugin travar mesmo numa chamada "só leitura" -- ver CrashGuard em cada um.
    mutable PluginHealthStatus m_health = PluginHealthStatus::Ok;
    mutable std::recursive_mutex m_deviceMutex;
    uint32_t m_consecutiveTimeouts = 0;
    /** Thread reservada do `post_step` (seção 13, item 2), criada no primeiro `postStep` com
     * `stepTimeoutMs` e reaproveitada -- ver `PluginWatchdog`. */
    PluginWatchdog m_postStepWatchdog;
    /** Cache de `propertyDescriptors()` -- bug real de desempenho encontrado 2026-07-20 revisando a
     * arquitetura do Core: antes, cada chamada reconstruía o vetor inteiro com um `std::function`
     * (get+set) novo por propriedade, mesmo fora do caminho de settle (chamado sempre que o painel de
     * propriedades da UI abre/atualiza). `m_meta.propertySchema` é imutável após o construtor (nunca
     * reatribuída em nenhum outro método desta classe), então construir uma vez e reaproveitar é
     * seguro -- as closures capturam `this` (sempre válido) e dados constantes por propriedade
     * (id/unidade/valor padrão do schema), nunca estado que muda depois da construção. */
    bool m_propertyDescriptorsBuilt = false;
    std::vector<PropertyDescriptor> m_cachedPropertyDescriptors;
};

} // namespace lasecsimul::plugins
