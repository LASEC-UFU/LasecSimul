#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <stdexcept>
#include <unordered_map>
#include <vector>
#include "lasecsimul/IComponentModel.hpp"
#include "lasecsimul/IMcuAdapter.hpp"
#include "lasecsimul/QemuModule.hpp"
#include "mcu/McuController.hpp"
#include "mcu/CheckedFirmware.hpp"
#include "mcu/McuPinVoltage.hpp"
#include "mcu/McuI2cWire.hpp"
#include "mcu/McuSpiWire.hpp"
#include "mcu/qemu/HostEvent.hpp"
#include "simulation/Scheduler.hpp"

namespace lasecsimul::mcu {

/**
 * Ponte entre `IMcuAdapter` (declarativo) e `IComponentModel` (entra no Netlist/Scheduler como
 * qualquer outro componente, com pinos reais ligáveis por fio) -- a peça que faltava: sem isso,
 * um registrador GPIO escrito pelo QEMU nunca chegava a afetar o circuito de verdade.
 *
 * Deliberadamente NEUTRO quanto a chip: só chama `QemuModule::isOutputEnabled()`/`outputLevel()`/
 * `setInputLevel()` genericamente pra todo `PinMapping` de `m_adapter.pinMap()` -- nunca sabe o
 * que cada bit significa (isso é só do módulo concreto, ex: `Esp32GpioModule`). A detecção de
 * qual módulo é dono de cada `regAddr` usa a MESMA `QemuArenaBridge::dispatch()` que já existia.
 *
 * A sincronização segue o princípio usado por `QemuDevice::runEvent()` no SimulIDE: o QEMU publica
 * o próximo timestamp virtual, ações do mesmo instante são drenadas em lote e uma ação futura é
 * colocada exatamente nesse instante na fila do Scheduler. O passo interno e o refresh visual não
 * participam desse handshake; assim preservamos timing/determinismo sem polling por passo de MNA.
 */
class McuComponent final : public IComponentModel {
public:
    // Explicit owned-image path, on the Scheduler worker outside its lock.
    // Fixed-frequency checked provider; the legacy loader remains the default.
    void loadCheckedFirmware(CheckedFirmware image);
    bool validateCheckedFirmware(const CheckedFirmware&,bool sharedService=false,bool allowSharedClock=false) const;
    int setCheckedIrq(unsigned line,bool level);
    /** (componentIndex deste MCU, bus I2C, transferência) -> resultado. `componentIndex` vai
     * primeiro (não capturado na lambda de quem registra) porque `SimulationSession::addComponent`
     * monta o handler ANTES de `componentIndex` existir (só é atribuído depois, via
     * `onAssignedIndex`) -- ver `resolveI2cTransferUnlocked`. */
    using I2cTransferHandler = std::function<I2cTransferResult(uint32_t, uint32_t, const I2cTransfer&)>;
    /** Os bytes que um SPI deste MCU transmite sem bordas, até `untilNs`: entrega aos escravos os que já
     * foram amostrados, mostra as bordas aos instrumentos (no passo aceito) e tira de `wire` os que
     * terminaram. `misoReplies`: (rx_seq, byte) de cada resposta. Na thread do Scheduler, com o mutex do
     * callback. */
    using SpiWireHandler = std::function<void(uint32_t mcuIndex, McuSpiWire& wire, uint64_t untilNs, WireMoment moment,
                                              std::vector<std::pair<uint32_t, uint8_t>>& misoReplies)>;
    /** As bordas de um barramento I2C de transferência direta, até `untilNs` (tempo aceito): vão aos
     * instrumentos dos dois fios e saem de `wire`. Mesma thread e mesmo mutex. */
    using I2cWireHandler = std::function<void(uint32_t mcuIndex, McuI2cWire& wire, uint64_t untilNs)>;
    McuComponent(std::unique_ptr<IMcuAdapter> adapter, simulation::Scheduler& scheduler, std::span<const Pin> requestedPins = {});
    ~McuComponent() override;

    const char* typeId() const override { return m_adapter->chipId(); }
    std::span<Pin> pins() override { return m_pins; }

    void stamp(MnaMatrixView& matrix) override;
    /** Cada pino é um driver (ou uma entrada) contra a terra: stamp() só usa addConductanceToGround,
     * addCurrentToGround e getNodeVoltage. As redes da placa ficam em sistemas separados, e a borda de um pino resolve
     * só a rede dele. */
    bool pinsElectricallyIndependent() const override { return true; }
    void postStep(uint64_t) override {} // não usado -- self-agendamento via onAssignedIndex/scheduleEvent

    /** `kPinChangeEventTag` (Types.hpp): ÚNICA fonte de borda do pino RST/EN -- disparado pelo
     * framework (`SimulationSession::settleStep()`) só depois do solver MNA convergir E só numa
     * transição REAL de nível (`wasHigh != isHigh` contra a tensão anterior já resolvida), nunca
     * durante uma iteração intermediária de Newton. Substitui a comparação manual de tensão que
     * `stampResetPin()` fazia antes (ver histórico: comparar a leitura de CADA stamp() contra uma
     * suposição não observada causava reset fantasma no cold-start, quando a 1ª stamp() via ~0V
     * antes de o solver convergir -- mesma categoria de bug que o SimulIDE real evita não lendo
     * tensão de pino dentro do laço do solver, só via callback pós-solve do próprio nó). */
    void onEvent(const ComponentEvent& event) override;

    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}

    /** Uma propriedade `uart{N}_tx_monitor_hex`/`uart{N}_rx_monitor_hex` por USART que o adaptador
     * declara em `memoryRegions()` (`ModuleKind::Usart`) -- drena (hex, atômico) o buffer de monitor
     * fora da banda do módulo real (`QemuModule::drainMonitorByte`), alimentando "Abrir monitor
     * serial UARTx" (`mcuCommands.ts::openSerialMonitor`, via `getProperty` IPC genérico) SEM exigir
     * fio nenhum -- equivalente ao `SerialMonitor` real do SimulIDE que lê direto do `UsartModule`
     * do MCU. Somente leitura (`set` no-op); ausente do painel de propriedades
     * (`PropertySchemaHidden`). Vazio (`{}`) se o adaptador não declarar nenhum USART. */
    std::vector<PropertyDescriptor> propertyDescriptors() override;

    /** Se `localPinIndex` carrega agora a linha TX de uma USART (o pino dedicado, ou uma linha de
     * GPIO roteada para ela), devolve em hex lowercase os bytes da fila byte-exata que o adaptador
     * reserva aos receptores UART ligados por fio que o `receiver` (índice do componente) ainda não
     * leu. Cada receptor recebe todos os bytes (ver `setUartTapReceivers`).
     * `nullopt` significa "este pino nao e' TX de USART (ou o adaptador nao oferece wire tap)";
     * string vazia significa "e' um TX valido, mas nao ha byte novo". `busy=true` pede que o
     * chamador tente novamente sem consumir o receptor eletrico, evitando inversao de mutex entre
     * Scheduler e a thread/callback da MCU. */
    std::optional<std::string> tryDrainUartTxWireTap(size_t localPinIndex, uint32_t receiver, bool& busy) const;
    /** Pela sessão, antes de cada Run: os receptores UART (componente, pino deste MCU no nó do `rx`
     * dele). Um byte do tap vai para todos os que estão num pino que carrega aquele TX, mesmo os que
     * ainda não leram nada. */
    void setUartTapReceivers(const std::vector<std::pair<uint32_t, size_t>>& receiverPins);
    /** Mesma condição de pino-fonte de `tryDrainUartTxWireTap()`, sem drenar nada: pino que carrega
     * agora o TX de uma USART cujo módulo publica a cópia byte-exata consumida pelos receptores do
     * circuito -- o pino dedicado, ou uma linha de GPIO roteada para ele (no ESP32, o U0TXD no
     * GPIO1). */
    bool pinHasUartTxWireTap(size_t localPinIndex) const;
    /** Repassa ao adaptador (ver `IMcuAdapter::setPinTransitionsObserved`). `SimulationSession`
     * chama isto a cada topologia, e quando um instrumento muda de modo. */
    void setPinTransitionsObserved(size_t localPinIndex, PinObservation observation);
    /** Pela sessão, a cada topologia: há algo (além de túneis) no nó deste pino. Um pino dedicado de
     * USART solto não entrega nível ao periférico (o pad roteado é quem manda), e a mudança de um pino
     * solto não resolve o circuito (ver refreshPinStatesLocked). Padrão: ligado. */
    void setPinConnected(size_t localPinIndex, bool connected);

