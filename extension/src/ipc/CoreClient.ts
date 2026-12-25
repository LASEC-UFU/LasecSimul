import * as net from "net";
import * as os from "os";
import * as path from "path";
import { StringDecoder } from "string_decoder";
import {
  PROTOCOL_VERSION,
  RequestEnvelope,
  ResponseEnvelope,
  NotificationEnvelope,
  HelloResponsePayload,
  IpcError,
  errorCodeFromPayload,
  errorDetailsFromPayload,
} from "./protocol";
import { InteractionKindDto, McuSerialPortDto, PropertySchemaDto, ReadoutFormatDto, TelemetrySample } from "./types";

function toPipePath(name: string): string {
  return process.platform === "win32"
    ? `\\\\.\\pipe\\${name}`
    : path.join(os.tmpdir(), `${name}.sock`);
}

type NotificationHandler = (n: NotificationEnvelope) => void;

export type CheckedMcuCreationProfile = "avr-gpio" | "sam3x-pio-clock" | "stm32f411ce";
export interface CheckedMcuCreationOptions { profile: CheckedMcuCreationProfile; chipDescriptor: string }
export type CheckedMcuInspection =
  | { profile: "avr-gpio"; model: "atmega328p" | "atmega32u4"; pinIds: string[]; serialPorts?: import("../ui/webview/checkedMcu").CheckedMcuSerialPort[] }
  | { profile: "sam3x-pio-clock"; model: "cortex-m3"; pinIds: string[]; serialPorts?: import("../ui/webview/checkedMcu").CheckedMcuSerialPort[] }
  | { profile: "stm32f411ce"; model: "cortex-m4f"; pinIds: string[]; serialPorts?: import("../ui/webview/checkedMcu").CheckedMcuSerialPort[] };
export interface CheckedMcuGroupMember {
  instanceId: string; cpuLibrary: string; chipDescriptor: string; firmwarePath: string;
  firmwareFormat?: "auto" | "elf" | "bin"; rawBase?: number | string;
}

export interface InstrumentHistoryRequest {
  generation?: number;
  sinceSeq?: number;
  maxRows?: number;
  /** Default true. False exposes a live tail which must not be acknowledged as immutable data. */
  sealedOnly?: boolean;
}

export interface InstrumentHistoryChunk {
  state: Buffer;
  kind: "channelHistory" | "vectorHistory";
  channels: number;
  generation: number;
  fromSeq: number;
  toSeq: number;
  sealedToSeq: number;
  availableToSeq: number;
  reset: boolean;
  lost: number;
  more: boolean;
  totalRecorded: number;
  overwritten: number;
  cleared: number;
  clockRewinds: number;
  explicitResets: number;
  sampleIntervalNs: number;
  sampleRateHz?: number;
  oldestNs: number;
  latestNs: number;
  bufferedSamples: number;
  sealedOnly: boolean;
  closed?: boolean;
  requiredUntilNs?: number;
}

export type InstrumentCapturePage =
  | { subscriptionId: number; ready: false; closed: boolean; requiredUntilNs?: number }
  | (InstrumentHistoryChunk & { subscriptionId: number; ready: true; closed: boolean });

export interface RegisteredSubcircuitInfo {
  status: "registered" | "reloaded";
  replaced: boolean;
  typeId: string;
  name?: string;
  path?: string;
  interface?: Array<{ pinId: string; label?: string; internalTunnel: string }>;
  pinIds?: string[];
  pinCount?: number;
  package?: unknown;
  logicSymbolPackage?: unknown;
  defaultProperties?: Record<string, unknown>;
  propertySchema?: unknown[];
  translations?: Record<string, unknown>;
  language?: string | null;
  folderPath?: string[] | string | null;
  icon?: string | null;
  iconPath?: string | null;
}

/** Pedido de escoamento de uma série gravada no Core (ADR 0012). `columns` só dimensiona o lote. */
export interface SeriesDrainRequest {
  subscriptionId: number;
  generation?: number;
  sinceSeq: number;
  sinceEventSeq: number;
  columns: number;
}

export interface TelemetryFrameSubscription {
  items: Array<{ key: string; instanceId: string }>;
  probes: Array<{ key: string; instanceId: string; pinId: string }>;
  series?: SeriesDrainRequest[];
}

export interface SeriesEventDto {
  seq: number;
  tNs: number;
  kind: "start" | "parameter";
  instanceId?: string;
  name?: string;
  value?: number;
}

/** Linhas `[fromSeq, toSeq)` de uma assinatura. Coluna `null` no JSON = canal sem porta no plano (NaN). */
export interface SeriesChunkDto {
  subscriptionId: number;
  missing?: boolean;
  generation: number;
  fromSeq: number;
  toSeq: number;
  lost: number;
  more: boolean;
  tNs: number[];
  columns: Array<Array<number | null>>;
  resolved: number[];
  events: SeriesEventDto[];
  nextEventSeq: number;
}

export interface SeriesChannel { instanceId: string; port?: string; element?: number }

export interface TelemetryFrame {
  planGeneration: number;
  telemetryGeneration: number;
  timestampNs: number;
  unchanged: boolean;
  componentStates: Record<string, Buffer>;
  nodeVoltages: Record<string, number>;
  runtime: { simulatedNs: number; mcuVirtualNs?: number };
  series: SeriesChunkDto[];
  missingProbes: string[];
}

export interface PlcNativeModuleDto {
  formatVersion: number;
  workerProtocolVersion: number;
  targetPlatform: string;
  targetArch: string;
  strucppVersion: string;
  runtimeRevision: string;
  cxxToolchainVersion: string;
  sourceHash: string;
  artifactHash: string;
  nativeBinaryRef: string;
  programName: string;
  exportedIo: Array<{ ioId: string; name: string; direction: "input" | "output"; iecType: string }>;
  retainLayout?: string[];
  configurationName?: string;
  taskTable?: Array<{ name: string; intervalNs: number; priority: number; eventVariable?: string }>;
  programInstances?: Array<{ instanceName: string; taskName: string; programName: string }>;
  debugMap?: Array<{ generatedLine: number; sourceFile: string; sourceLine: number }>;
}

