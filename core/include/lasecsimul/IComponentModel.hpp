#pragma once

#include <cstdint>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "Types.hpp"
#include "Transient.hpp"
#include "Signal.hpp"

namespace lasecsimul {

/** Condutância de fuga que `SimulationSession::settleStep()` aplica a todo pino listado por
 * `IComponentModel::leakagePinIndices()`, logo depois de `stamp()` -- fisicamente insignificante
 * (corrente na casa de picoampère mesmo em tensão alta), só evita que `Netlist::rebuildTopology`'s
 * regra "mesmo componente => mesmo grupo topológico" deixe o grupo inteiro singular quando um pino
 * "decorativo"/opcionalmente flutuante do componente não tem NENHUMA equação própria. Centralizado
 * aqui (achado de auditoria arquitetural 2026-07-09, D9/LeakageGuard) -- antes cada componente
 * (OpAmp/AnalogMux/ResistorArray/DiodeLegArray) repetia a mesma constante e o mesmo
 * `matrix.addConductanceToGround(pin, 1e-9)` manual dentro do próprio `stamp()`. */
inline constexpr double kLeakageGuardConductance = 1e-9;

/**
 * Descritor de UMA propriedade editável em runtime — padrão equivalente ao `ComProperty`/`StrProp<T>`
 * do SimulIDE-dev (`gui/properties/`), adaptado pra `std::function` em vez de ponteiro-pra-membro
 * porque já é o estilo usado no resto do projeto (`ComponentRegistry::Factory`,
 * `Scheduler::SettleStepFn`) — custo de chamada é irrelevante aqui (edição via UI, não caminho
 * crítico do solver), então a escolha é por consistência, não desempenho.
 *
 * Sem isto, o painel de propriedades não tinha como editar um componente já existente de forma
 * genérica — `ComponentParams` só cobria propriedade NA CRIAÇÃO. Ver .spec/archive/legacy-v2/lasecsimul.spec, seção 6.1.
 */
struct PropertyDescriptor {
    std::string name;
    std::string unit; // pode ser vazio
    std::function<PropertyValue()> get;
    std::function<void(const PropertyValue&)> set;
    PropertySchema schema;
};

/** Visao da matriz MNA usada por componentes nativos (built-in ou NativeDeviceProxy). */
class MnaMatrixView {
public:
    virtual ~MnaMatrixView() = default;
    virtual void addConductance(const Pin& a, const Pin& b, double siemens) = 0;

    /** Fonte de corrente ideal de a para b. Convenção MNA: corrente positiva sai de a e entra em b,
     * logo subtrai do RHS de a e soma no RHS de b. */
    virtual void addCurrent(const Pin& a, const Pin& b, double amperes) = 0;

    /** Fonte de tensão ideal a-b. Usa a variável extra (corrente do ramo) que este componente
     * reservou via `extraVariableCount()` — ver .spec/archive/legacy-v2/lasecsimul.spec, seção 7.3. */
    virtual void addVoltageSource(const Pin& a, const Pin& b, double volts) = 0;

    /** Pino fixado à referência (terra) com admitância alta — convenção deliberadamente simples
     * (não elimina linha/coluna como MNA "de livro"); ver .spec, seção 7.3, sobre a troca feita.
     * Só built-ins (ex: Ground) chamam isto — não exposto na ABI C de plugins (device_abi.h). */
    virtual void addConductanceToGround(const Pin& pin, double siemens) = 0;

    /** Fonte de corrente ideal referenciada à terra global — `amperes` positivo entra no pino.
     * Combinada com `addConductanceToGround` de admitância grande, fixa `pin` em
     * `amperes / siemens` Volts sem precisar de um segundo pino (ex: Rail/FixedVolt/Clock, que só
     * têm 1 terminal no SimulIDE — o "retorno" é implícito, resolvido pela referência de terra que
     * já existir em algum outro lugar do circuito). Ver .spec/archive/legacy-v2/lasecsimul.spec, seção 7.3. */
    virtual void addCurrentToGround(const Pin& pin, double amperes) = 0;

    virtual double getNodeVoltage(const Pin& pin) const = 0;