    /** Pela sessão, depois de cada solução: a tensão nova dos nós em que este MCU tem pino, com o lock do
     * Scheduler tomado. A estampa do MCU não depende dela (só do estado dos pinos), então ela vai direto
     * aos módulos, sem reestampar; true quando isso mudou uma saída e o MCU tem de ser estampado. */
    bool applyNodeVoltages(std::span<const McuPinVoltage> voltages);

    /** Pela sessão, a cada passo aceito com algo a integrar no circuito (um capacitor, um processo): até quando as
     * tensões entregues valem (analogHorizonNs). `settled`: nada além da integração mudou neste passo.
     * Sem nada a integrar, `noteAnalogStep(0, 0, true)`: só um evento as muda. */
    void noteAnalogStep(uint64_t previousNs, uint64_t nowNs, bool settled);
    // Owner, with Core mutex held, after acceptance and final convergence.
    // Checked capture models only; no native CPU call in this boundary.
    void acceptCheckedInputs(uint64_t atNs);
    // Pure input-domain preparation on the settled Core owner. No CPU call.
    bool publishCheckedInputWindow(uint64_t atNs);

    /** Agrega a saúde do adaptador (`create`/`build_launch_args`/`get_memory_regions`/
     * `get_pin_map`/`create_modules`, ver `NativeMcuAdapterProxy`) com a de cada módulo concreto
     * (`writeRegister`/`readRegister`/etc, ver `QemuModuleProxy`) -- `Faulted` se qualquer um dos
     * dois relatar `Faulted`, senão `Lagging` se qualquer um relatar `Lagging`, senão `Ok`. Built-in
     * (chip nativo compilado no Core, se algum dia existir) nunca sobrescreve nem adapter nem
     * módulo, então isto sempre devolve `Ok` pra esse caso -- mesma composicionalidade de
     * `IComponentModel::health()`/`IMcuAdapter::health()`/`QemuModule::health()` (achado de
     * auditoria arquitetural 2026-07-09: MCU não tinha NENHUMA contenção de crash até esta
     * correção). */
    PluginHealthStatus health() const override;

    void onAssignedIndex(uint32_t index) override;
    /** Identidade densa do MCU lógico. Reutiliza o índice estável do componente; relaunch do
     * QEMU não reconstrói o componente e, portanto, não altera este valor. */
    uint64_t runtimeInstanceId() const noexcept { return static_cast<uint64_t>(m_componentIndex) + 1u; }
    const std::string& vnextArtifactEventNameForTesting() noexcept {
        return m_controller.vnextBAttachment().artifactEventName();
    }
    /** Reserva uma nova geração de launch no cold path. A reserva não sofre rollback. */
    uint64_t reserveLaunchGeneration() {
        uint64_t current = m_launchGeneration.load(std::memory_order_relaxed);
        for (;;) {
            if (current == UINT64_MAX) throw std::overflow_error("launch generation exhausted");
            if (m_launchGeneration.compare_exchange_weak(current, current + 1,
                    std::memory_order_acq_rel, std::memory_order_relaxed)) return current + 1;
        }
    }
    uint64_t launchGenerationForTesting() const noexcept { return m_launchGeneration.load(std::memory_order_acquire); }
    void setI2cTransferHandler(I2cTransferHandler handler) { m_i2cTransferHandler = std::move(handler); }
    /** Tensão do nível alto de um pino dirigido. */
    static constexpr double driveHighVolts() { return kDriveHighVolts; }
    void setSpiWireHandler(SpiWireHandler handler) { m_spiWireHandler = std::move(handler); }
    void setI2cWireHandler(I2cWireHandler handler) { m_i2cWireHandler = std::move(handler); }
    /** O que o barramento de um controlador I2C responde, sabido de antemão (0: cada transferência espera a
     * resposta). Ver lasec_at_control_page::core_i2c_accept. */
    void setI2cAcceptance(uint32_t bus, uint64_t word);
    /** Algum barramento responde antes do relógio (LASEC_AT_I2C_EARLY): o QEMU pode parar só esperando a resposta. */
    bool i2cEarly() const { return m_i2cEarly.load(std::memory_order_relaxed); }
    /** O fio do barramento `bus`, para pôr nele uma transferência direta. Dentro de I2cTransferHandler. */
    McuI2cWire& i2cWireToFill(uint32_t bus) {
        m_wireActive.store(true, std::memory_order_release);
        return m_i2cWires[bus % m_i2cWires.size()];
    }
    /** Leva os bytes sem bordas até `untilNs` (ver SpiWireHandler e I2cWireHandler). Pela sessão antes de cada settle e de
     * cada passo de tempo: nada no circuito muda entre um byte e o instante dele. Barato sem nenhum. */
    void advanceWires(uint64_t untilNs, WireMoment moment) {
        if (!m_wireActive.load(std::memory_order_acquire)) return;
        std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
        advanceWiresLocked(untilNs, moment);
    }
    /** Pela sessão, a cada topologia (simulação parada): pares de pinos (clock, dado) cujos fios só
     * ligam escravos SPI que aceitam bytes inteiros -- ver `IMcuAdapter::setSpiBytePairs`. */
    void setPinSteady(size_t localPinIndex, bool steady); // ver IMcuAdapter::setPinSteady
    void setPinFeedsBack(size_t localPinIndex, int32_t feedsBack); // ver IMcuAdapter::setPinFeedsBack
    void setPinPeerReachable(size_t localPinIndex, bool reachable); // ver IMcuAdapter::setPinPeerReachable
    /* A entrega do byte (ABI 3.12, docs/85): o pino esta' num fio que so' liga pinos de outros MCUs, os de `receivers` (vazio:
     * nao esta'). Cada quadro de UART que comeca a sair por ele vai, no mesmo instante, ao receptor do outro lado, que o
     * decodifica de antemao e entrega o byte ao guest com a hora marcada (so' com um QEMU de transporte 1.7). */
    void setPinUartLink(size_t localPinIndex, std::vector<std::pair<McuComponent*, uint32_t>> receivers);
    uint64_t uartFramesAccepted() const { return m_uartFramesAccepted.load(std::memory_order_relaxed); }
    void setSpiBytePairs(std::vector<uint32_t> clockPins, std::vector<uint32_t> dataPins,
                         std::vector<uint32_t> misoPins);
    /** Repassa pro adaptador concreto -- ver `IMcuAdapter::resolveI2cPinIndex`. `McuComponent`
     * continua neutro de chip (não interpreta o resultado, só repassa o índice de pino pra quem
     * chamou resolver a topologia -- `SimulationSession`). */
    std::optional<uint32_t> resolveI2cPinIndex(uint32_t bus, bool sda) const {
        return m_adapter->resolveI2cPinIndex(bus, sda);
    }

    /** Inicia o processo QEMU real com o firmware indicado -- chamado via IPC `loadMcuFirmware`
     * (`CoreApplication.cpp`, `extension/src/mcu/mcuCommands.ts`). `arenaName` deve ser único por
     * instância (várias MCUs no mesmo projeto = várias arenas, nunca uma global). */
    void loadFirmware(const std::filesystem::path& firmwarePath, const std::string& arenaName,
                      const std::string& qemuBinaryOverride = {}, McuDebugOptions debug = {},
                      RuntimeLaunchIdentity identity = {});
    uint16_t gdbPort() const { return m_gdbPort; }
    void stopFirmware();
    bool firmwareRunning() const;
    uint64_t qemuProcessIdForTesting() const { return m_controller.processIdForTesting(); }
    std::string qemuLogs() const;

