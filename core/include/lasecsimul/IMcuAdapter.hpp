#pragma once

#include "lasecsimul/mcu_abi.h"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
#include "QemuModule.hpp"
#include "Types.hpp"

namespace lasecsimul {

/**
 * Ponte entre um chip concreto e o QemuProcessManager/QemuArenaBridge. Implementada por
 * adaptadores built-in (compilados no Core) ou por NativeMcuAdapterProxy (plugin DLL/SO via
 * mcu_abi.h).
 *
 * Modelo real (auditado contra o SimulIDE real -- C:\SourceCode\simulide_2\src\microsim\cores\
 * qemu\esp32\ e o protocolo de C:\SourceCode\qemu_simulide, não suposição): o QEMU manda
 * REGISTRADOR BRUTO (endereço + valor, `SIM_READ`/`SIM_WRITE` em qemu_arena_abi.h) -- ele não
 * decodifica IOMUX/pin-matrix/I2C/SPI/USART antes de mandar pro Core. Quem decodifica é o módulo
 * do LADO DO CORE responsável por aquela faixa de endereço (ex: Esp32GpioModule conhece que
 * offset 0x04 dentro da sua faixa é GPIO_OUT_REG) -- isso é CHIP-ESPECÍFICO de propósito, não dá
 * pra ser genérico (GPIO/IOMUX/registrador varia por chip e até por família dentro do mesmo
 * fabricante). O adapter (`IMcuAdapter`) só DECLARA quais módulos concretos aquele chip usa e
 * suas faixas de memória -- nunca interpreta registrador em tempo real, isso é trabalho do
 * módulo (`QemuModule::readRegister()`/`writeRegister()`).
 *
 * Neutralidade obrigatória (isto sim nunca muda por chip): Scheduler, BusController/Netlist, IPC,
 * UI -- nenhum desses pode saber "ESP32"/"STM32". `McuComponent` (que implementa
 * `IComponentModel` pra entrar no circuito com pinos reais via `pinMap()`) também é genérico --
 * ele só repassa registrador pros módulos do adapter, nunca interpreta nada ele mesmo.
 */
class IMcuAdapter {
public:
    virtual ~IMcuAdapter() = default;

    virtual const char* chipId() const = 0;
    virtual QemuLaunchSpec buildLaunchArgs(std::string_view firmwarePath) const = 0;

    /** Faixas de endereço MMIO do chip, uma por módulo concreto (Esp32Gpio, Esp32IoMux, ...) --
     * `McuComponent`/`QemuArenaBridge::dispatch()` usa isto pra achar qual módulo é dono de
     * `regAddr` em cada `SIM_READ`/`SIM_WRITE`. */
    virtual std::span<const MemoryRegion> memoryRegions() const = 0;

    /** Mapa de pino lógico (ex: "GPIO2") -> bit/linha de um módulo -- usado pelo módulo
     * concreto (ex: Esp32GpioModule) pra saber qual Pin real do circuito corresponde a qual bit
     * de registrador. */
    virtual std::span<const PinMapping> pinMap() const = 0;

    /** Cria uma instância NOVA de cada módulo concreto que este chip usa (ex: Esp32 devolve
     * {Esp32GpioModule, Esp32IoMuxModule, ...}) -- chamado 1x por `McuComponent` (um por
     * instância de MCU no schematic, nunca compartilhado entre instâncias). Só o adapter sabe
     * quais módulos concretos existem pra aquele chip; `McuComponent` só repassa registrador pra
     * eles, sem saber o que cada um significa. */
    virtual std::vector<std::unique_ptr<QemuModule>> createModules() const = 0;

    /** Default `Ok` -- built-in nunca sobrescreve (não tem como crashar por definição); só
     * `NativeMcuAdapterProxy` (plugin de MCU) sobrescreve, refletindo crash/timeout das chamadas
     * pra dentro do plugin (`create`/`build_launch_args`/`get_memory_regions`/`get_pin_map`/
     * `create_modules`) -- mesmo padrão de `IComponentModel::health()`. */
    virtual PluginHealthStatus health() const { return PluginHealthStatus::Ok; }

    /** Índice de pino físico (mesmo espaço de `pinMap()`) que carrega SDA (`sda=true`) ou SCL
     * (`sda=false`) do barramento I2C `bus` NO INSTANTE ATUAL -- só quem conhece o roteamento
     * dinâmico da GPIO matrix do chip concreto sabe responder isto; `SimulationSession` usa o
     * resultado pra achar, na topologia (chip-neutra), qual componente está eletricamente
     * conectado, e rotear (ou não) o fast path de transferência I2C pra ele. Default `nullopt`:
     * adaptadores que não implementam simplesmente nunca habilitam o fast path -- o caminho
     * elétrico bit-a-bit continua funcionando sem isto, sempre. */
    virtual std::optional<uint32_t> resolveI2cPinIndex(uint32_t bus, bool sda) const {
        (void)bus; (void)sda;
        return std::nullopt;
    }

    /** Informa se algum outro componente do nó elétrico do pino `pinIndex` (espaço de `pinMap()`)
     * observa suas transições individuais -- ver `LsdnMcuVTable::set_pin_transitions_observed`.
     * Só o Core conhece a topologia; só o adaptador sabe quais pinos carregam cada sinal agora.
     * Default: ignora (o adaptador continua tratando todo pino como observado). */
    virtual void setPinTransitionsObserved(uint32_t pinIndex, PinObservation observation) {
        (void)pinIndex; (void)observation;
    }