    /** Valor (na ÚLTIMA `solve()`) da variável extra de corrente de ramo que este componente
     * reservou via `extraVariableCount() > 0` (ex: fonte de tensão ideal) — leitura grátis, já é
     * uma incógnita resolvida, não um cálculo novo. Lança se o componente não reservou nenhuma
     * variável extra. Ver plano de leitura de corrente em `.spec/archive/legacy-v2/lasecsimul.spec`, seção 7.3. */
    virtual double getBranchCurrent() const = 0;

    /** Fonte de tensão controlada por tensão, referida à terra:
     *   V(out) = gain * (V(ctrlPlus) - V(ctrlMinus)) + offsetVolts + seriesOhms * I,
     * com I a corrente de ramo (a variável extra reservada por `extraVariableCount()`, como em
     * `addVoltageSource`), positiva saindo de `out` para dentro da fonte. Com `gain` 0 é uma fonte
     * fixa de `offsetVolts`. Estampada na matriz (não iterada fora dela), resolve qualquer
     * realimentação linear numa única solução -- usada pelo amp-op. Views que não montam a matriz
     * completa (mocks de teste) não precisam implementar. */
    virtual void addControlledVoltageSource(const Pin& out, const Pin& ctrlPlus, const Pin& ctrlMinus,
                                            double gain, double offsetVolts, double seriesOhms) {
        (void)out; (void)ctrlPlus; (void)ctrlMinus; (void)gain; (void)offsetVolts; (void)seriesOhms;
    }
};

/**
 * Implementada por todo componente eletrico: built-in (compilado no Core) ou NativeDeviceProxy
 * (plugin DLL/SO). O MnaSolver nunca diferencia os dois caminhos — mesmo custo de chamada.
 * Ver .spec/archive/legacy-v2/lasecsimul.spec, secao 6.
 */
class IComponentModel {
public:
    virtual ~IComponentModel() = default;

    virtual const char* typeId() const = 0;
    virtual std::span<Pin> pins() = 0;

    /** Um endpoint visual pode representar mais de um pino elétrico (barramento). A ordem do
     * vetor é a ordem canônica dos bits, do menos significativo para o mais significativo.
     * Componentes escalares mantêm o default vazio. */
    virtual std::optional<std::vector<std::string>> busEndpointPinIds(std::string_view) const {
        return std::nullopt;
    }
    /** Notificação de reconstrução topológica; permite que instrumentos tratem um terminal
     * opcional desconectado sem inferir conectividade a partir de tensão. */
    virtual void onPinConnectionChanged(size_t, bool) {}

    /** Nome de túnel usado como entrada virtual somente quando este pino não possui fio físico.
     * É o equivalente geral de PlotBase/DataChannel do SimulIDE: instrumentos podem observar uma
     * rede nomeada sem criar um segundo componente Tunnel visual. O Netlist mantém a precedência
     * do fio físico e só ativa o fallback quando existe um Tunnel real com o mesmo nome. */
    virtual std::optional<std::string> fallbackTunnelNameForPin(std::string_view) const {
        return std::nullopt;
    }

    /** Aquisição declarativa executada pela sessão somente após o passo convergir. */
    virtual std::vector<SignalSubscription> signalSubscriptions() const { return {}; }
    /** Generic Signal Graph endpoints.  Components with dynamic signal
     * variables derive this list from their authoring model; it is never a
     * second, independently-authored pin list. */
    virtual std::vector<SignalPortDescriptor> signalPorts() const { return {}; }
    /** Consulta barata antes de resolver nós/barramentos. Evita trabalho no hot path quando o
     * intervalo próprio do instrumento ainda não venceu. */
    virtual bool wantsResolvedSignalSample(uint64_t) const { return false; }
    virtual void onResolvedSignalSample(uint64_t, std::span<const ResolvedSignal>) {}

    /** Quantas incógnitas extras (correntes de ramo) este componente precisa no CircuitGroup —
     * 0 para tudo que não seja fonte de tensão ideal/dependente. Resolvido uma vez por rebuild de
     * topologia, nunca durante stamp() — ver .spec/archive/legacy-v2/lasecsimul.spec, seção 7.3. */
    virtual uint32_t extraVariableCount() const { return 0; }