    /** Estado do pino RST (ModuleKind::Reset, ex: EN do ESP32) na última borda confirmada via
     * `onEvent()` -- exposto só pra teste confirmar a borda sem precisar reler tensão de matriz. */
    bool resetPinHigh() const { return m_resetPinHigh; }
    uint64_t stampCountForTesting() const { return m_stampCount; }
    /** Quantas vezes `loadFirmware()` executou de verdade (chamada explícita OU reload disparado
     * por `onEvent()` numa borda de subida do RST/EN) -- exposto só pra teste provar que um
     * `loadFirmware()` legítimo nunca dispara UM SEGUNDO reload espúrio sozinho (achado 2026-07-17:
     * a 1ª subida natural do próprio pull-up de RST, logo após o `loadFirmware()` inicial, tinha
     * virado uma "borda" e recarregava tudo de novo -- ver guarda `!firmwareRunning()` em
     * `onEvent()`). */
    uint64_t loadFirmwareCallCountForTesting() const { return m_loadFirmwareCallCount; }
    bool pollingForTesting() const {
        return m_polling.load(std::memory_order_acquire);
    }
    bool pollThreadRunningForTesting() const {
        return m_callbackState->pollThreadRunning.load(std::memory_order_acquire);
    }
    bool pollEventScheduledForTesting() const {
        std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
        return m_pollWakeup.armedNs != QemuModule::kNoWakeup;
    }
    uint64_t pollGenerationForTesting() const {
        std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
        return m_pollGeneration;
    }
    bool pollDoorbellBoundForTesting() const {
        std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
        return m_callbackState->doorbell != qemu::kNoHostEvent;
    }
    bool pollWorkerLaunchFailedForTesting() const {
        return m_callbackState->pollWorkerLaunchFailed.load(std::memory_order_acquire);
    }
    uint64_t pollDoorbellWakeCountForTesting() const {
        return m_callbackState->doorbellWakeCount.load(std::memory_order_relaxed);
    }
    uint64_t pollWaitFailureCountForTesting() const {
        return m_callbackState->multiWaitFailedCount.load(std::memory_order_relaxed) +
               m_callbackState->singleStopWaitFailedCount.load(std::memory_order_relaxed);
    }
    void ringPollDoorbellForTesting();
    /** TEMPORARY (ConsumerTrace investigation) -- dumps the arena-consumer D0-D6 trace + recorded
     * wait-threshold violations to stderr. No-op (prints one line saying so) unless
     * LASECSIMUL_MCU_CONSUMER_TRACE=1 is set. Intended to be called only on
     * queue-full/termination/test-failure, never per-operation. See ConsumerTrace.hpp. Remove
     * once the investigation concludes. */
    static void dumpConsumerTraceForTesting();
    /** TEMPORARY (ConsumerTrace investigation, round 2) -- same data as
     * dumpConsumerTraceForTesting(), but written synchronously to a local file
     * (LASECSIMUL_MCU_CONSUMER_TRACE_FILE, default "consumer_trace_dump.txt") instead of the
     * piped stderr capture -- more resistant to the pre-existing OPEN/SECONDARY crash that has
     * repeatedly cut the stderr dump off. Remove once the investigation concludes. */
    static void dumpConsumerTraceToFileForTesting();
    /** TEMPORARY (ConsumerTrace investigation, round 6: Release-vs-Debug validation) -- returns
     * the max queue occupancy observed by the existing pressure tracker (diag::pressureState(),
     * already built in round 2/3) since the last call, then resets it to 0 -- lets a caller sample
     * a lightweight per-cycle summary without dumping the full trace. Reads/resets existing
     * state, adds no new capture mechanism. Returns 0 (no-op) unless
     * LASECSIMUL_MCU_CONSUMER_TRACE=1. Remove once the investigation concludes. */
    static uint64_t peekAndResetMaxQueueOccupancyForTesting();
    /** TEMPORARY (ConsumerTrace investigation, round 7: restart-timebase audit) -- exposes
     * m_qemuTimeOriginNs (the Scheduler::nowNs() snapshot taken at the START of the most recent
     * loadFirmwareLocked() call, which every subsequent eventNs for this MCU/cycle is computed
     * relative to -- see qemuEventTimeNs() in this .cpp). Lets a caller check for a stale/carried
     * timebase across restarts without guessing. Remove once the investigation concludes. */
    uint64_t qemuTimeOriginNsForTesting() const { return m_qemuTimeOriginNs.load(std::memory_order_relaxed); }
    /** D2 STAGE 1 (2026-08-29) -- read-only access to the published coreProgressNs field and its
     * publish counter, for smoke/lifecycle verification only (see qemu_arena_abi.h). */
    uint64_t coreProgressNsForTesting() const {
        const LsdnQemuArena* a = m_controller.arenaBridge().arena();
        return a ? a->coreProgressNs : 0;
    }
    uint64_t corePublishCountForTesting() const { return m_controller.arenaBridge().publishCountForTesting(); }
    /** TEMPORARY (ConsumerTrace investigation, round 8: I2C0 0x3ff53058 healthy-vs-terminal
     * baseline) -- call at the start of each restart cycle to reset the per-cycle address-watch
     * and backlog-horizon rings (see ConsumerTrace.hpp), and at the end of a CLEAN cycle to print
     * one aggregate summary line (no per-event dump). Both no-op unless
     * LASECSIMUL_MCU_CONSUMER_TRACE=1. Remove once the investigation concludes. */
    static void resetPerCycleWatchesForTesting();
    static void printAddressWatchSummaryForTesting(int cycle);

    /** Abre a arena SEM iniciar nenhum processo QEMU -- só pra teste poder simular escritas de
     * registrador manualmente (mesmo papel de QemuArenaBridgeTest), sem precisar de um binário
     * real nem de firmware. Produção sempre usa loadFirmware(), nunca isto direto. */
    void openSyntheticArenaForTesting(const std::string& arenaName);
    qemu::QemuArenaBridge& arenaBridge() { return m_controller.arenaBridge(); }
    /** Indica que esta instância usa o transporte VNEXT-B em vez da arena legada. */
    bool vnextBActive() const noexcept { return m_controller.vnextBActive(); }
    /** Lockstep exato (QEMU VNEXT_B com -icount, ver lasec_at_control_page): teto SEM folga para o
     * Scheduler -- o instante que o QEMU provou ter alcançado, na timeline do Scheduler (a origem,
     * enquanto ele ainda não publicou nada). `std::nullopt` fora do lockstep. Só lê atômicos. */
    std::optional<uint64_t> lockstepLimitNs() const;
    /** Lockstep: o instante (timeline do Scheduler) em que o guest está parado esperando o Core, ou nullopt se ele não
     * pediu uma sincronização que o Core ainda não atendeu. */
    std::optional<uint64_t> lockstepWaitNs() const;
    /** Lockstep: outro MCU espera o Core em `coreNs`, e o Core não passa do que este ainda não provou. O QEMU avisa
     * ao passar desse instante, sem parar (ABI 1.5, core_report_ns). Um pedido igual ao último não se repete. */
    void requestLockstepReport(uint64_t coreNs);
    /** Lockstep: tempo de host em que uma sincronização deste guest esperou outro MCU provar o instante dela
     * (ABI 1.5, core_peer_wait_ns): o esticamento de tempo real do QEMU não a conta como custo fixo. */
    void addLockstepPeerWait(uint64_t hostNs);
    /** O circuito assentou (SimulationSession::settleStep() sem mais trabalho) ou a worker do
     * Scheduler terminou um runUntil() (TimeSettledFn): libera a fila da arena LEGACY que esperava o
     * settle da última mudança terminar. */
    void onSettleFinished();
    /** Lockstep exato: chamado pela worker do Scheduler ao fim de cada ciclo (sem o mutex dele).
     * Entrega ao QEMU as entradas do instante atual e publica até onde o Core processou tudo e o
     * próximo evento (o horizonte que o guest não pode passar sem sincronizar). `peersProvenNs`: o
     * menor instante (timeline do Scheduler) provado pelos outros MCUs em lockstep. `scheduleNs`:
     * Scheduler::realTimeScheduleNs(), para o QEMU acompanhar o tempo real. */
    void publishLockstepTime(uint64_t nowNs, uint64_t nextEventNs, uint64_t nextHardEventNs,
                             uint64_t peersProvenNs = UINT64_MAX,
                             std::optional<uint64_t> scheduleNs = std::nullopt,
                             uint64_t consumerLimitNs = UINT64_MAX);
    /** Last granted horizon in Core time. A new capture must account for this
     * outstanding permission before imposing a smaller recording window. */
    std::optional<uint64_t> lockstepGrantedUntilNs() const;
    /** Conservative issued/proven frontier, in Core time. Atomic reads only:
     * usable by owner-thread credit checks while the Scheduler mutex is held. */
    std::optional<uint64_t> lockstepIssuedUntilNs() const;
    /** Lockstep, worker do Scheduler (sem o mutex dele): entrega ou agenda o que o QEMU publicou desde a
     * última vez. Só o que muda um pino ligado ao circuito marca o componente: um aviso do QEMU sozinho não
     * refaz a solução do circuito. Barato quando não há nada novo. */
    void serviceArtifact();
    /** Há algo do QEMU que serviceArtifact() ainda não viu. */
    bool artifactHasNews();
    /** Tudo que o guest fez até o instante que provou já está no circuito (sem lockstep: sempre). */
    bool caughtUpWithArtifact();
    /** A tensão de algum pino sem fio mudou depois do último solve (ver scheduleIsolatedRefresh). */
    bool isolatedVoltagesStale() const;
    /** `true`: a worker olha artifactHasNews() antes de dormir e o QEMU não toca a campainha. */
    void watchArtifact(bool awake);
    /** LQEMU P5: um QEMU dentro deste processo, com a vCPU como fibra desta thread: executa até ele devolver a vez. */
    bool driveArtifact();
    /** Lockstep em tempo real: esticamento do tempo de instrução aplicado pelo QEMU (1 = exato). */
    double lockstepCpuDilation() const;