interface PendingRequest {
  resolve: (payload: unknown) => void;
  reject: (err: Error) => void;
  timer: ReturnType<typeof setTimeout>;
}

/**
 * Único ponto da Extension que sabe que existe um processo LasecSimul Core nativo.
 * Toda a UI fala com CoreClient; nenhum outro módulo abre socket/pipe diretamente.
 */
/** Longer than the Core's QEMU handshake limit (30 s), see McuController::start. */
export const LOAD_MCU_FIRMWARE_TIMEOUT_MS = 45_000;

export class CoreClient {
  private wireTopologyRevision = 0;
  private socket: net.Socket | undefined;
  private readonly pending = new Map<string, PendingRequest>();
  private readonly notificationHandlers: NotificationHandler[] = [];
  private requestCounter = 0;
  private lineBuffer = "";
  /** PC-4 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec): decodifica UTF-8 de forma INCREMENTAL entre
   * chamadas de `_onData` -- um `Buffer.toString("utf8")` ingênuo por chunk (como era antes) corrompe
   * qualquer caractere multi-byte (praticamente todo texto acentuado -- "ç"/"ã"/"õ", comum em
   * label/erro/tradução deste app, majoritariamente em pt-BR) que caia bem na fronteira entre dois
   * chunks de socket/pipe: os bytes incompletos do lado de cá viram U+FFFD (replacement character)
   * na hora, sem chance de completar com os bytes que só chegam no PRÓXIMO `data`. `StringDecoder`
   * resolve isso -- guarda bytes finais incompletos internamente e só devolve caracteres já
   * completos, prefixando o resto automaticamente na próxima chamada de `.write()`. */
  private readonly utf8Decoder = new StringDecoder("utf8");
  private readonly requestTimeoutMs: number;
  private readonly connectTimeoutMs: number;

  /** @param opts.connectTimeoutMs Quanto insistir até o Core abrir o pipe. O padrão serve a um Core já
   * no ar; quem acaba de iniciar o processo precisa de folga (antivírus examinando o executável). */
  constructor(private readonly pipeName: string, opts: { requestTimeoutMs?: number; connectTimeoutMs?: number } = {}) {
    this.requestTimeoutMs = opts.requestTimeoutMs ?? 5_000;
    this.connectTimeoutMs = opts.connectTimeoutMs ?? 3_000;
  }

  /** Estabelece conexão com o Core e realiza o handshake de protocolo. */
  async start(): Promise<void> {
    await this._connect();
    await this._handshake();
  }

  /** Envia shutdown ao Core e encerra o socket. Rejeita todas as requisições pendentes. */
  async stop(): Promise<void> {
    try {
      await this.request("shutdown", {});
    } catch {
      // best-effort: Core pode já ter encerrado
    }
    this._destroy(new Error("CoreClient encerrado"));
  }

