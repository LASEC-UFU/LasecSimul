#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

#include "fpga/FpgaController.hpp"
#include "fpga/FpgaPortMapper.hpp"
#include "lasecsimul/IComponentModel.hpp"
#include "lasecsimul/LogicValue.hpp"
#include "simulation/Scheduler.hpp"
#include "simulation/AcceptedStepParticipant.hpp"

namespace lasecsimul::fpga {

struct FpgaComponentConfig {
    std::vector<PortSpec> ports;
    /** Fontes/top/standard -- guardados aqui (não só passados na hora de `start()`) pra
     * `runFpga`/`restartFpga` (Step 6, IPC) poderem operar só com um `componentIndex`, sem o
     * chamador precisar reenviar a configuração VHDL inteira a cada Run. `setSources()` atualiza
     * isto depois de criado (verbo `setFpgaConfig`). */
    std::vector<std::string> sources;
    std::string topEntity;
    std::string standard = "08";
    /** Tensão lógica "alta" usada por `toVoltageStamp()` -- 3.3V como default (mesma convenção já
     * adotada por McuComponent pra lógica moderna; SEM propriedade editável em runtime nesta
     * passada, ver Step 6/7 pra expor via PropertyDescriptor). */
    double vcc = 3.3;
    /** Quanto esperar por TIME_REACHED antes de declarar o backend `Faulted` -- ver plano, Caso E
     * (crash/hang do GHDL nunca pode travar o Core). Generoso de propósito: uma simulação VHDL
     * pesada é mais lenta que um round-trip QEMU típico, e isto bloqueia a thread worker do
     * Scheduler inteira por design (lockstep). */
    std::chrono::milliseconds advanceTimeout{5000};
};

/**
 * Bridge entre `RtlBackend`/`FpgaController` (processo GHDL comandado) e `IComponentModel` (entra
 * no Netlist/Scheduler como qualquer componente elétrico, com pinos de verdade fiáveis) -- mesmo
 * papel estrutural de `McuComponent`, mas SEM o padrão de thread de poll em segundo plano +
 * chamada adiada pro Scheduler que `McuComponent` precisa: aquele padrão existe especificamente
 * pra sobreviver ao QEMU rodando livre/assíncrono. GHDL é COMANDADO (ver plano,
 * ".claude/plans/golden-puzzling-quasar.md", "GHDL é um participante comandado, não assíncrono")
 * -- o round-trip participa do contrato compartilhado AcceptedStepParticipant: o Scheduler
 * solicita o mesmo instante a todos, coleta todas as respostas e so entao publica as saidas
 * staged na thread worker. A categoria de bug de lock-order documentada para
 * McuComponent continua fora deste caminho comandado.
 *
 * Fluxo por passo aceito do Scheduler (nunca por iteracao de settle):
 *   1. requestAcceptedStep(previousNs, nextNs) le m_currentValue das entradas, calcula o diff
 *      e publica ADVANCE_TO(nextNs) sem esperar pela resposta.
 *   2. finishAcceptedStep() aguarda TIME_REACHED com timeout e guarda OUTPUT_CHANGE em staging.
 *   3. prepareAcceptedStepPublication() valida as saidas e reserva o dirty-set;
 *   4. publishAcceptedStep() aplica a resposta depois da preparacao global.
 *   3. stamp() le as entradas para o proximo passo e estampa eletricamente as saidas conhecidas.
 */
class FpgaComponent final : public IComponentModel, public simulation::AcceptedStepParticipant {
public:
    static constexpr uint32_t kNoIndex = 0xFFFFFFFFu;

    FpgaComponent(simulation::Scheduler& scheduler, std::unique_ptr<RtlBackend> backend, FpgaComponentConfig config);
    ~FpgaComponent() override;

    const char* typeId() const override { return "digital.generic_fpga"; }
    std::span<Pin> pins() override { return m_pins; }

    void onAssignedIndex(uint32_t index) override { m_componentIndex = index; }

    void stamp(MnaMatrixView& matrix) override;
    void postStep(uint64_t) override {}

    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}

    PluginHealthStatus health() const override { return m_health; }
    std::span<const uint32_t> leakagePinIndices() const override { return m_inputLocalIndices; }