    /** Achado 2026-07-22 (indicador "MCU real-time ratio" sempre em 0%, mesmo com o MCU rodando
     * normalmente): `arena->qemuTime` NUNCA é escrito pelo fork QEMU real (confirmado lendo
     * simuliface.c -- só existe como variável LOCAL dentro de getQemu_ps(), nunca atribuído ao
     * campo do arena) -- fica 0 pra sempre, então ler esse campo direto (como
     * `SimulationSession::firstMcuVirtualTimeNs` fazia antes desta correção) sempre dava 0. O tempo
     * virtual só chega EMBUTIDO em cada evento processado (`simuTimePs`, escrito tanto pelos
     * heartbeats `SIM_EVENT` quanto por cada leitura/escrita de registrador) -- por isso
     * `pollStepLocked()` atualiza este campo a cada evento (mesma técnica do
     * `QemuIcountCalibrator::pumpArenaFor`), e este getter expõe o valor mais recente. `std::atomic`
     * porque é lido de uma thread diferente da que escreve (poll thread ou chamador síncrono vs. a
     * thread que atende `getSimulationTime` via IPC). */
    // PLAN_MTTCG_VNEXT_B_CAUSALITY.md section 10.5: VNEXT_B never writes m_latestVirtualTimePs
    // (wrong unit -- see m_latestVnextBVirtualTimeNs's own comment), so this must also read the
    // VNEXT_B field or every VNEXT_B session reports zero progress here forever, regardless of
    // how much the guest actually advanced. Only one of the two is ever nonzero per session.
    uint64_t latestVirtualTimeNs() const {
        const uint64_t legacyNs = m_latestVirtualTimePs.load(std::memory_order_relaxed) / 1000u;
        const uint64_t vnextBNs = m_latestVnextBVirtualTimeNs.load(std::memory_order_relaxed);
        uint64_t checkedNs=m_checkedVirtualTimeNs.load(std::memory_order_acquire);
        if(const auto position=m_checkedPosition.load(std::memory_order_acquire)){
            const uint64_t absolute=position->load(std::memory_order_acquire);
            const uint64_t origin=m_checkedPositionOriginNs.load(std::memory_order_relaxed);
            checkedNs=std::max(checkedNs,absolute-std::min(absolute,origin));
        }
        return std::max({legacyNs,vnextBNs,checkedNs});
    }
    /** Relógio do MCU, para o indicador da tela: `latestVirtualTimeNs()` só anda quando o firmware mexe em
     * um periférico, e um firmware quieto (`delay()`, esperando um botão) aparecia como "MCU 0%". */
    uint64_t clockNs() const { return std::max(latestVirtualTimeNs(), lockstepProvenNs()); }
    uint64_t vnextI2cCompletionCountForTesting() const {
        return m_vnextI2cCompletionCount.load(std::memory_order_relaxed);
    }
    uint64_t vnextI2cSubmissionCountForTesting() const {
        return m_vnextI2cSubmissionCount.load(std::memory_order_relaxed);
    }
    uint64_t vnextArtifactProgressForTesting() const noexcept {
        return m_controller.vnextBAttachment().artifactProgressForTesting();
    }
    // E118 (EVIDENCE.md, 2026-09-05): a live QEMU process (firmwareRunning()==true) is not, by
    // itself, proof of a healthy session -- artifact_state can become LASEC_AT_FAILED mid-run.
    // Callers doing their own pass/fail classification (the production-scale test harness in
    // particular) must check this alongside firmwareRunning(), not instead of it.
    bool vnextArtifactFatal() const { return m_controller.vnextBAttachment().isArtifactFatal(); }
    // E142 (EVIDENCE.md, 2026-09-08): read-only escape hatch for the causal-bisection diagnostic
    // in SessionRestartStressTest.cpp -- exposes the real VnextBAttachment so a test can read raw
    // ring/control-page state (write_seq/read_seq per lane, artifact_state/core_state) that no
    // existing *ForTesting() wrapper surfaces. No behavior change, no stderr, no env var.
    const qemu::VnextBAttachment& vnextBAttachmentForTesting() const { return m_controller.vnextBAttachment(); }