    /** true: cada pino estampa só no próprio nó contra a terra (addConductanceToGround, addCurrentToGround,
     * getNodeVoltage), nunca entre dois pinos nem com variável extra -- então os nós dos pinos não precisam estar no
     * mesmo sistema linear (Netlist, passada 2). Um MCU de 64 pinos juntava todas as redes da placa numa matriz só, e
     * cada borda de qualquer pino resolvia a placa inteira (~25 µs). Fixo durante a vida do componente: a topologia o
     * lê a cada reconstrução. Violar o contrato (addConductance entre pinos de redes diferentes) lança. */
    virtual bool pinsElectricallyIndependent() const { return false; }

    /** true só no terra (other.ground): o nó dele é a referência das tensões e sai da matriz (0 V exato, como no MNA
     * de livro). Antes o terra era uma incógnita a mais presa por 1e9 S, e todo resistor, LED ou capacitor ligado a ele
     * juntava o seu ramo num sistema só com todos os outros: a borda de um pino que acende um LED resolvia todos os
     * ramos da placa que vão ao terra. Um stamp nesse nó é descartado; a leitura dele dá 0. */
    virtual bool isGroundReference() const { return false; }

    /** Só chamado quando o componente está "dirty" (topologia/propriedade mudou) — nunca a cada passo.
     * Para não-linear (isNonlinear()==true), stamp() lineariza em torno do ponto de operação atual
     * — lê via matrix.getNodeVoltage() o resultado da ÚLTIMA solve(), igual a qualquer outro
     * componente. É isso que torna a iteração de Newton-Raphson um fixed-point natural: cada
     * round de stamp+solve refina a linearização, sem mecanismo especial de "passar a estimativa". */
    virtual void stamp(MnaMatrixView& matrix) = 0;

    /** true para diodo/transistor/qualquer elemento cuja stamp() dependa do ponto de operação
     * (não pode ser resolvido num stamp+solve só). Default false — só quem precisa declara.
     * Contrato fixado agora; nenhum componente não-linear real existe ainda (sem diodo/transistor
     * implementado) — ver .spec/archive/legacy-v2/lasecsimul.spec, seção 7.4. */
    virtual bool isNonlinear() const { return false; }

    /** Só chamado (pelo settle-loop) para componentes com isNonlinear()==true, depois de cada
     * solve() em que participaram. Devolve true quando o ponto de operação não mudou o bastante
     * pra precisar de outra iteração — default true (componente linear "já convergiu" trivialmente,
     * nunca é nem consultado de fato). Critério de convergência real (tolerância de tensão, etc) é
     * decisão de cada componente não-linear concreto, não do Scheduler. */
    virtual bool hasConverged() const { return true; }

    /** Hot path por passo — só chamado para componentes registrados como dinâmicos (ver
     * SimulationSession::m_dynamicComponentIndices). Recebe o delta acumulado (ns) desde a última
     * chamada, não o instante absoluto -- mesma convenção usada pelos plugins nativos reais
     * (simulide-complex/src/lib.c: `oled_scroll_elapsed_ns += dt_ns`). */
    virtual void postStep(uint64_t deltaNs) = 0;

    /** true só para componentes cujo postStep() faz algo de verdade -- controla a inclusão em
     * `SimulationSession::m_dynamicComponentIndices`, despachado a uma cadência limitada (não a
     * cada passo MNA aceito, ver `advanceDynamicComponentsUnlocked`). Default false: os builtins
     * C++ avançam estado via commitTransientStep(), não postStep() (todo `postStep` deles é vazio
     * hoje -- ver comentário em Diode.hpp). Só `NativeDeviceProxy` sobrescreve, porque só os
     * plugins nativos (ex.: rolagem/servo em simulide-complex) usam esse caminho de verdade. */
    virtual bool isDynamic() const { return false; }

    /** Contrato transiente em duas fases. begin nunca confirma historico; commit so ocorre depois
     * de o passo MNA convergir. rollback descarta o candidato quando o passo for rejeitado. */
    virtual bool isReactive() const { return false; }
    virtual void beginTransientStep(const TransientStepContext&) {}
    virtual void commitTransientStep() {}
    virtual void rollbackTransientStep() {}
    virtual double transientErrorRatio(double, double) const { return 0.0; }

    virtual void onEvent(const ComponentEvent&) {}