  /** Envia uma requisição ao Core e aguarda a resposta. */
  async request(type: string, payload: unknown, timeoutMs?: number): Promise<unknown> {
    if (!this.socket) {
      throw new Error("CoreClient não está conectado");
    }
    const effectiveTimeout = timeoutMs ?? this.requestTimeoutMs;
    const id = String(++this.requestCounter);
    const envelope: RequestEnvelope = { id, type, payload, protocolVersion: PROTOCOL_VERSION };
    return new Promise<unknown>((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`Requisição "${type}" (id=${id}) expirou após ${effectiveTimeout}ms`));
      }, effectiveTimeout);
      this.pending.set(id, { resolve, reject, timer });
      this.socket!.write(JSON.stringify(envelope) + "\n");
    });
  }

  get connected(): boolean { return !!this.socket && !this.socket.destroyed; }

  /** Registra um handler para notificações assíncronas enviadas pelo Core. */
  onNotification(handler: NotificationHandler): void {
    this.notificationHandlers.push(handler);
  }

  // ── controle de simulação ──────────────────────────────────────────────────

  /** startPaused keeps a new execution at its initial time while MCU instances are loaded. */
  async run(options?: { startPaused?: boolean }): Promise<void> { await this.request("start", options ?? {}); }
  async pause(): Promise<void> { await this.request("pause", {}); }
  async setPauseCondition(ownerId: string, expression: string): Promise<void> { await this.request("setPauseCondition", { ownerId, expression }); }
  async resume(): Promise<void> { await this.request("resume", {}); }
  async settleMcuDebug(instanceId: string): Promise<void> { await this.request("settleMcuDebug", { instanceId }); }
  async stopMcuFirmware(instanceId: string): Promise<void> { await this.request("stopMcuFirmware", { instanceId }); }
  /** Avança a simulação por `deltaNs` (default 1000ns) e assenta uma única vez -- `Scheduler::step`
   * real do Core (achado de auditoria 2026-07-08: o verbo IPC dizia "não implementado" mas o
   * mecanismo já existia, só não estava ligado). Sem chamador na UI ainda -- um botão "Step" fica
   * pra um trabalho de UI separado, fora de escopo aqui; o método deixa de ser código morto agora
   * que a resposta do Core é real. */
  async step(deltaNs?: number): Promise<void> { await this.request("step", deltaNs !== undefined ? { deltaNs } : {}); }
  /** Para a simulação sem encerrar a conexão IPC. */
  async stopSimulation(timeoutMs?: number): Promise<void> { await this.request("stop", {}, timeoutMs); }
  async setPythonExecutable(executable: string): Promise<void> {
    await this.request("setPythonExecutable", { executable });
  }
  async setPythonStepTimeoutMs(timeoutMs: number): Promise<void> {
    await this.request("setPythonStepTimeout", { timeoutMs });
  }

  // ── controle do esquemático ────────────────────────────────────────────────

  /** `pins`: built-ins ignoram o id (cada factory já tem o seu hardcoded, ex: "p1"/"p2") e só leem
   * x/y; plugins (NativeDeviceProxy) usam estes ids DIRETAMENTE como os pinos da instância — sem
   * isso, connectWire nunca acertaria o pino certo de um componente vindo de um plugin (ver
   * .spec/archive/legacy-v2/lasecsimul.spec sobre instrumentos como plugin ABI). */
  /** `exposedPins` só vem preenchido quando `typeId` é um bloco de subcircuito -- chave é o pinId
   * externo do bloco (ex: "GPIO2"), valor é o {instanceId,pinId} REAL do túnel interno que o
   * representa no Netlist (ver `SimulationSession::expandSubcircuit`). O id "container" devolvido em
   * `instanceId` para um subcircuito é um sentinel (`kSubcircuitInstanceFlag | rawId`), nunca um
   * índice de componente válido -- usar `exposedPins` é obrigatório pra resolver qualquer fio ligado
   * diretamente num pino de fronteira do bloco (ver `coreLifecycle.ts::resolveWireEndpoint`). */
  /** `fpga`: chave irmã de `properties`/`pins` só pra `typeId === "digital.generic_fpga"` (mesma
   * ideia de `exposedPins` acima -- dado estruturado que não cabe no mapa escalar de
   * `properties`). Ver `ComponentParams.fpgaSources/fpgaTop/fpgaStandard/fpgaPorts/
   * fpgaGhdlBinary/fpgaVpiModulePath/fpgaCacheRootDir/fpgaSourceRootDir` no Core. Os 4 últimos
   * campos (toolchain) NUNCA são persistidos no `.lsproj` -- resolvidos frescos de
   * `lasecsimul.fpga.*` a cada `addComponent`, mesma disciplina do caminho vendorizado do QEMU
   * (ver `mcuCommands.ts::resolveDefaultQemuBinaryPath`). */
  async addComponent(
    typeId: string,
    properties: Record<string, unknown>,
    pins: Array<{ id: string; x: number; y: number }> = [],
    instanceName = "",
    signalAliases: string[] = [],
    fpga?: {
      sources: string[];
      top: string;
      standard: string;
      ports: Array<{ name: string; direction: "in" | "out"; width: number; downto: boolean; leftIndex?: number; rightIndex?: number }>;
      ghdlBinary: string;
      vpiModulePath: string;
      cacheRootDir: string;
      sourceRootDir: string;
    },
    checkedMcu?: CheckedMcuCreationOptions
  ): Promise<{ instanceId: string; primaryMcuInstanceId?: string; exposedPins?: Record<string, { instanceId: string; pinId: string }>; exposedSignalPins?: Record<string, { instanceId: string; pinId: string }>; topologyRevision?: number }> {
    const resp = await this.request("addComponent", { typeId, properties, pins, instanceName, signalAliases, fpga, checkedMcu });
    const result = resp as { instanceId: string; primaryMcuInstanceId?: string; exposedPins?: Record<string, { instanceId: string; pinId: string }>; exposedSignalPins?: Record<string, { instanceId: string; pinId: string }>; topologyRevision?: number };
    if (result.topologyRevision !== undefined) this.wireTopologyRevision = result.topologyRevision;
    return result;
  }

  /** Explicit experimental GPIO profile. Firmware/library are loaded separately;
   * this is not an Arduino board selection or a native-library load. */
  async addCheckedMcu(options: CheckedMcuCreationOptions,
    pins: Array<{ id: string; x: number; y: number }> = [], instanceName = "") {
    if (!["avr-gpio", "sam3x-pio-clock", "stm32f411ce"].includes(options.profile) || !options.chipDescriptor.trim())
      throw new Error("Perfil checked inválido ou descritor do chip vazio");
    return this.addComponent("mcu.checked", {}, pins, instanceName, [], undefined, options);
  }
  async inspectCheckedMcu<P extends CheckedMcuCreationProfile>(options: { profile: P; chipDescriptor: string }): Promise<Extract<CheckedMcuInspection, { profile: P }>> {
    return await this.request("inspectCheckedMcu", options) as Extract<CheckedMcuInspection, { profile: P }>;
  }

  /** `requiresRestart: true` quando a propriedade alterada tem essa flag no schema (`Core` já
   * aplicou a mudança normalmente; reinício automático não é feito aqui — ver Épico A do roadmap de
   * pendências, decisão A3). Quem chama decide como avisar o usuário. */
  /** `appliedAtNs`: tempo simulado em que o Core aplicou o valor -- o instante do evento
   * `parameter` nas séries assinadas (ADR 0012). */
  async setProperty(instanceId: string, name: string, value: unknown): Promise<{ requiresRestart: boolean; appliedAtNs?: number }> {
    const resp = (await this.request("setProperty", { instanceId, name, value })) as
      | { requiresRestart?: boolean; appliedAtNs?: number }
      | undefined;
    return { requiresRestart: Boolean(resp?.requiresRestart), appliedAtNs: resp?.appliedAtNs };
  }

  async getProperty(instanceId: string, name: string): Promise<unknown> {
    const resp = await this.request("getProperty", { instanceId, name }) as { value: unknown };
    return resp.value;
  }

  async drainUart(instanceId: string): Promise<{ dataHex: string; simulationTimeNs: number; pending: number; dropped: number }> {
    return await this.request("drainUart", { instanceId }) as { dataHex: string; simulationTimeNs: number; pending: number; dropped: number };
  }

  async writeUart(instanceId: string, dataHex: string): Promise<{ pending: number; dropped: number; simulationTimeNs: number }> {
    return await this.request("writeUart", { instanceId, dataHex }) as { pending: number; dropped: number; simulationTimeNs: number };
  }

  async getUartStatus(instanceId: string): Promise<{ pending: number; dropped: number }> {
    return await this.request("getUartStatus", { instanceId }) as { pending: number; dropped: number };
  }

  async hartTransact(instanceId: string, frameHex: string): Promise<{ frameHex: string; simulationTimeNs: number }> {
    return await this.request("hartTransact", { instanceId, frameHex }) as { frameHex: string; simulationTimeNs: number };
  }

  /** Edita uma propriedade de um componente DENTRO de um subcircuito, endereçando por id local
   * (ex: "button_en") em vez do índice Core -- usado pelo overlay de Modo Placa no circuito
   * principal, ver `core/src/app/CoreApplication.cpp::"setSubcircuitChildProperty"`. */
  async setSubcircuitChildProperty(instanceId: string, localId: string, name: string, value: unknown): Promise<{ appliedAtNs?: number }> {
    const resp = (await this.request("setSubcircuitChildProperty", { instanceId, localId, name, value })) as
      | { appliedAtNs?: number }
      | undefined;
    return { appliedAtNs: resp?.appliedAtNs };
  }

  /** Assina portas de sinal para gravação no Core; as linhas chegam pelo frame de telemetria
   * (`TelemetryFrameSubscription.series`). `periodNs` = grade em tempo simulado (0 = a cada mudança). */
  async subscribeSeries(channels: SeriesChannel[], options: { periodNs?: number; capacityRows?: number; lossless?: boolean } = {}): Promise<number> {
    const resp = await this.request("subscribeSeries", { channels, ...options }) as { subscriptionId: number };
    return resp.subscriptionId;
  }

  async unsubscribeSeries(subscriptionId: number): Promise<boolean> {
    const resp = await this.request("unsubscribeSeries", { subscriptionId }) as { removed: boolean };
    return resp.removed;
  }

  /** Acknowledge only after retaining/processing the delivered chunk. Read alone never frees rows. */
  async acknowledgeSeries(subscriptionId: number, generation: number, toSeq: number, nextEventSeq: number): Promise<boolean> {
    const response = await this.request("acknowledgeSeries", { subscriptionId, generation, toSeq, nextEventSeq }) as { acknowledged: boolean };
    return response.acknowledged;
  }

  /** Resolve o `componentIndex` real no Core de um filho interno de subcircuito identificado pelo
   * id local salvo no `.lssubcircuit` (ex: "mcu1"). Usado por ações do submenu externo de
   * componentes expostos que precisam de um alvo direto de MCU (firmware/serial). */
  async getSubcircuitChildInstanceId(instanceId: string, localId: string): Promise<string> {
    const resp = await this.request("getSubcircuitChildInstanceId", { instanceId, localId });
    return (resp as { instanceId: string }).instanceId;
  }

  /** Renomeia um túnel no Netlist. Deve ser chamado em vez de `setProperty` quando a propriedade
   * "name" de um `connectors.tunnel` muda — `setProperty` só re-stampa, não rebuilda topologia.
   * Ver `SimulationSession::setTunnelName` e `.spec/archive/legacy-v2/lasecsimul.spec` seção 6.1. */
  async setTunnelName(instanceId: string, pinId: string, oldName: string, newName: string): Promise<void> {
    await this.request("setTunnelName", { instanceId, pinId, oldName, newName });
  }

  /** Configura parâmetros operacionais do Scheduler em runtime.
   * `targetStepUs`: duração mínima (µs) legada por ciclo; 0 = sem espera fixa.
   * `realTimeRate`: pacing derivado do avanço virtual; 1 = tempo real, 0 = ilimitado.
   * `maxNonLinearIterations`: limite de iterações de settle por passo; 0 = ilimitado (default). */
  async setSimulationConfig(config: {
    targetStepUs?: number;
    /** 1 = tempo real; 0 = ilimitado. */
    realTimeRate?: number;
    maxNonLinearIterations?: number;
    performanceProfiling?: boolean;
    integrationMethod?: "automatic" | "backwardEuler" | "trapezoidal" | "gear2";
    initialStepNs?: number;
    minimumStepNs?: number;
    maximumStepNs?: number;
    relativeTolerance?: number;
    absoluteTolerance?: number;
    maximumNewtonIterations?: number;
    adaptiveTimeStep?: boolean;
  }): Promise<void> {
    await this.request("setSimulationConfig", config);
  }

  /** Forma JSON de "fio" na IPC: `{from:{componentId,pinId}, to:{componentId,pinId}}` -- mesma
   * forma aninhada do arquivo `.lssubcircuit` e do modelo interno `WebviewWireModel.from`/`.to`
   * (ver `coreLifecycle.ts`). Antes esta chamada montava uma forma achatada própria
   * (`componentA`/`pinIdA`/`componentB`/`pinIdB`) -- duas formas de JSON pra mesma entidade lógica
   * coexistindo no Core (achado de auditoria arquitetural 2026-07-09, D14). Assinatura do método
   * continua com 4 parâmetros posicionais (sem mudança nos call sites de `coreLifecycle.ts`); só a
   * forma enviada pela IPC mudou. */
  async connectWire(componentA: string, pinIdA: string, componentB: string, pinIdB: string): Promise<void> {
    const response = await this.request("connectWire", {
      from: { componentId: componentA, pinId: pinIdA },
      to: { componentId: componentB, pinId: pinIdB },
    });
    this.wireTopologyRevision = (response as { topologyRevision?: number }).topologyRevision ?? this.wireTopologyRevision + 1;
  }

  /** Inverso de `connectWire` (EX-6.1/EX-6.2) -- remove só ESTE fio no Core, sem precisar
   * reconstruir o circuito inteiro (`removeComponent`+`addComponent`+`connectWire` de todos os
   * componentes, ver `extension.ts::rebuildCoreFromSchematicState`). Devolve `false` (sem lançar)
   * se o par de pinos já não estava conectado -- idempotente, igual a `removeComponent`. */
  async disconnectWire(componentA: string, pinIdA: string, componentB: string, pinIdB: string): Promise<boolean> {
    const resp = await this.request("disconnectWire", {
      from: { componentId: componentA, pinId: pinIdA },
      to: { componentId: componentB, pinId: pinIdB },
    });
    const payload = resp as { removed?: boolean; topologyRevision?: number };
    this.wireTopologyRevision = payload.topologyRevision ?? this.wireTopologyRevision;
    return payload.removed === true;
  }

  async applyWireTopologyTransaction(operations: Array<{
    kind: "connect" | "disconnect";
    from: { componentId: string; pinId: string };
    to: { componentId: string; pinId: string };
  }>): Promise<void> {
    const response = await this.request("applyWireTopologyTransaction", { baseRevision: this.wireTopologyRevision, operations });
    this.wireTopologyRevision = (response as { topologyRevision: number }).topologyRevision;
  }

  async removeComponent(instanceId: string): Promise<void> {
    const response = await this.request("removeComponent", { instanceId });
    const revision = (response as { topologyRevision?: number }).topologyRevision;
    if (revision !== undefined) this.wireTopologyRevision = revision;
  }

  async loadDeviceLibrary(libraryJsonPath: string): Promise<void> {
    // só deve ser chamado depois do fluxo de confiança/consentimento
    // 30 s: carregamento de DLL nova pode ser varrido pelo Defender antes de executar
    await this.request("loadDeviceLibrary", { path: libraryJsonPath }, 30_000);
  }

  /** Registra UM `.lssubcircuit` avulso direto no `SubcircuitRegistry` do Core, sem exigir um
   * `library.json` -- usado pelo bloco genérico de subcircuito por caminho (propriedade
   * `subcircuitPath` do componente). Sem risco de plugin nativo (dado JSON puro, nunca DLL/SO),
   * então não passa pelo fluxo de confiança/consentimento que `loadDeviceLibrary` exige. Devolve o
   * `typeId` efetivamente registrado (lido do próprio manifesto). */
  async registerAdhocSubcircuit(manifestPath: string, options: { replace?: boolean } = {}): Promise<RegisteredSubcircuitInfo> {
    const resp = await this.request("registerAdhocSubcircuit", { path: manifestPath, replace: Boolean(options.replace) });
    return resp as RegisteredSubcircuitInfo;
  }

  /** Model Workspace do projeto (docs/66 §3): variáveis em ordem de avaliação. Devolve os erros por
   * variável (as válidas entram mesmo assim). */
  async setModelWorkspace(variables: Array<{ name: string; value: string }>): Promise<Array<{ name: string; message: string }>> {
    const resp = await this.request("setModelWorkspace", { variables }) as { errors?: Array<{ name: string; message: string }> } | undefined;
    return resp?.errors ?? [];
  }

  /** Mesmo registro avulso, mas sem pedir ao Core o manifesto serializado de volta. Use quando o
   * chamador já vai ler o `.lssubcircuit` localmente ou só precisa garantir que o typeId está no
   * registry antes de `addComponent`/rebuild. */
  async registerAdhocSubcircuitDefinition(manifestPath: string, options: { replace?: boolean } = {}): Promise<void> {
    await this.request("registerAdhocSubcircuit", {
      path: manifestPath,
      replace: Boolean(options.replace),
      returnPayload: false,
    });
  }

  /** Bytes opacos de `IComponentModel::getState()` de uma instância (built-in ou plugin),
   * devolvidos como hex — quem chama decide o que os bytes significam (ex: "instruments.voltmeter"
   * é sempre 1 double little-endian = a última tensão medida). */
  async getComponentState(instanceId: string): Promise<Buffer> {
    const resp = await this.request("getComponentState", { instanceId });
    const stateHex = (resp as { stateHex: string }).stateHex;
    return Buffer.from(stateHex, "hex");
  }

  /** Native history/counters captured atomically. Reads do not acknowledge or prevent ring overwrite.
   * Sequence/generation distinguishes restarts even after the virtual clock catches its old value. */
  async getInstrumentHistory(instanceId: string, cursor: InstrumentHistoryRequest = {}): Promise<InstrumentHistoryChunk> {
    const { stateHex, ...metadata } = await this.request("getInstrumentHistory", { instanceId, ...cursor }) as
      Omit<InstrumentHistoryChunk, "state"> & { stateHex: string };
    return { ...metadata, state: Buffer.from(stateHex, "hex") };
  }

  async subscribeInstrumentHistory(instanceId: string, captureKey: string): Promise<number> {
    if (!captureKey || Buffer.byteLength(captureKey,"utf8") > 128)
      throw new Error("Chave de captura deve conter entre 1 e 128 bytes");
    const response = await this.request("subscribeInstrumentHistory", { instanceId, captureKey }) as { subscriptionId: number };
    if (!Number.isSafeInteger(response.subscriptionId) || response.subscriptionId < 1)
      throw new Error("Assinatura de instrumento inválida");
    return response.subscriptionId;
  }

  async readInstrumentHistory(subscriptionId: number, cursor: InstrumentHistoryRequest = {}): Promise<InstrumentCapturePage> {
    const response = await this.request("readInstrumentHistory", { subscriptionId, ...cursor }) as
      { subscriptionId: number; ready: boolean; closed: boolean; stateHex?: string; requiredUntilNs?: number };
    if (response.subscriptionId !== subscriptionId || typeof response.ready !== "boolean" || typeof response.closed !== "boolean")
      throw new Error("Resposta de captura inválida");
    if (!response.ready) return { subscriptionId, ready: false, closed: response.closed, requiredUntilNs: response.requiredUntilNs };
    if (typeof response.stateHex !== "string" || !/^(?:[0-9a-f]{2})*$/i.test(response.stateHex))
      throw new Error("Bytes de captura inválidos");
    const { stateHex, ...metadata } = response;
    return { ...metadata, state: Buffer.from(stateHex, "hex") } as InstrumentCapturePage;
  }

  async acknowledgeInstrumentHistory(subscriptionId: number, generation: number, toSeq: number): Promise<boolean> {
    const response = await this.request("acknowledgeInstrumentHistory", { subscriptionId, generation, toSeq }) as { accepted: boolean };
    return response.accepted === true;
  }

  async unsubscribeInstrumentHistory(captureKey: string): Promise<void> {
    await this.request("unsubscribeInstrumentHistory", { captureKey });
  }

  /** Histórico `channelHistory` só com as amostras posteriores a `sinceNs` (janela do Oscope por
   * deltas). `filtered` falso = o Core não reconheceu o layout e mandou o estado inteiro; `latestNs`
   * menor que `sinceNs` = o relógio voltou (Parar/Executar) e quem chama deve pedir tudo de novo. */
  async getComponentHistorySince(instanceId: string, channels: number, sinceNs: number): Promise<{ state: Buffer; filtered: boolean; latestNs?: number }> {
    const resp = await this.request("getComponentState", { instanceId, history: { kind: "channelHistory", channels, sinceNs } }) as
      { stateHex: string; filtered?: boolean; latestNs?: number };
    return { state: Buffer.from(resp.stateHex, "hex"), filtered: resp.filtered === true, latestNs: resp.latestNs };
  }

  async getComponentStates(items: Array<{ key: string; instanceId: string }>): Promise<Record<string, Buffer>> {
    const resp = await this.request("getComponentStates", { items });
    const encoded = (resp as { states: Record<string, string> }).states;
    return Object.fromEntries(Object.entries(encoded).map(([key, hex]) => [key, Buffer.from(hex, "hex")]));
  }

  async getTelemetryFrame(subscription: TelemetryFrameSubscription, sinceGeneration = 0): Promise<TelemetryFrame> {
    const resp = await this.request("getTelemetryFrame", { subscription, sinceGeneration }) as {
      planGeneration: number;
      telemetryGeneration: number;
      timestampNs: number;
      unchanged: boolean;
      groups: {
        componentStates: Record<string, string>;
        nodeVoltages: Record<string, number>;
        runtime: { simulatedNs: number; mcuVirtualNs?: number };
        series?: SeriesChunkDto[];
      };
      missingProbes?: string[];
    };
    return {
      planGeneration: resp.planGeneration,
      telemetryGeneration: resp.telemetryGeneration,
      timestampNs: resp.timestampNs,
      unchanged: resp.unchanged,
      componentStates: Object.fromEntries(
        Object.entries(resp.groups.componentStates).map(([key, hex]) => [key, Buffer.from(hex, "hex")])
      ),
      nodeVoltages: resp.groups.nodeVoltages,
      runtime: resp.groups.runtime,
      series: resp.groups.series ?? [],
      missingProbes: resp.missingProbes ?? [],
    };
  }

  /** Saúde operacional da instância (`"ok" | "lagging" | "faulted"`) -- watchdog/CrashGuard do
   * lado do plugin nativo, ver `.spec/archive/legacy-v2/lasecsimul-native-devices.spec` seção 13. Built-ins sempre
   * respondem `"ok"`. */
  async getComponentHealth(instanceId: string): Promise<"ok" | "lagging" | "faulted"> {
    const resp = await this.request("getComponentHealth", { instanceId });
    return (resp as { status: "ok" | "lagging" | "faulted" }).status;
  }

  /** Corrente elétrica no "ramo principal" da instância na última solve() -- convenção PASSIVA
   * (positiva entrando no primeiro pino/saindo no segundo; fonte fornecendo energia aparece
   * negativa). `undefined` quando o componente não implementa isso (Ground, Tunnel, etc.) --
   * nunca lança por esse motivo. Opção de baixo custo do plano de leitura de corrente: sem
   * incógnita nova no Core, lida sob demanda do estado já cacheado. */
  async getComponentCurrent(instanceId: string): Promise<number | undefined> {
    const resp = await this.request("getComponentCurrent", { instanceId });
    const payload = resp as { hasCurrent: boolean; current?: number };
    return payload.hasCurrent ? payload.current : undefined;
  }

  /** Tensão atual do nó ao qual `pinId` da instância `instanceId` está resolvido -- usado pra
   * colorir/animar fios na Webview (vermelho/azul conforme tensão, ver ConnectorLine do SimulIDE),
   * sem precisar de um instrumento. Lê o mesmo valor que `IComponentModel`/instrumentos já leem
   * internamente via `getNodeVoltage()` do solver. */
  async getNodeVoltage(instanceId: string, pinId: string): Promise<number> {
    const resp = await this.request("getNodeVoltage", { instanceId, pinId });
    return (resp as { voltage: number }).voltage;
  }

  async getNodeVoltages(probes: Array<{ key: string; instanceId: string; pinId: string }>): Promise<Record<string, number>> {
    const resp = await this.request("getNodeVoltages", { probes });
    return (resp as { values: Record<string, number> }).values;
  }

  /** Nanossegundos de tempo SIMULADO decorrido (`Scheduler::nowNs()`) -- base pra calcular a taxa
   * real de simulação (`Δsimulado/Δparede` entre duas amostras), achado de auditoria de UI
   * 2026-07-09. Verbo somente-leitura.
   *
   * `mcuVirtualNs` (achado 2026-07-22, ver `CoreApplication.cpp::getSimulationTime`): tempo virtual
   * do MCU/QEMU, quando há um na sessão -- relógio DIFERENTE de `simulatedNs` (o do solver elétrico,
   * pareado ao relógio de parede por design). `undefined` quando não há MCU no circuito. */
  async getSimulationTime(): Promise<{ simulatedNs: number; mcuVirtualNs?: number }> {
    const resp = await this.request("getSimulationTime", {});
    return resp as { simulatedNs: number; mcuVirtualNs?: number };
  }
  /** Active Core execution, serialized as uint64 text; "0" means stopped. */
  async getExecutionIdentity(): Promise<{ sessionExecutionId: string }> {
    return await this.request("getExecutionIdentity", {}) as { sessionExecutionId: string };
  }

  async getPerformanceMetrics(): Promise<Record<string, unknown>> {
    return await this.request("getPerformanceMetrics", {}) as Record<string, unknown>;
  }

  async resetPerformanceMetrics(): Promise<void> {
    await this.request("resetPerformanceMetrics", {});
  }

  async loadMcuFirmware(instanceId: string, firmwarePath: string, qemuBinaryOverride?: string,
    debug?: { gdbPort: number; startPaused?: boolean }): Promise<{
      gdbPort: number;
      debug: boolean;
      runtimeIdentity: {
        sessionExecutionId: string;
        runtimeInstanceId: string;
        launchGeneration: string;
      };
    }> {
    // Launching QEMU waits up to 30 s for its handshake in the Core (slow or
    // busy PCs); the default 5 s IPC timeout gave up before the Core did.
    return await this.request("loadMcuFirmware", {
      instanceId, firmwarePath, qemuBinaryOverride,
      gdbPort: debug?.gdbPort,
      startPaused: debug?.startPaused ?? false,
    }, LOAD_MCU_FIRMWARE_TIMEOUT_MS) as {
      gdbPort: number;
      debug: boolean;
      runtimeIdentity: {
        sessionExecutionId: string;
        runtimeInstanceId: string;
        launchGeneration: string;
      };
    };
  }

  async getMcuLogs(instanceId: string): Promise<string> {
    const resp = await this.request("getMcuLogs", { instanceId });
    return (resp as { logs: string }).logs;
  }

  /** Explicit checked provider. The descriptor and board modules must be
   * compatible; the caller keeps the simulation worker alive (paused is OK).
   * Native GDB is not exposed by this transport yet. */
  async loadCheckedMcuFirmware(instanceId: string, firmwarePath: string, options: {
    cpuLibrary: string; chipDescriptor: string;
    firmwareFormat?: "auto" | "elf" | "bin"; rawBase?: number | string;
  }): Promise<{
    backend: "lqemu"; debug: false; gdbPort: 0;
    runtimeIdentity: { sessionExecutionId: string; runtimeInstanceId: string; launchGeneration: string };
  }> {
    if (!firmwarePath.trim() || !options.cpuLibrary.trim() || !options.chipDescriptor.trim())
      throw new Error("LQEMU requer firmware, biblioteca CPU e descritor do chip");
    return await this.request("loadMcuFirmware", {
      instanceId, firmwarePath, backend: "lqemu", cpuLibrary: options.cpuLibrary,
      chipDescriptor: options.chipDescriptor, firmwareFormat: options.firmwareFormat ?? "auto",
      rawBase: options.rawBase, gdbPort: 0,
    }, LOAD_MCU_FIRMWARE_TIMEOUT_MS) as {
      backend: "lqemu"; debug: false; gdbPort: 0;
      runtimeIdentity: { sessionExecutionId: string; runtimeInstanceId: string; launchGeneration: string };
    };
  }

  /** Explicit serial service domain, one or two members as supported by Core.
   * Dynamic clocks currently require one member. No debugger or autoload. */
  async loadCheckedMcuFirmwareGroup(instances: CheckedMcuGroupMember[]): Promise<{
    backend: "lqemu-service"; debug: false;
    instances: Array<{ instanceId: string; runtimeIdentity: { sessionExecutionId: string; runtimeInstanceId: string; launchGeneration: string } }>;
  }> {
    const ids = new Set<string>();
    if (!instances.length || instances.length > 2) throw new Error("O serviço LQEMU requer um ou dois MCUs");
    for (const entry of instances) {
      const id = Number(entry.instanceId);
      if (Object.keys(entry).some(key => !["instanceId", "cpuLibrary", "chipDescriptor", "firmwarePath", "firmwareFormat", "rawBase"].includes(key)) ||
          !Number.isInteger(id) || id < 0 || id > 0xffffffff || String(id) !== entry.instanceId || ids.has(entry.instanceId) || !entry.firmwarePath.trim() ||
          !entry.cpuLibrary.trim() || !entry.chipDescriptor.trim()) throw new Error("Membro inválido do serviço LQEMU");
      ids.add(entry.instanceId);
    }
    return await this.request("loadMcuFirmwareGroup", { backend: "lqemu-service", instances }, LOAD_MCU_FIRMWARE_TIMEOUT_MS) as {
      backend: "lqemu-service"; debug: false;
      instances: Array<{ instanceId: string; runtimeIdentity: { sessionExecutionId: string; runtimeInstanceId: string; launchGeneration: string } }>;
    };
  }

  // ── PLC IEC 61131-3 ─────────────────────────────────────────────────────────

  // PLC IEC 61131-3. Artifact publication is stopped-only in the Core; watch/force may run while
  // the simulation is paused or active and never advances virtual time by itself.
  async loadPlcArtifact(instanceId: string, module: PlcNativeModuleDto | null): Promise<void> {
    await this.request("loadPlcArtifact", { instanceId, module }, 30_000);
  }

  async setPlcIoBindings(instanceId: string, bindings: Array<{ ioId: string; signalBlockId: string }>): Promise<void> {
    await this.request("setPlcIoBindings", { instanceId, bindings });
  }

  async setPlcTaskInterval(instanceId: string, intervalNs: number): Promise<void> {
    await this.request("setPlcTaskInterval", { instanceId, intervalNs });
  }

  async plcGet(instanceId: string, qualifiedName: string): Promise<string> {
    return (await this.request("plcGet", { instanceId, qualifiedName }) as { value: string }).value;
  }

  async plcSet(instanceId: string, qualifiedName: string, value: string): Promise<string> {
    return (await this.request("plcSet", { instanceId, qualifiedName, value }) as { value: string }).value;
  }

  async plcForce(instanceId: string, qualifiedName: string, value: string): Promise<string> {
    return (await this.request("plcForce", { instanceId, qualifiedName, value }) as { value: string }).value;
  }

  async plcUnforce(instanceId: string, qualifiedName: string): Promise<string> {
    return (await this.request("plcUnforce", { instanceId, qualifiedName }) as { value: string }).value;
  }

  async plcReset(instanceId: string): Promise<void> {
    await this.request("plcReset", { instanceId });
  }

  async plcWarmReset(instanceId: string): Promise<void> {
    await this.request("plcWarmReset", { instanceId });
  }

  // ── FPGA/VHDL (GHDL) ────────────────────────────────────────────────────────

  /** STANDALONE -- sem `instanceId`: roda `ghdl -a/-e` (com cache) + descoberta de portas contra
   * um `GhdlBackend` descartável no Core, antes de qualquer `addComponent` existir. */

  async analyzeFpga(options: {
    sources: string[];
    topEntity: string;
    standard?: string;
    ghdlBinary?: string;
    vpiModulePath: string;
    cacheRootDir: string;
    sourceRootDir: string;
  }): Promise<{ ports: Array<{ name: string; direction: "in" | "out"; width: number; downto: boolean; leftIndex?: number; rightIndex?: number }>; log: string }> {
    return await this.request("analyzeFpga", options) as {
      ports: Array<{ name: string; direction: "in" | "out"; width: number; downto: boolean; leftIndex?: number; rightIndex?: number }>;
      log: string;
    };
  }

  /** Atualiza sources/top/standard de uma instância `digital.generic_fpga` JÁ criada, pra uso no
   * PRÓXIMO `runFpga`/`restartFpga` -- não recompila/roda imediatamente. */
  async setFpgaConfig(instanceId: string, sources: string[], topEntity: string, standard: string): Promise<void> {
    await this.request("setFpgaConfig", { instanceId, sources, topEntity, standard });
  }

  /** Compila (com cache) e inicia o processo GHDL da instância -- rejeita a Promise se `compile()`
   * falhar (mensagem inclui o log real do GHDL). */
  async runFpga(instanceId: string): Promise<void> {
    await this.request("runFpga", { instanceId });
  }

  async stopFpga(instanceId: string): Promise<void> {
    await this.request("stopFpga", { instanceId });
  }

  async restartFpga(instanceId: string): Promise<void> {
    await this.request("restartFpga", { instanceId });
  }

  async getFpgaLogs(instanceId: string): Promise<string> {
    const resp = await this.request("getFpgaLogs", { instanceId });
    return (resp as { logs: string }).logs;
  }

  /** Schema rico de propriedades (grupo/editor/min/max/opções/flags) de TODO typeId já registrado
   * no Core neste momento — built-in (sempre presente) e plugin (só depois de `loadDeviceLibrary`
   * bem-sucedido). Por `typeId`, nunca por instância — chamar de novo depois de carregar uma
   * library nova pega os typeIds que acabaram de ficar disponíveis. `language` (BCP-47, opcional):
   * pede `label`/`group`/opções traduzidos quando o `.lsdevice`/built-in tiver essa tradução
   * declarada (`translations`); sem isso (ou sem tradução pra essa língua), devolve na língua-base
   * do componente -- nunca falha, ver `lasecsimul.spec` seção 6.3.3. */
  async getPropertySchemas(language?: string): Promise<{
    schemasByTypeId: Record<string, PropertySchemaDto[]>;
    /** ABI v2 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec) -- mapas irmãos aditivos, só presentes pro
     * typeId que o device declarou; ausência é "sem leitura estruturada"/"sem interação especial". */
    readoutFormatByTypeId: Record<string, ReadoutFormatDto>;
    interactionKindByTypeId: Record<string, InteractionKindDto>;
    /** Id ELÉTRICO real de cada pino, na ordem canônica que o Core usa (ver
     * `CoreApplication.cpp::registerBuiltinMetadata`) -- só presente pro typeId que declarou
     * `pins` (built-in com id fixo, OU device/subcircuit-file cujo manifesto já populou via
     * `interface[]`). Substitui a Extension manter uma tabela hardcoded 2ª cópia do mesmo dado. */
    pinIdsByTypeId: Record<string, string[]>;
    serialPortsByTypeId: Record<string, McuSerialPortDto[]>;
  }> {
    const resp = await this.request("getPropertySchemas", { language });
    const payload = resp as {
      schemasByTypeId: Record<string, PropertySchemaDto[]>;
      readoutFormatByTypeId?: Record<string, ReadoutFormatDto>;
      interactionKindByTypeId?: Record<string, InteractionKindDto>;
      pinIdsByTypeId?: Record<string, string[]>;
      serialPortsByTypeId?: Record<string, McuSerialPortDto[]>;
    };
    return {
      schemasByTypeId: payload.schemasByTypeId,
      readoutFormatByTypeId: payload.readoutFormatByTypeId ?? {},
      interactionKindByTypeId: payload.interactionKindByTypeId ?? {},
      pinIdsByTypeId: payload.pinIdsByTypeId ?? {},
      serialPortsByTypeId: payload.serialPortsByTypeId ?? {},
    };
  }

  onTelemetry(callback: (sample: TelemetrySample) => void): void {
    // assina notificações de telemetria pelo canal de controle (alta frequência usa shm)
    this.onNotification((n) => {
      if (n.type === "telemetry") callback(n.payload as TelemetrySample);
    });
  }

  // ── privado ────────────────────────────────────────────────────────────────

  private _connect(): Promise<void> {
    const retryDelayMs = 150;
    const maxAttempts = Math.max(1, Math.ceil(this.connectTimeoutMs / retryDelayMs));
    let attempt = 0;
    const tryOnce = (): Promise<void> =>
      new Promise((resolve, reject) => {
        const socket = net.createConnection(toPipePath(this.pipeName));
        socket.once("connect", () => {
          this.socket = socket;
          socket.on("data", (d: Buffer) => this._onData(d));
          socket.once("close", () =>
            this._destroy(new Error("Conexão com Core encerrada inesperadamente"))
          );
          resolve();
        });
        socket.once("error", reject);
      });

    const retry = (): Promise<void> =>
      tryOnce().catch((err) => {
        attempt++;
        if (attempt >= maxAttempts) {
          throw new Error(`Não foi possível conectar ao Core após ${maxAttempts} tentativas: ${err}`);
        }
        return new Promise((r) => setTimeout(r, retryDelayMs)).then(retry);
      });

    return retry();
  }

  private async _handshake(): Promise<void> {
    const resp = (await this.request("hello", { clientVersion: "0.1.0" })) as HelloResponsePayload;
    if (resp.protocolVersion !== PROTOCOL_VERSION) {
      throw new Error(
        `Versão de protocolo incompatível: cliente=${PROTOCOL_VERSION}, servidor=${resp.protocolVersion}`
      );
    }
  }

  private _onData(data: Buffer): void {
    this.lineBuffer += this.utf8Decoder.write(data);
    const lines = this.lineBuffer.split("\n");
    this.lineBuffer = lines.pop() ?? "";
    for (const line of lines) {
      const t = line.trim();
      if (t) this._dispatch(t);
    }
  }

  private _dispatch(raw: string): void {
    let msg: unknown;
    try { msg = JSON.parse(raw); } catch { return; }
    if (typeof msg !== "object" || msg === null) return;
    if ("id" in msg) {
      const r = msg as ResponseEnvelope;
      const p = this.pending.get(r.id);
      if (!p) return;
      clearTimeout(p.timer);
      this.pending.delete(r.id);
      r.ok ? p.resolve(r.payload) : p.reject(new IpcError(r.error ?? "Erro no Core", errorCodeFromPayload(r.payload), errorDetailsFromPayload(r.payload)));
    } else {
      const n = msg as NotificationEnvelope;
      this.notificationHandlers.forEach((h) => h(n));
    }
  }

  private _destroy(err: Error): void {
    this.socket?.destroy();
    this.socket = undefined;
    for (const [, p] of this.pending) {
      clearTimeout(p.timer);
      p.reject(err);
    }
    this.pending.clear();
  }
}