    /** Achado 2026-07-23 (sincronização de ritmo, ver .claude/plans/humble-waddling-parnas.md):
     * mesma fonte de `latestVirtualTimeNs()`, mas já traduzida pra timeline do `Scheduler`
     * compartilhado (mesma tradução que `pollStepLocked()` já faz pra `eventNs`) -- comparável
     * direto contra `Scheduler::nowNs()`. Usado por `SimulationSession::computeSlowestMcuPositionNs()`
     * pra alimentar `Scheduler::AdvanceLimitFn` (o elétrico nunca corre mais que uma folga fixa à
     * frente da posição confirmada do MCU mais lento). `std::nullopt` se nenhum evento foi
     * processado ainda (boot ou logo após uma recarga de firmware). Implementado no .cpp porque
     * `qemuEventTimeNs()` é uma função livre dentro do namespace anônimo de McuComponent.cpp. */
    std::optional<uint64_t> pacingPositionNs() const;

private:
    std::unique_ptr<CheckedMcuRuntime> m_checkedRuntime;
    std::atomic<bool> m_hasAcceptedCheckedInputs{false};
    std::atomic<uint64_t> m_checkedVirtualTimeNs{0};
    std::atomic<std::shared_ptr<const std::atomic<uint64_t>>> m_checkedPosition;
    std::atomic<uint64_t> m_checkedPositionOriginNs{0};
    class CheckedRuntime;
    /** PERF-12 (docs/33-plano-revisao-arquitetural-core.md, alternativa C): sobrevive à destruição
     * do McuComponent -- mantida viva pela `shared_ptr` que a própria thread de poll dedicada
     * carrega, então `pollThreadRunning`/`mutex` continuam seguros de tocar mesmo depois de `owner`
     * virar nullptr (ver `runBackgroundPollLoop`, que nunca guarda um `McuComponent*` cru fora do
     * escopo do lock). */
    struct CallbackState {
        CallbackState();
        ~CallbackState();
        mutable std::recursive_mutex mutex;
        McuComponent* owner = nullptr;
        std::atomic<bool> pollThreadRunning{false};
        std::atomic<bool> pollWorkerLaunchFailed{false};
        qemu::HostEvent stopEvent = qemu::kNoHostEvent;
        qemu::HostEvent doorbell = qemu::kNoHostEvent;
        std::string expectedDoorbellArenaName;
        uint32_t boundedWaitTimeoutMs = 5;
        std::atomic<uint64_t> doorbellWakeCount{0};
        std::atomic<uint64_t> stopEventWakeCount{0};
        std::atomic<uint64_t> normalTimeoutCount{0};
        std::atomic<uint64_t> doorbellUnavailableFallbackWaits{0};
        std::atomic<uint64_t> multiWaitFailedCount{0};
        std::atomic<uint64_t> singleStopWaitFailedCount{0};
        std::atomic<uint64_t> level3SleepFallbackCount{0};
    };
    /** Resultado de uma tentativa de poll -- ver `pollStepLocked()`. */
    enum class PollStep { NoEvent, DispatchedReady, DeferredFuture };
    /** Achado 2026-07-21 (relato ao vivo do usuário: simulação travava em 0% depois de alguns
     * minutos rodando): `Scheduler::runUntil()` segura `Scheduler::m_mutex` pelo laço de settle
     * inteiro, e `stamp()` (chamado de dentro dele) adquire `m_callbackState->mutex` NESSA ordem
     * (Scheduler::m_mutex -> CallbackState::mutex) -- sempre na própria thread do Scheduler. A
     * thread de poll dedicada (`runBackgroundPollLoop`) faz o INVERSO: seguraria
     * `m_callbackState->mutex` e SÓ ENTÃO chamaria `Scheduler::markDirty()`/`scheduleEvent()`/
     * `scheduleAt()` (que adquirem `Scheduler::m_mutex`) -- inversão clássica de ordem de lock.
     * Quando a thread do Scheduler está em `stamp()` do MESMO MCU (segurando as duas, nessa ordem)
     * exatamente quando a thread de poll despacha um evento (segurando a primeira, querendo a
     * segunda), as duas travam para sempre. `pollStepLocked()`/`schedulePollAt()`/
     * `scheduleModuleWakeup()`/`scheduleWakeupsForAllModules()` aceitam este vetor opcional: quando
     * não-nulo, QUALQUER chamada que tocaria o Scheduler é empacotada aqui em vez de disparada na
     * hora -- `runBackgroundPollLoop()` as executa DEPOIS de soltar `m_callbackState->mutex`,
     * nunca segurando as duas ao mesmo tempo. `nullptr` (default) preserva o comportamento direto
     * de sempre para quem já é seguro (stamp()/onPollEvent() legado, chamados só pela própria
     * thread do Scheduler com `Scheduler::m_mutex` já liberado antes do callback, ver
     * `Scheduler::processNextEventLocked`). */
    struct DeferredSchedulerCall {
        simulation::Scheduler* scheduler = nullptr;
        std::shared_ptr<simulation::Scheduler::Timer> timer; // nulo: marca `dirtyComponent`
        uint64_t atNs = 0;
        uint64_t version = 0;
        simulation::LockstepSync sync = simulation::LockstepSync::Soft;
        uint32_t dirtyComponent = 0;
        void operator()() const {
            if (timer) scheduler->setTimer(timer, atNs, sync, version);
            else scheduler->markDirty(dirtyComponent);
        }
    };
    /** Um despertar deste MCU na fila do Scheduler. Com o mutex do callback tomado. */
    struct Wakeup {
        std::shared_ptr<simulation::Scheduler::Timer> timer;
        uint64_t dueNs = QemuModule::kNoWakeup;   // o prazo pedido
        uint64_t armedNs = QemuModule::kNoWakeup; // onde ele está na fila
        bool hard = false;                        // LockstepSync::Hard: entra no guest deste MCU
        void forget() { dueNs = armedNs = QemuModule::kNoWakeup; }
    };
    /** O próximo despertar rígido deste MCU (UINT64_MAX: nenhum). O de outro MCU nunca é horizonte deste: um despertar
     * rígido entrega algo ao guest dono dele, e o que chega a este pelo circuito é borda (horizonte de entrada) ou
     * interrupção armada (então todo evento é horizonte). */
    uint64_t ownNextHardEventNs() const;
    void createWakeups();
    void arm(Wakeup& wakeup, uint64_t dueNs, uint64_t atNs, simulation::LockstepSync sync, bool schedulerLockHeld,
             std::vector<DeferredSchedulerCall>* deferred);
    /** No callback do temporizador: o prazo venceu mesmo (não foi cancelado nem trocado por outro adiante). */
    bool take(Wakeup& wakeup);
    void startPolling(std::vector<DeferredSchedulerCall>* deferred = nullptr);
    void stopPolling();
    void scheduleNextPoll(std::vector<DeferredSchedulerCall>* deferred = nullptr,
                          bool schedulerLockHeld = false);
    // schedulerLockHeld: true when the caller already holds Scheduler::m_mutex (stamp(), called
    // from within Scheduler::runUntil()'s settle loop -- see scheduleModuleWakeup()'s identical
    // parameter and stamp()'s own scheduleWakeupsForAllModules(..., true) call for the
    // established precedent). scheduleAt()/scheduleEvent() take that same plain std::mutex
    // themselves; calling them while it's already held is a real self-deadlock (observed live as
    // std::system_error "resource deadlock would occur"), not just a style preference -- must
    // route through Scheduler::scheduleEventUnlocked() instead in that case.
    void schedulePollAt(uint64_t timeNs, std::vector<DeferredSchedulerCall>* deferred = nullptr,
                        bool schedulerLockHeld = false);
    void onPollEvent();
    /** Um poll na arena + no máximo uma ação: sem evento (`NoEvent`), evento futuro reagendado via
     * `schedulePollAt` (`DeferredFuture`) ou evento pronto despachado agora (`DispatchedReady`).
     * Chamar só com `m_callbackState->mutex` já travado pelo chamador (mesma convenção de
     * `settleUntilStableLocked`/`scheduleEventUnlocked` do Scheduler) -- nunca abre/fecha a arena
     * nem checa `isOpen()`, isso é responsabilidade de quem chama. `deferred` -- ver doc-comment de
     * `DeferredSchedulerCall` acima. */
    PollStep pollStepLocked(std::vector<DeferredSchedulerCall>* deferred = nullptr);
    bool processI2cBurstLocked();
    /** PERF-12: inicia (se ainda não houver uma) a thread dedicada de poll para este MCU -- só
     * quando `m_scheduler.isRunning()` (worker de verdade rodando em background; ver `onPollEvent`)
     * -- idempotente via `CallbackState::pollThreadRunning` (compare-and-swap), seguro chamar toda
     * vez que `onPollEvent()` não tem evento imediato pronto. */
    void startBackgroundPollThreadIfNeeded();
    /** Corpo da thread dedicada -- `static` de propósito: nunca guarda `this`/`McuComponent*` fora
     * do escopo de `state->mutex`, só `state` (mantém `CallbackState` vivo sozinho). Poll roda com
     * o lock tomado (serializa contra `stamp()`/`pollAndDispatchPendingEvents()` na thread do
     * Scheduler, mesma arena -- fila de escritas/heartbeat desde o PERF-13, ver qemu_arena_abi.h);
     * o lock é solto entre iterações (ver `std::this_thread::
     * yield()` abaixo) -- diferente de `onPollEvent()` de hoje, que segurava o mutex pelo busy-wait
     * inteiro (achado PERF-09 da revisão arquitetural: resolvido de graça por este redesenho, já
     * que a espera nunca mais acontece com o lock tomado). Toda chamada ao Scheduler é coletada via
     * `DeferredSchedulerCall` e só disparada DEPOIS de soltar `state->mutex` (ver doc-comment
     * acima -- evita a inversão de ordem de lock contra `stamp()`). Termina sozinha (sem `join()`
     * -- nunca bloqueia quem chama `stopPolling()`/o destrutor, mesmo se isso acontecer de dentro
     * de um callback que já segura `state->mutex` recursivamente, ver `onEvent()`) assim que
     * `m_polling` vira false, a arena fecha, ou o dono é destruído.
     */
    static void runBackgroundPollLoop(std::shared_ptr<CallbackState> state);
    void bindPollDoorbellLocked(const std::string& arenaName);
    static void waitForPollWork(const std::shared_ptr<CallbackState>& state);
    /** Acorda a thread de poll (campainha) sem esperar o QEMU tocá-la: usado quando termina o settle
     * que a fila da arena LEGACY esperava (ver onSettleFinished()). */
    void wakePollWorkerLocked();
    void scheduleModuleWakeup(size_t moduleIndex, uint64_t delayNs, uint64_t nowNs, bool schedulerLockHeld,
                               std::vector<DeferredSchedulerCall>* deferred);
    void scheduleModuleHardWakeup(size_t moduleIndex, uint64_t dueNs, uint64_t nowNs, bool schedulerLockHeld,
                                  std::vector<DeferredSchedulerCall>* deferred);
    void runModuleWakeupLocked(size_t moduleIndex, std::vector<DeferredSchedulerCall>& schedulerCalls);
    void scheduleWakeupsForAllModules(uint64_t nowNs, bool schedulerLockHeld,
                                       std::vector<DeferredSchedulerCall>* deferred = nullptr);
    /** Corpo de `loadFirmware()` -- espera `m_callbackState->mutex` JÁ travado pelo chamador (uma
     * vez só, não reentrante) e nunca dispara `deferred` sozinha, só anexa -- quem travou primeiro
     * é quem dispara, depois de soltar a PRÓPRIA trava (ver `loadFirmware()` e as bordas de
     * `onEvent()`, que chamam isto direto em vez do `loadFirmware()` público porque já seguram o
     * lock reentrante e precisam dispará-la só quando ELAS soltarem, não quando esta função
     * retornar -- senão o disparo ainda aconteceria com `m_callbackState->mutex` travado pela
     * chamadora externa, mesma inversão de ordem que motivou `DeferredSchedulerCall`). */
    void loadFirmwareLocked(const std::filesystem::path& firmwarePath, const std::string& arenaName,
                             const std::string& qemuBinaryOverride, McuDebugOptions debug,
                             std::vector<DeferredSchedulerCall>& deferred,
                             RuntimeLaunchIdentity identity = {});
    // schedulerLockHeld: see schedulePollAt()'s doc-comment. true only for stamp()'s own direct
    // call (Scheduler::m_mutex held throughout runUntil()'s settle loop); pollStepLocked()'s
    // callers (onPollEvent() contexts) always run with it released, so they pass false.
    PollStep pollAndDispatchPendingEvents(uint64_t nowNs,
                                           std::vector<DeferredSchedulerCall>* deferred = nullptr,
                                           bool schedulerLockHeld = false);
    bool dispatchArenaEvent(const qemu::QemuArenaEvent& event, uint64_t eventTimeNs);
    /** Transporte LEGACY: o instante do evento que vai ser despachado agora (`eventNs <= nowNs`). No
     * primeiro despacho depois de carregar o firmware, se o Core andou à frente enquanto o QEMU
     * subia, desloca m_qemuTimeOriginNs para esse evento cair em `nowNs` -- ver a definição. */
    uint64_t anchorLegacyEventTimeLocked(uint64_t eventNs, uint64_t nowNs);
    // VNEXT_B: copia GPIO_IN/GPIO_IN1 do módulo para o snapshot que o QEMU lê em digitalRead()
    // (só quando mudou). Chamado com m_callbackState->mutex travado.
    void publishVnextBGpioInputsLocked();
    // VNEXT_B, BATCH I2C que o fast path não atende: executa a transação eletricamente no motor do
    // adaptador (bordas reais em SCL/SDA, ACK amostrado do barramento) e responde ao QEMU quando
    // ela termina. Uma por vez; as demais esperam na fila. Chamados com m_callbackState->mutex.
    void startOrQueueVnextBElectricalI2cLocked(uint32_t lane, uint64_t requestSeq, std::vector<uint8_t> op,
                                               uint64_t nowNs);
    void startVnextBElectricalI2cLocked(uint32_t bus, uint64_t nowNs);
    void completeVnextBElectricalI2cIfDoneLocked(uint32_t bus);
    /** O fim de uma operação pedida com LASEC_AT_I2C_EVENT: o evento de registrador LSDN_I2C_CORE_REPLY. */
    void replyToI2cByEventLocked(uint32_t bus, uint64_t value);
    /** O despacho de um LASEC_AT_KIND_BATCH. Devolve true se a saída elétrica mudou. `early`: antes de o relógio chegar
     * a ele (earlyI2cStepLocked), com `nowNs` o instante do próprio passo; nada no circuito muda. */
    bool dispatchI2cOperationLocked(uint32_t lane, const lasec_at_event& event, uint64_t nowNs, bool early = false);
    /** Um passo de I2C cujo barramento o Core responde antes de o relógio chegar a ele (LASEC_AT_I2C_EARLY): todo alvo
     * responde só pelo que recebeu antes, e nada do barramento passa pelo circuito. */
    bool earlyI2cStepLocked(const lasec_at_event& event) const;
    /** Relê o estado elétrico de todos os pinos depois de mexer num módulo. Devolve true quando um pino
     * ligado ao circuito mudou desde a última leitura; a tensão de um pino isolado que mudou já volta ao
     * módulo aqui (ver a definição). */
    bool refreshPinStatesLocked();
    /** O nó do pino não tem mais nada (setPinConnected): a tensão dele não depende do circuito. */
    bool pinIsolatedLocked(size_t pin) const;
    double isolatedPinVoltsLocked(size_t pin) const;
    void scheduleIsolatedRefresh(uint64_t nowNs, bool schedulerLockHeld, std::vector<DeferredSchedulerCall>* deferred);
    void stampResetPin(MnaMatrixView& matrix, const Pin& pin);
    void resetModulesAndWakeups();
    /** Reset do digital do chip (o QEMU escreve kQemuSocPeriphResetAddress): vai ao modulo do adaptador nesse
     * endereco, que separa digital de RTC, e invalida os despertares agendados. */
    void socDigitalResetLocked(uint64_t address, uint64_t value, uint64_t nowNs);
    QemuModule* findModule(uint64_t address) const;
    /** Drena TODO o buffer de monitor (até esvaziar ou `kUsartMonitorDrainGuard` iterações, o que
     * vier primeiro -- nunca deveria bater no guard em uso normal, é só proteção contra um adaptador
     * malcomportado que nunca devolve buffer vazio) do módulo dono de `regionStart`, devolvendo hex
     * lowercase (2 chars por byte, `""` se vazio ou módulo não encontrado). `tx=true` = lado saída.
     * Também devolve `""`, sem consumir nada, se a USART estiver atualizando o buffer neste instante. */
    std::string drainUsartMonitorHex(uint64_t regionStart, bool tx) const;
    /** Decodifica `hex` (lowercase/uppercase, 2 chars por byte) e injeta no RX do módulo dono de
     * `regionStart` via `QemuModule::injectRxBytes` -- ver doc-comment lá (bypassa temporização
     * elétrica de propósito). Hex malformado (tamanho ímpar/caractere inválido) é ignorado
     * silenciosamente a partir do ponto do erro, mesmo espírito tolerante de `uart_enqueue_hex` em
     * `devices/simulide-peripherals/src/lib.c`. */
    void injectUsartRxHex(uint64_t regionStart, const std::string& hex);
    /** VNEXT_B: passa ao QEMU (C2A) o que os módulos têm para o guest (bytes recebidos, eventos de
     * periféricos), enquanto couber no anel; false se sobrou algo. Com `m_callbackState->mutex` tomado. */
    bool deliverGuestEventsLocked();
    /** O módulo `index` do tipo `kind`, ou nullptr. */
    QemuModule* moduleOf(ModuleKind kind, uint32_t index) const;