    /** Compila (com cache, ver GhdlBackend) e inicia o processo GHDL, usando a configuração
     * (sources/top/standard) atual -- ver `setSources()`. Lança se `compile()` falhar (erro de
     * VHDL, ver plano Caso C; quem chama decide como reportar). Força reamostragem incondicional
     * de TODOS os pinos de entrada na próxima `advanceLockstep` (plano, "Initial-input
     * correctness": uma entrada já em nível alto ANTES do FPGA iniciar não pode ser perdida). */
    void start();
    void stop();
    void restart();

    /** Atualiza sources/top/standard pra uso no PRÓXIMO `start()`/`restart()` -- não afeta uma
     * simulação já rodando (verbo `setFpgaConfig`, Step 6). Contagem de bits de entrada/saída
     * (`ports`) permanece FIXA depois da criação nesta passada -- mudar o número de portas exige
     * recriar o componente (ver plano, `AffectsPinCount`; não coberto no Step 6, deixado pro
     * follow-up de Step 7). */
    void setSources(std::vector<std::string> sources, std::string topEntity, std::string standard);

    /** Compatibilidade sincrona para chamadores isolados. SimulationSession usa as fases do
     * contrato comum AcceptedStepParticipant para sobrepor calculos independentes. */
    void advanceLockstep(uint64_t previousNs, uint64_t nextNs);
    /** Enfileira o avanço sem esperar pela resposta. A sessao executa esta fase para todos os
     * AcceptedStepParticipant antes de coletar qualquer resposta. */
    void requestAcceptedStep(uint64_t previousNs, uint64_t nextNs) override;
    /** Aguarda e prepara a resposta previamente enfileirada sem publicar saidas. */
    void finishAcceptedStep() override;
    /** Valida mudancas e reserva o dirty-set antes da fase global de publicacao. */
    void prepareAcceptedStepPublication() override;
    /** Publica a resposta preparada depois que todos os participantes terminaram a coleta. */
    void publishAcceptedStep() noexcept override;
    /** A rodada GHDL avancou e nao pode ser revertida; falha o backend para impedir descompasso. */
    void cancelAcceptedStep() noexcept override;

    FpgaController& controller() { return m_controller; }
    /** Log combinado do processo GHDL atual/último -- só leitura, exposto separado de `controller()`
     * pra `SimulationSession::fpgaLogs() const` (verbo IPC `getFpgaLogs`) não precisar de
     * `const_cast` pra um acesso que é conceitualmente const (mesmo formato de `McuComponent::
     * qemuLogs() const`). */
    std::string logs() const { return m_controller.logs(); }

private:
    bool applyOutputChanges(std::span<const GhdlChangeEntry> changes);
    void transitionToFaulted();

    simulation::Scheduler& m_scheduler;
    FpgaController m_controller;
    RtlCompileRequest m_compileRequest; // sources/topEntity/standard atuais -- ver setSources()
    std::vector<Pin> m_pins;
    std::vector<FpgaPinBit> m_pinBits; // mesma ordem/tamanho de m_pins
    std::vector<uint32_t> m_inputLocalIndices; // leakagePinIndices() -- só pinos de entrada
    /** Indexado pela MESMA posição de `m_pins`/`m_pinBits` -- pra pino de entrada, é o último
     * valor lido via `matrix.getNodeVoltage()`; pra pino de saída, é o último valor recebido do
     * GHDL. Um pino nunca é os dois, então um array serve pros dois papéis sem união/variant. */
    std::vector<LogicValue> m_currentValue;
    /** Só significativo pra pinos de entrada -- último valor efetivamente mandado ao GHDL, pra
     * `advanceLockstep` só publicar o DIFF, exceto quando `m_forceFullInputResend` está ligado. */
    std::vector<LogicValue> m_lastSentToGhdl;
    std::vector<GhdlChangeEntry> m_inputChangesScratch;
    std::vector<GhdlChangeEntry> m_stagedOutputChanges;
    std::unordered_map<uint64_t, uint32_t> m_outputLocalIndex;
    double m_vcc;
    std::chrono::milliseconds m_advanceTimeout;
    uint32_t m_componentIndex = kNoIndex;
    bool m_forceFullInputResend = true;
    bool m_advancePending = false;
    bool m_stagedReady = false;
    std::chrono::steady_clock::time_point m_advanceDeadline{};
    PluginHealthStatus m_health = PluginHealthStatus::Ok;
};

} // namespace lasecsimul::fpga