    /** Fast path opcional. `false` preserva o caminho elétrico bit-a-bit para qualquer componente
     * que não declare explicitamente paridade funcional por transação. */
    virtual bool supportsI2cTransfer() const { return false; }
    virtual std::optional<uint32_t> i2cPinIndex(bool) const { return std::nullopt; }
    virtual I2cTransferResult transferI2c(const I2cTransfer&) { return {}; }
    /** O endereço em que este dispositivo aceita toda escrita na hora, do primeiro ao último byte (ver
     * `i2c_write_address` em device_abi.h); sem ele, o MCU espera a resposta de cada transferência. */
    virtual std::optional<uint8_t> i2cWriteAddress() const { return std::nullopt; }
    /** O que `transferI2c` responde depende só das transferências anteriores e das propriedades (nem de pino,
     * nem de tensão, nem do tempo): o Core pode responder a um passo antes de o relógio chegar a ele (ver
     * `i2c_answers_alone` em device_abi.h). */
    virtual bool i2cAnswersAlone() const { return false; }
    /** Escravo SPI que amostra o dado na borda de subida do clock: índices locais dos pinos de
     * clock e de dado. `clockSpiByte` equivale a 8 bordas de subida com os bits de `byte` (MSB
     * primeiro) -- usado só quando os dois fios não têm mais nada que dependa das bordas. */
    struct SpiInputPins { uint32_t clock = 0; uint32_t data = 0; };
    virtual std::optional<SpiInputPins> spiInputPins() const { return std::nullopt; }
    virtual std::optional<uint32_t> spiOutputPin() const { return std::nullopt; }
    virtual std::vector<uint32_t> spiOutputPins() const {
        const auto miso = spiOutputPin();
        return miso ? std::vector<uint32_t>{*miso} : std::vector<uint32_t>{};
    }
    /** Um byte recebido por exchangeSpiByte pode mudar uma saída deste componente (o circuito precisa assentar). */
    virtual bool spiBytesMoveOutputs() const { return true; }
    virtual uint8_t exchangeSpiByte(uint8_t byte) { clockSpiByte(byte); return 0xFF; }
    /** Bytes seguidos para um escravo que não responde (sem spiOutputPin): o mesmo que exchangeSpiByte de cada um. */
    virtual void writeSpiBytes(std::span<const uint8_t> bytes) { for (const uint8_t byte : bytes) exchangeSpiByte(byte); }
    virtual void clockSpiByte(uint8_t) {}

    virtual size_t getState(uint8_t* out, size_t cap) const = 0;
    /** Snapshot pequeno para telemetria periódica. Por padrão preserva a ABI/comportamento de
     * getState(); instrumentos com histórico sobrescrevem para devolver somente a leitura atual,
     * evitando serializar o ring buffer inteiro em cada frame visual. */
    virtual size_t getTelemetryState(uint8_t* out, size_t cap) const { return getState(out, cap); }
    virtual void setState(const uint8_t* in, size_t len) = 0;

    /** Propriedades editáveis em runtime (painel de propriedades), separado de getState/setState
     * (serialização opaca de TODO o estado interno, não editável campo a campo). Default vazio —
     * só quem tem algo editável depois da criação declara. Não-const de propósito: o `set` de cada
     * descritor precisa poder mutar `this`. Ver .spec/archive/legacy-v2/lasecsimul.spec, seção 6.1. */
    virtual std::vector<PropertyDescriptor> propertyDescriptors() { return {}; }

    /** Default `Ok` -- só `NativeDeviceProxy` (plugins, via watchdog/CrashGuard) reporta outra
     * coisa. Ver .spec/archive/legacy-v2/lasecsimul-native-devices.spec, seção 13. */
    virtual PluginHealthStatus health() const { return PluginHealthStatus::Ok; }

    /** Chamado uma vez por `SimulationSession::addComponent()`, logo depois do `componentIndex`
     * ser decidido -- só quem precisa se auto-agendar no `Scheduler` (ex: `Clock`/`WaveGen`, que
     * recebem a referência do `Scheduler` no construtor mas só sabem o próprio índice depois de
     * criados) sobrescreve isto; default no-op pra todo o resto. */
    virtual void onAssignedIndex(uint32_t) {}

    /** Corrente elétrica no "ramo principal" deste componente, calculada a partir de estado já
     * cacheado durante a ÚLTIMA `stamp()` (sem incógnita nova na matriz, sem solve extra — opção
     * de baixo custo do plano de leitura de corrente). Convenção de sinal: positiva quando a
     * corrente flui do primeiro terminal "principal" pro segundo, mesma ordem usada no `stamp()`
     * de cada componente (ex: p1->p2 num Resistor). `std::nullopt` pra componente sem essa noção
     * (Ground, Tunnel) ou que ainda não implementa isto -- default. */
    virtual std::optional<double> current() const { return std::nullopt; }