    // Mesmas impedâncias REAIS de `IoPin` no SimulIDE real (`.codex-simulide-src/src/gui/
    // circuitwidget/iopin.cpp` -- `m_outputImp`/`m_inputImp`, usadas por `Esp32Pin`/todo pino de
    // MCU real): 40Ω de saída ativa (`kDriveConductance=1/40`) e 1e7Ω flutuando
    // (`kFloatingConductance=1e-7`, = `high_imp` de `e-element.h`). Substituídos aqui em
    // 2026-07-17 -- os valores anteriores (1e6/1e-6, spread 1e12) eram um número SEM
    // correspondência física nenhuma, inventado só pra manter `rcond()` acima do piso de rejeição
    // do solver com ~40 pinos flutuando ao mesmo tempo (comentário antigo em stamp()); achado real:
    // esse spread inflado deixava o `CircuitGroup` do MCU perigosamente perto do piso de
    // singularidade sempre que compartilhava grupo com um componente não-linear (`DiodeLegArray`
    // do LED, ver `.spec`) em convergência -- quando cruzava o piso, `MnaSolver::solve()` zerava
    // TODAS as tensões do grupo (inclusive RST/EN), disparando um reset fantasma sincronizado com
    // cada toggle do blink do usuário. O spread real do SimulIDE (40/1e7 ≈ 2.5e5, MUITO menor que
    // 1e12) já é fisicamente plausível e não precisa desse "colchão" artificial.
    static constexpr double kDriveConductance = 1.0 / 40.0;
    static constexpr double kFloatingConductance = 1.0 / 1e7;
    // Pull-up/pull-down FRACO real (100kΩ) -- idêntico a `Esp32Pin::m_pullAdmit`/`setPullup(1e5)`
    // do SimulIDE real (`C:\SourceCode\simulide_2\src\microsim\cores\qemu\esp32\esp32pin.cpp`),
    // NÃO o `kFloatingConductance` genérico de "sem pull nenhum" acima. Usado tanto pelo pull-up
    // dedicado do pino RST/EN (`stampResetPin()`, caso elétrico próprio do SimulIDE) quanto pelo
    // pull-up/pull-down INTERNO de um GPIO comum quando o firmware habilita via registrador (ex:
    // IO_MUX FUN_PU/FUN_PD do ESP32, ver `QemuModule::pullState()`) -- mesmo valor físico nos dois
    // casos, sem motivo pra inventar dois números diferentes pro mesmo resistor de 100kΩ.
    static constexpr double kWeakPullConductance = 1e-5;
    static constexpr double kDriveHighVolts = 3.3; // lógica ESP32 é 3.3V, não 5V