    /** Nada ligado ao pino (índice em `pinMap()`) muda de nível: solto, no terra ou num trilho -- ver
     * `LsdnMcuVTable::set_pin_steady`. Default: ignora. */
    virtual void setPinSteady(uint32_t /*pinIndex*/, bool /*steady*/) {}
    /** ABI 3.12: um pino de outro MCU chega a este pelo circuito (`LsdnMcuVTable::set_pin_peer_reachable`). */
    virtual void setPinPeerReachable(uint32_t pinIndex, bool reachable) {
        (void)pinIndex;
        (void)reachable;
    }
    /** ABI 3.12: quanto este MCU pode andar a frente dos outros (`LsdnMcuVTable::get_peer_lookahead_ns`); nullopt = o
     * adaptador nao sabe. */
    virtual std::optional<uint64_t> peerLookaheadNs() { return std::nullopt; }
    /** ABI 3.12, a entrega do byte: o no' do pino so' liga pinos de outros MCUs (`LsdnMcuVTable::set_pin_uart_link`). */
    virtual void setPinUartLink(uint32_t pinIndex, bool linked) {
        (void)pinIndex;
        (void)linked;
    }
    /** ABI 3.12: os quadros de UART que comecaram a sair por pinos ligados (`LsdnMcuVTable::drain_uart_frames`). */
    virtual size_t drainUartFrames(std::span<LsdnUartFrame> out) {
        (void)out;
        return 0;
    }
    /** ABI 3.12: o receptor decodifica `frame` de antemao (`LsdnMcuVTable::accept_uart_frame`). */
    virtual bool acceptUartFrame(const LsdnUartFrame& frame) {
        (void)frame;
        return false;
    }
    /** ABI 3.12: de cada modulo, se o despertar dele so' move pinos que nao voltam (`LsdnMcuVTable::get_quiet_modules`);
     * false = o adaptador nao sabe (todo modulo conta como podendo alcancar uma entrada). */
    virtual bool quietModules(std::span<uint8_t> out) {
        (void)out;
        return false;
    }
    /** ABI 3.12: o que o pino faz chega pelo circuito a outro pino deste MCU (bit 0) ou de outro (bit 1)
     * (`LsdnMcuVTable::set_pin_feeds_back`). */
    virtual void setPinFeedsBack(uint32_t pinIndex, int32_t feedsBack) {
        (void)pinIndex;
        (void)feedsBack;
    }

    /** Muda sempre que uma chamada pode ter mudado o estado do adaptador ou de um módulo dele; igual ao de antes, uma
     * pergunta que já foi feita (os pinos, as entradas, os despertares no mesmo instante) tem a mesma resposta. Sem valor:
     * não se sabe, pergunte sempre. */
    virtual std::optional<uint64_t> stateEpoch() const { return std::nullopt; }

    /** Pares de pinos (clock, dado) cujos fios só ligam escravos SPI que aceitam bytes inteiros --
     * ver `LsdnMcuVTable::set_spi_byte_pairs`. Substitui o conjunto anterior; vazio desliga.
     * Default: ignora (o SPI continua bit a bit). */
    virtual void setSpiBytePairs(std::span<const uint32_t> clockPins, std::span<const uint32_t> dataPins) {
        (void)clockPins; (void)dataPins;
    }
    virtual void setSpiBytePairsWithMiso(std::span<const uint32_t> clockPins, std::span<const uint32_t> dataPins,
                                         std::span<const uint32_t> misoPins) {
        std::vector<uint32_t> clocks, data;
        for (size_t i = 0; i < std::min({clockPins.size(), dataPins.size(), misoPins.size()}); ++i) {
            if (misoPins[i] == UINT32_MAX) { clocks.push_back(clockPins[i]); data.push_back(dataPins[i]); }
        }
        setSpiBytePairs(clocks, data);
    }

    /** Tudo o que o guest lê do mundo externo sem perguntar ao Core, no formato do snapshot que ele
     * compartilha com o QEMU, no instante `nowNs`; devolve LSDN_GUEST_* (ver
     * `LsdnMcuVTable::get_guest_inputs`). Default: o chip não tem snapshot. */
    virtual std::optional<uint32_t> guestInputs(uint64_t nowNs, std::span<uint64_t> outWords) {
        (void)nowNs; (void)outWords;
        return std::nullopt;
    }

    /** Os despertares de todos os módulos numa chamada, na ordem de `createModules()` (ver
     * `LsdnMcuVTable::get_wakeups`). false = não oferece: perguntar a cada módulo. */
    virtual bool moduleWakeups(uint64_t nowNs, std::span<uint64_t> outDelayNs, std::span<uint64_t> outHardDueNs) {
        (void)nowNs; (void)outDelayNs; (void)outHardDueNs;
        return false;
    }

    /** O que o Core precisa saber do lado do guest (ver `LsdnMcuVTable::get_guest_interface`). */
    virtual LsdnGuestInterface guestInterface() const {
        LsdnGuestInterface none{};
        none.digital_reset_address = UINT64_MAX;
        none.nic_models = "*";
        return none;
    }

    /** Retira os eventos dos módulos para o guest, até encher `out`; devolve quantos (ver
     * `LsdnMcuVTable::drain_guest_events`). */
    virtual size_t drainGuestEvents(std::span<LsdnGuestEvent> out) {
        (void)out;
        return 0;
    }

    /** Por que este firmware nao roda neste chip, em uma frase para o usuario (ver `LsdnMcuVTable::check_firmware`). */
    virtual std::optional<std::string> checkFirmware(const std::string& firmwarePath) const {
        (void)firmwarePath;
        return std::nullopt;
    }
};

} // namespace lasecsimul