    /** Índices locais (dentro de `pins()`) que `SimulationSession::settleStep()` deve garantir uma
     * condutância mínima até a terra (`kLeakageGuardConductance`), aplicada pelo FRAMEWORK logo
     * depois de `stamp()` retornar -- nunca dentro dele. Ver `kLeakageGuardConductance` acima pro
     * raciocínio completo (LeakageGuard, D9 do relatório de auditoria arquitetural 2026-07-09).
     * Default vazio -- só quem tem pino genuinamente opcional/decorativo declara (ex: pinos de
     * alimentação de um opamp, endereço de um mux, pernas independentes de um array). Deliberadamente
     * opt-in (não detecção automática de "diagonal zero"): um pino sem estampa nenhuma que o
     * componente NÃO declarou aqui continua produzindo "sistema singular" de verdade -- não mascara
     * erro de fiação real do usuário em componentes que nunca pediram essa rede de segurança. */
    virtual std::span<const uint32_t> leakagePinIndices() const { return {}; }

    /** Instrumento cuja leitura vem do circuito RESOLVIDO, não do próprio `stamp()` (amperímetro,
     * voltímetro). `settleStep()` só reestampa quem tem pino num nó cuja tensão mudou: a queda num
     * amperímetro de 1 µΩ muda nanovolts quando a corrente do laço muda, então a leitura feita no
     * `stamp()` ficava congelada. Quem devolve `true` aqui recebe `observeSolution()` depois de
     * TODA solução, com uma vista só de leitura (apenas `getNodeVoltage`/`getBranchCurrent`).
     * `observeSolution()` devolve `true` quando algo que o componente estampa depende da leitura
     * (ex.: o pino de saída analógica) e ele precisa ser estampado de novo. */
    virtual bool observesSolution() const { return false; }
    virtual bool observeSolution(const MnaMatrixView&) { return false; }

    /** Instrumento que só olha o pino `localPin` (ou, quem declara `signalSubscriptions()`, o canal de
     * mesmo índice): a estampa não depende do nível, e as bordas de um barramento podem chegar por
     * `onWireLevels()`, reconstruídas, em vez de uma solução do circuito por borda. Um SPI de 4 MHz tem
     * 8 milhões por segundo: com um analisador ligado, o ESP32 rodava a 1% do tempo real. */
    virtual bool samplesWires(uint32_t localPin) const { (void)localPin; return false; }
    /** Os fios de um barramento a partir de `timestampNs` (tempo simulado já aceito, crescente): o clock, o dado e,
     * no I2S, o do quadro (o WS). */
    struct WireLevels { uint64_t timestampNs = 0; bool clock = false, data = false, frame = false; };
    /** Onde o instrumento vê um dos fios: o pino local (bit 0), ou o canal e o bit da assinatura. */
    struct WireTap { uint32_t channel = 0; uint32_t bit = 0; };
    struct WireSignals {
        std::span<const WireLevels> levels;
        std::span<const WireTap> clockTaps, dataTaps;
        double highVolts = 0.0; // o nível baixo é 0 V
        std::span<const WireTap> frameTaps; // vazio fora do I2S
    };
    /** Enquanto chegam, a tensão do nó destes pinos não é a do fio (o circuito não vê as bordas). Com
     * `levels` vazio o barramento parou e o nó volta a valer. */
    virtual void onWireLevels(const WireSignals&) {}
};

/** The ONE naming authority for a generic `SignalPortDescriptor`'s materialized
 * `SignalBlockDefinition::id`, shared by every component type that exposes
 * `signalPorts()` (HART, and any future one) and by whoever compiles the live
 * session topology into a `SignalGraphDefinition` -- so a component never
 * needs to invent or own its own scheme. `componentIndex` makes the id unique
 * per live instance (two components of the same type never collide); `portId`
 * is the component's own stable identity for that port (e.g. a HART
 * variable's `id`) and is never re-derived from a display name. */
inline std::string signalPortBlockId(uint32_t componentIndex, std::string_view portId) {
    return "sig." + std::to_string(componentIndex) + "." + std::string(portId);
}

} // namespace lasecsimul