    std::unique_ptr<IMcuAdapter> m_adapter;
    simulation::Scheduler& m_scheduler;
    std::vector<Pin> m_pins;
    std::vector<std::unique_ptr<QemuModule>> m_modules;
    std::vector<QemuModule*> m_moduleByPin;
    // Pinos de cada módulo dono, na ordem do pinMap: refreshPinStatesLocked() lê o estado de todos com
    // uma chamada por módulo (QemuModule::pinStates), e as tensões de entrada voltam do mesmo jeito
    // (setInputVoltagesAt, feedPinVoltagesLocked).
    struct PinBatch {
        QemuModule* module = nullptr;
        std::vector<uint32_t> pinIndices;
        std::vector<uint32_t> bitsOrLines;
        std::vector<uint8_t> freshStates, seenStates; // a leitura de agora e a anterior
        bool hasAnalog = true;                        // algum pino analógico na anterior: o valor dele muda sem mudar o estado
        std::vector<uint32_t> inputBits; // as tensões a entregar ao módulo (feedPinVoltagesLocked)
        std::vector<double> inputVoltages;
    };
    bool feedPinVoltagesLocked(PinBatch& batch);
    struct PinAnalog {
        double volts = 0.0;
        double ohms = 0.0;
    };
    static constexpr uint32_t kNoPinBatch = UINT32_MAX;
    std::vector<PinBatch> m_pinBatches;
    std::vector<uint32_t> m_pinBatchByPin; // kNoPinBatch: sem módulo, ou pino de reset
    std::vector<uint8_t> m_pinStates;      // QemuModule::kPin* de cada pino na última leitura
    std::vector<PinAnalog> m_pinAnalog;    // a fonte de um pino em kPinAnalog
    std::vector<uint8_t> m_pinConnected;   // setPinConnected(): 1 = há algo no nó (vazio = todos)
    bool m_isolatedVoltageStale = false;   // um pino isolado mudou e o nó dele ainda não foi resolvido
    Wakeup m_isolatedRefresh;
    /** O próximo stamp() entrega aos módulos a tensão de todos os pinos, não só o que mudou (applyNodeVoltages). */
    bool m_feedAllPins = true;
    uint64_t m_allPinsFedNs = 0;
    mutable QemuModule* m_lastFoundModule = nullptr;
    std::vector<uint64_t> m_wakeupDelayNs, m_wakeupHardDueNs; // scheduleWakeupsForAllModules()
    std::vector<uint8_t> m_moduleQuiet; // ABI 3.12: o despertar so' move pinos que nao voltam (LockstepSync::Quiet)
    // ABI 3.12: quanto este MCU anda a frente dos outros do grupo (get_peer_lookahead_ns), refeito quando o adaptador muda
    std::optional<uint64_t> m_peerLookaheadEpoch;
    uint64_t m_peerLookaheadNs = 0;
    // A entrega do byte: os receptores de cada pino ligado (setPinUartLink) e quantos quadros este aceitou de outro.
    std::unordered_map<uint32_t, std::vector<std::pair<McuComponent*, uint32_t>>> m_uartLinks;
    std::atomic<uint64_t> m_uartFramesAccepted{0};
    // Os quadros que comecaram a sair desde a ultima vez vao aos receptores, com o mutex deste; os deles, com o de cada um.
    void forwardUartFramesLocked(std::vector<DeferredSchedulerCall>* deferred);
    bool acceptUartFrame(const LsdnUartFrame& frame, std::vector<DeferredSchedulerCall>* deferred);
    std::vector<Wakeup> m_moduleWakeups;
    // Segundo despertar, rígido, de módulos que o publicam (o TWAI): ver scheduleModuleHardWakeup().
    std::vector<Wakeup> m_moduleHardWakeups;
    // Dono real do processo QEMU + arena de memória compartilhada -- ver McuController.hpp. Eram
    // dois membros próprios (QemuArenaBridge/QemuProcessManager) duplicando exatamente o que
    // McuController já fazia; unificado (achado de auditoria arquitetural 2026-07-09, D11) pra ter
    // uma só implementação, testada tanto por McuComponentTest (arena sintética) quanto por
    // McuControllerRealQemuTest (binário QEMU real) contra o MESMO código.
    McuController m_controller;
    std::shared_ptr<CallbackState> m_callbackState;
    uint32_t m_componentIndex = 0;
    std::atomic<uint64_t> m_launchGeneration{0};
    I2cTransferHandler m_i2cTransferHandler;
    SpiWireHandler m_spiWireHandler;
    I2cWireHandler m_i2cWireHandler;
    std::array<uint64_t, LASEC_AT_I2C_BUSES> m_i2cAcceptance{}; // o último publicado
    std::atomic<bool> m_i2cEarly{false}; // algum deles com LASEC_AT_I2C_EARLY; lido pela thread da campainha
    std::array<McuI2cWire, LASEC_AT_I2C_BUSES> m_i2cWires;
    std::deque<LsdnGuestEvent> m_coreGuestEvents; // os do proprio Core (respostas de I2C, o pino de reset) que esperam lugar no anel
    struct SpiWireSource {
        QemuModule* module = nullptr;
        McuSpiWire wire;
    };
    std::vector<SpiWireSource> m_spiWires; // um por módulo SPI
    std::atomic<bool> m_wireActive{false};
    std::vector<std::pair<uint32_t, uint8_t>> m_spiMisoReplies;
    /** Recolhe do adaptador os bytes que `module` acabou de anunciar (nada, se não é um SPI). */
    void collectSpiWireLocked(QemuModule& module);
    void advanceWiresLocked(uint64_t untilNs, WireMoment moment);
    /** Reset do chip: o que ainda não saiu não sai mais. Com `everything` (outro firmware), nada resta. */
    void cutWiresLocked(bool everything = false);
    /** Módulo USART cujo TX sai agora pelo pino (dedicado ou GPIO roteado), ou nullptr. */
    QemuModule* uartTxModuleOfPinLocked(size_t localPinIndex) const;
    /** Receptor UART ligado a pinos deste MCU e os bytes do tap que ele ainda não leu (ver
     * `tryDrainUartTxWireTap`). Com o mutex do callback. */
    struct UartTapReceiver {
        uint32_t component = 0;
        std::vector<size_t> pins;
        std::deque<uint8_t> pending;
    };
    mutable std::vector<UartTapReceiver> m_uartTapReceivers;
    std::atomic<bool> m_polling{false};
    // Identifica a sessão de polling à qual cada callback agendado pertence. Uma simples recarga
    // reutiliza o callback pendente; Scheduler::reset(), por outro lado, descarta a fila inteira e
    // exige invalidar a geração anterior e liberar um novo agendamento.
    uint64_t m_pollGeneration = 0;
    uint64_t m_pollSchedulerResetGeneration = 0;
    Wakeup m_pollWakeup;
    uint64_t m_wakeupVersion = 0; // ver Scheduler::setTimer
    bool m_syntheticArenaForTesting = false;
    // Transporte LEGACY: o primeiro evento deste firmware já foi despachado e a origem do tempo do
    // QEMU já está presa à linha do tempo do Core (anchorLegacyEventTimeLocked). Com o mutex do callback.
    bool m_legacyOriginAnchored = false;
    // Achado 2026-07-23 (sincronização de ritmo): lido cross-thread por pacingPositionNs(), sem
    // segurar m_callbackState->mutex -- precisa ser atomic pela mesma razão de m_latestVirtualTimePs
    // logo abaixo.
    std::atomic<uint64_t> m_qemuTimeOriginNs{0};
    // Timestamp absoluto, na timeline do Scheduler, da cabeça FUTURA já observada na arena.
    // Não significa "evento aplicado" e por isso é separado de m_latestVirtualTimePs; serve
    // somente para o teto de pacing alcançar o próprio callback que consumirá essa cabeça.
    std::atomic<uint64_t> m_nextPendingEventNs{0};
    // Ver comentário de `latestVirtualTimeNs()` acima -- atualizado em pollStepLocked() a cada
    // evento processado, lido de uma thread diferente via `latestVirtualTimeNs()`.
    std::atomic<uint64_t> m_latestVirtualTimePs{0};
    // PLAN_MTTCG_VNEXT_B_CAUSALITY.md section 10.5: VNEXT_B's equivalent of
    // m_latestVirtualTimePs, kept as a SEPARATE nanosecond-typed field rather than writing
    // nanoseconds into a field named/interpreted as picoseconds. Already an absolute
    // Scheduler-timeline value (m_qemuTimeOriginNs + the dispatched event's timestamp_ns), so
    // pacingPositionNs() reads it back directly, with no further conversion.
    std::atomic<uint64_t> m_latestVnextBVirtualTimeNs{0};
    // R3c heartbeat watermark (PLAN_MTTCG_VNEXT_B_CAUSALITY.md). Raw (session-relative)
    // QEMU_CLOCK_VIRTUAL value read from lasec_at_control_page::artifact_virtual_time_ns,
    // updated forward-only (never regresses). Feeds ONLY pacingPositionNs()'s safe-frontier
    // floor -- deliberately never touched by latestVirtualTimeNs(), the VnextBArbiter, or any
    // electrical dispatch. See pollAndDispatchPendingEvents()'s VNEXT_B branch for the update
    // site and pacingPositionNs() for the read site.
    std::atomic<uint64_t> m_vnextBHeartbeatWatermarkNs{0};
    // Lockstep: artifact_sync_seq lida ANTES das filas no último poll -- tudo que o QEMU publicou
    // antes dela já foi despachado ou está agendado no Scheduler (ver publishLockstepTime()).
    std::atomic<uint64_t> m_lockstepObservedSyncSeq{0};
    // Lockstep: instante seguro lido pela thread da campainha (VnextBAttachment::lockstepSafeTimeNs)
    // -- deixa o Core avançar no mesmo ciclo em que o pedido chega, sem esperar um poll observá-lo.
    std::atomic<uint64_t> m_lockstepPrefetchNs{0};
    uint64_t lockstepProvenNs() const;
    // VnextBAttachment::activity() lida antes da última passada pelas filas.
    uint64_t m_artifactActivity = UINT64_MAX;
    uint32_t m_artifactState = 0;
    bool m_artifactEager = true; // a worker vai dormir: qualquer novidade serve
    /** Vale uma volta da worker agora. Enquanto o guest não espera por nada, o Core o segue em pedaços de
     * LASECSIMUL_LOCKSTEP_BATCH_NS: andar a cada instante que ele prova custava uma volta inteira por poucos microssegundos. */
    bool artifactWorthServicing(const qemu::VnextBAttachment::Activity& activity) const;
    uint64_t m_lockstepPublishedSeq = 0;
    uint64_t m_lockstepPublishedTimeNs = UINT64_MAX;
    uint64_t m_lockstepPublishedHorizonNs = UINT64_MAX;
    std::atomic<uint64_t> m_lockstepIssuedUntilNs{0};
    uint64_t m_lockstepPublishedInputHorizonNs = UINT64_MAX;
    uint64_t m_lockstepPublishedAnalogHorizonNs = UINT64_MAX;
    // As tensões dos pinos entre dois eventos: a maior mudança do passo em curso e até quando as entregues valem.
    std::vector<double> m_inputVolts;
    double m_stepVoltageChange = 0.0;
    uint64_t m_analogHoldsUntilNs = UINT64_MAX;
    // Última syncSeq ecoada com o Core já no instante que o QEMU provou: a espera dela foi atendida
    // e acordada, as publicações seguintes da mesma sequência não precisam da campainha.
    uint64_t m_lockstepSatisfiedSeq = UINT64_MAX;
    uint64_t m_lockstepSignaledHorizonNs = 0; // o horizonte da última campainha (LQEMU P2)
    // O último core_report_ns pedido ao QEMU (timeline do artefato; 0 = nenhum).
    uint64_t m_lockstepReportAskedNs = 0;
    // Último snapshot publicado (ver publishVnextBGpioInputsLocked()): GPIO_IN, GPIO_IN1, as tensões
    // dos 18 pads de ADC, os 8 contadores do PCNT e os 6 TIMERn_STATUS do MCPWM.
    std::array<uint64_t, LSDN_GUEST_SNAPSHOT_WORDS> m_vnextBPublishedGpioIn{};
    uint32_t m_guestInputFlags = 0;          // LSDN_GUEST_* da última leitura
    bool m_guestInputsFresh = false;         // nada mudou desde que as entradas foram publicadas
    std::optional<uint64_t> m_pinStatesEpoch; // IMcuAdapter::stateEpoch() da ultima leitura dos pinos
    std::optional<uint64_t> m_wakeupsEpoch;   // e da ultima vez que os despertares foram armados,
    uint64_t m_wakeupsNowNs = 0;              // neste instante
    bool m_guestInputsMissingReported = false;
    bool m_vnextBGpioInPublished = false;
    // As palavras dos pads (LsdnGuestInterface) como foram entregues ao QEMU em evento C2A (interrupção na borda).
    std::array<uint64_t, LSDN_GUEST_WORDS> m_vnextBNotifiedGpioIn{};
    std::array<bool, LSDN_GUEST_WORDS> m_vnextBNotifiedGpioInValid{};
    LsdnGuestInterface m_guestInterface{};
    // true entre despachar uma mudança elétrica (VNEXT_B ou arena LEGACY) e o próximo stamp()
    // estampá-la: enquanto isso nenhum outro evento é despachado, senão duas mudanças caem no mesmo
    // solve e o pulso some.
    bool m_changeAwaitingStamp = false;
    // LEGACY: a mudança já foi estampada, mas o settle em que entrou ainda não terminou. Cada estado
    // intermediário de um lote atrasado vira um instante assentado (como o passo de 1 ns do VNEXT_B):
    // a próxima mudança só sai depois de onSettleFinished() ou de um poll fora de settle.
    std::atomic<bool> m_changeAwaitingSettle{false};
    // Transações I2C elétricas do VNEXT_B, uma em curso por barramento: `op` é o envelope BATCH original (bus, flags, tx...).
    struct VnextBElectricalI2c {
        uint32_t lane = 0;
        uint64_t requestSeq = 0;
        std::vector<uint8_t> op;
        bool start = false;
        bool replyByEvent = false;
        bool posted = false;
        uint32_t tag = 0;
        uint32_t results = 0; // quantos o motor dá no fim, com resposta por evento
    };
    struct VnextBI2cBus {
        std::optional<VnextBElectricalI2c> current;
        std::deque<VnextBElectricalI2c> queued;
    };
    std::array<VnextBI2cBus, LASEC_AT_I2C_BUSES> m_vnextBI2c; // pelo índice do módulo
    std::atomic<uint64_t> m_vnextI2cCompletionCount{0};
    std::atomic<uint64_t> m_vnextI2cSubmissionCount{0};
    uint64_t m_stampCount = 0;
    uint64_t m_loadFirmwareCallCount = 0;
    // ModuleKind::Reset (ex: EN do ESP32) -- nunca tem QemuModule, McuComponent trata direto.
    // Só reflete o ÚLTIMO nível confirmado via `onEvent(kPinChangeEventTag)` (tensão já
    // convergida) -- nunca escrito a partir de uma leitura crua de `stamp()` (ver comentário de
    // `onEvent()` no .hpp). Default false: nenhuma borda ainda observada pelo framework: mesma
    // convenção de `eNode::m_volt=0` no SimulIDE real (`e-node.cpp`) -- o nó começa "baixo" do
    // ponto de vista do detector de borda até o solver resolver a tensão real pela 1ª vez, quando
    // então uma borda de SUBIDA genuína dispara (RST sem fio nenhum se estabiliza em ~3.3V, ver
    // `stampResetPin()`), tratada como "liberado do reset", nunca como reset em si.
    bool m_resetPinHigh = false;
    std::filesystem::path m_lastFirmwarePath;
    std::string m_lastArenaName;
    std::string m_lastQemuBinaryOverride;
    McuDebugOptions m_lastDebugOptions;
    uint16_t m_gdbPort = 0;
};

} // namespace lasecsimul::mcu
