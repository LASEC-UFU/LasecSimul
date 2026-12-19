import { workspaceForCore } from "../project/modelWorkspace";
import * as vscode from "vscode";
import { PidTuningPanel } from "../ui/panels/PidTuningPanel";
import { ElectricalInstrumentPanel } from "../ui/panels/ElectricalInstrumentPanel";
import { filePathFromSourceId } from "../project/embeddedSubcircuits";
import { currentDocumentDir, registerExternalSystemFile, registerSubsystemsInCore } from "../project/subsystemRuntime";
import { childPropertyOverrides, parseChildPropertyKey, withoutChildPropertyOverrides } from "../ui/webview/childPropertyOverrides";
import * as path from "path";
import { IpcError } from "../ipc/protocol";
import type { SeriesChunkDto, SeriesDrainRequest } from "../ipc/CoreClient";
import { ComponentReadoutValue, InstrumentHistoryPayload, InternalComponentSnapshot, SimulationStatus } from "../ui/webview/messages";
import { gatherInternalComponentSnapshots } from "../catalog/subcircuitInternals";
import { getScreen, listScreens, onScreenChanged } from "../visual/screenStore";
import { faceplateDocumentId } from "../ui/webview/visualDocument";
import { typeIdFromSubsystemSourceId } from "../ui/webview/subsystemModel";
import { resolveSubcircuitChildCoreId } from "../mcu/mcuCommands";
import { TopologyNode, TUNNEL_TYPE_ID, WebviewComponentCatalogEntry, WebviewComponentModel, WebviewWireModel, endpointId, endpointPinId } from "../ui/webview/model";
import { state, coreInstanceIdByComponentId, mcuTargetCoreIdByComponentId, subcircuitBoundaryPinsByComponentId } from "../state";
import { pinsForTypeId } from "../extension";
import { lasecPlotManager } from "../lasecplot/manager";
import { serialTerminalManager } from "../serialterm/manager";
import { serialPortManager } from "../serialport/manager";
import { electricalEdgesForProject, diffElectricalEdges } from "../ui/webview/wireTopology";
import { logSimulation, noteSimulationStatusChange } from "../diagnostics/simulationLog";
import { canonicalPackagePinId } from "../ui/webview/componentSymbols";
import { voltageProbesForProject } from "./voltageTelemetry";
import { RollingRateSampler } from "./rollingRateSampler";
import { sampleSimulationSpeed, clearSimulationSpeed } from "./simulationSpeed";
import { buildFpgaPins, FpgaPortSpec } from "../fpga/fpgaPins";
import { resolveFpgaToolchainConfig } from "../fpga/fpgaToolchain";
import { readPlcNativeModule } from "../plc/artifact";
import { loadedPlcArtifactHashByComponentId, publishIecProjectPlc } from "../plc/plcRuntimeBridge";
import { SIMULIDE_UNRESOLVED_TYPE_ID } from "../import/simulide/SimulideToLasecConverter";

/** Telemetria vai para o esquemático E para toda vista registrada (`state.runtimeSinks`) -- um único
 * `getTelemetryFrame` por tique, distribuído (docs/62 §3.3). */
function postRuntime(message: unknown): void {
  state.schematicPanel?.postMessage(message);
  for (const sink of state.runtimeSinks) sink.postRuntime(message);
}

function hasRuntimeSink(): boolean {
  return Boolean(state.schematicPanel) || state.runtimeSinks.size > 0;
}

export { electricalEdgesForProject, diffElectricalEdges, voltageProbesForProject };

/** Fonte única de verdade pra "o que mudou eletricamente entre duas topologias" -- achata
 * antes/depois em arestas de pino real (`electricalEdgesForProject`) e devolve a diferença já no
 * formato que `pushWireTopologyTransaction` espera. Este cálculo (achatar + diferenciar + montar a
 * lista de operações connect/disconnect) era repetido, byte a byte, em 4 lugares de `extension.ts`
 * (sync genérico de `projectChanged`, `requestRemoveComponent`, `requestRemoveWire`,
 * `requestConnectEndpoints`) -- cada um decidindo de um jeito DIFERENTE o que fazer com o resultado
 * (aguardar ou disparar sem esperar, fallback quando não há diferença nenhuma, granularidade de
 * polling), por isso só a PARTE mecânica (idêntica nos 4) foi extraída pra cá; a orquestração de
 * cada verbo continua no call site, que já tinha motivo pra divergir. */
export function electricalOperationsDiff(
  beforeWires: WebviewWireModel[],
  beforeNodes: TopologyNode[],
  afterWires: WebviewWireModel[],
  afterNodes: TopologyNode[]
): Array<{ kind: "connect" | "disconnect"; wire: WebviewWireModel }> {
  const edgeDiff = diffElectricalEdges(
    electricalEdgesForProject({ wires: beforeWires, topologyNodes: beforeNodes }),
    electricalEdgesForProject({ wires: afterWires, topologyNodes: afterNodes })
  );
  return [
    ...edgeDiff.disconnect.map((wire) => ({ kind: "disconnect" as const, wire })),
    ...edgeDiff.connect.map((wire) => ({ kind: "connect" as const, wire })),
  ];
}

/** Camada de comunicação com o Core (push de mutações, polling de leitura, ciclo de vida da
 * simulação) -- extraída de `extension.ts` (EX-9, .spec/archive/legacy-v2/lasecsimul-native-devices.spec). Todo
 * campo mutável compartilhado (`state.coreClient`/`state.schematicState`/etc.) vem de `../state`;
 * `extension.ts` continua sendo quem REATRIBUI `state.coreClient`/`state.schematicPanel` (conectar/
 * desconectar Core, abrir/fechar painel), este módulo só LÊ esses campos (exceto
 * `state.simulationStatus`/`state.voltageReadoutTimer`, cujo ciclo de vida completo mora aqui). */

export function reportCoreWarning(action: string, err: unknown): void {
  const code = err instanceof IpcError && err.code ? ` [${err.code}]` : "";
  const message = `${action} falhou${code}: ${err instanceof Error ? err.message : String(err)}`;
  logSimulation("warning", message, { stage: "core" });
}

let restartSimulationHandler: (() => Promise<void>) | undefined;
let editRebuildPending = false;

/** `extension.ts` registra aqui o mesmo caminho do botão Run (`runSimulationWithFirmwareCheck`), que
 * carrega o firmware dos MCUs -- as instâncias recriadas por uma reconstrução nascem sem firmware. */
export function setRestartSimulationHandler(handler: () => Promise<void>): void {
  restartSimulationHandler = handler;
}

/** Edição estrutural (fio, componente, túnel) recusada porque a simulação está em execução -- o Core
 * só publica um novo plano com ela parada. Antes só virava aviso e o Core ficava sem a edição: o
 * desenho mostrava o fio/componente, a simulação não. Agora para a simulação, reconstrói o circuito
 * a partir do esquemático (com a edição) e, se ela estava rodando, reinicia como o botão Run. */
export function reportCoreMutationFailure(action: string, err: unknown): void {
  const message = err instanceof Error ? err.message : String(err);
  if (!/requer\s+simula\S*\s+parada/i.test(message) || state.simulationStatus === "stopped") {
    reportCoreWarning(action, err);
    return;
  }
  if (editRebuildPending) return; // uma reconstrução já vai aplicar esta edição também
  editRebuildPending = true;
  const wasRunning = state.simulationStatus === "running";
  logSimulation("info", `${action}: a simulação estava em execução; parando para aplicar a edição${wasRunning ? " e reiniciando" : ""}.`, { stage: "core" });
  void enqueueCoreMutation(() => rebuildCoreFromSchematicStateNow({ resumeAfter: false }))
    .then(async () => {
      if (wasRunning && restartSimulationHandler) await restartSimulationHandler();
    })
    .catch((rebuildError) => reportCoreWarning("aplicar edição com a simulação em execução", rebuildError))
    .finally(() => { editRebuildPending = false; });
}

export function registerCoreIdsForComponent(
  componentId: string,
  typeId: string,
  response: {
    instanceId: string;
    primaryMcuInstanceId?: string;
    exposedPins?: Record<string, { instanceId: string; pinId: string }>;
    exposedSignalPins?: Record<string, { instanceId: string; pinId: string }>;
  }
): void {
  coreInstanceIdByComponentId.set(componentId, response.instanceId);
  // The IPC contract preserves the two domains. They share only this endpoint-resolution cache;
  // connectWire() remains the single Core authority for the actual domain semantics.
  const boundaryPins = { ...(response.exposedPins ?? {}), ...(response.exposedSignalPins ?? {}) };
  if (Object.keys(boundaryPins).length > 0) {
    subcircuitBoundaryPinsByComponentId.set(componentId, boundaryPins);
  } else {
    subcircuitBoundaryPinsByComponentId.delete(componentId);
  }
  if (response.primaryMcuInstanceId) {
    // Subcircuito hospedando MCU interno -- o alvo é o FILHO (primaryMcuInstanceId), não a
    // instância do subcircuito em si.
    mcuTargetCoreIdByComponentId.set(componentId, response.primaryMcuInstanceId);
    return;
  }
  // Genérico via `mcuHost` (.spec/archive/legacy-v2/lasecsimul-native-devices.spec): qualquer typeId que SEJA um
  // mcu-adapter direto (ex: espressif.esp32) não tem `primaryMcuInstanceId` próprio -- o
  // componente É o MCU, sua própria instância é o alvo. Nenhum hardcode de typeId aqui.
  const catalogEntry = state.schematicState.catalog.find((entry) => entry.typeId === typeId);
  if (catalogEntry?.mcuHost === true) mcuTargetCoreIdByComponentId.set(componentId, response.instanceId);
}

async function publishConfiguredPlcArtifact(
  component: Pick<WebviewComponentModel, "plc" | "properties" | "id"> | undefined,
  instanceId: string
): Promise<void> {
  if (!state.coreClient || !component) return;
  // Projeto IEC: período da TASK e programa vêm do projeto compilado (plc/plcRuntimeBridge.ts).
  if (component.plc?.iecProjectRef) {
    await publishIecProjectPlc(component, instanceId);
    return;
  }
  const taskIntervalMs = Number(component.properties.plcTaskIntervalMs ?? 10);
  if (Number.isFinite(taskIntervalMs) && taskIntervalMs > 0) {
    await state.coreClient.setPlcTaskInterval(instanceId, Math.max(1, Math.round(taskIntervalMs * 1_000_000)));
  }
  if (!component.plc?.artifactRef) return;
  const module = await readPlcNativeModule(component.plc.artifactRef);
  if (component.plc.expectedArtifactHash && component.plc.expectedArtifactHash !== module.artifactHash) {
    throw new Error(`PLC artifact hash differs from expectedArtifactHash (${component.plc.expectedArtifactHash})`);
  }
  const persistedIo = component.plc.exportedIo ?? [];
  if (persistedIo.length > 0) {
    const interfaceKey = (io: { ioId: string; direction: string; iecType: string }) =>
      `${io.ioId}:${io.direction}:${io.iecType.toUpperCase()}`;
    const expected = persistedIo.map(interfaceKey).sort();
    const actual = module.exportedIo.map(interfaceKey).sort();
    if (JSON.stringify(expected) !== JSON.stringify(actual)) {
      throw new Error("PLC artifact exportedIo differs from the persisted interface snapshot");
    }
  }
  await state.coreClient.loadPlcArtifact(instanceId, module);
}

/** Resolve um endpoint de fio (`componentId`+`pinId` do modelo da Webview) pro par {instanceId,pinId}
 * REAL que o Core entende. Pra maioria dos componentes isso é só `coreInstanceIdByComponentId.get
 * (componentId)` + o mesmo `pinId` -- mas quando `componentId` é um BLOCO de subcircuito e `pinId` é
 * um dos seus pinos de FRONTEIRA (ex: fio ligado direto no "GPIO2" do ESP32 DevKitC colocado no
 * esquemático principal, não um componente interno exposto via Modo Placa), o id "container" do
 * bloco NUNCA é um índice de componente válido do Netlist (`kSubcircuitInstanceFlag`, ver
 * `SimulationSession.cpp`) -- usá-lo direto em `connectWire` derrubava o Core com "invalid
 * vector<bool> subscript" (bug real 2026-07-17, reproduzido ao reconectar fios de um ESP32 DevKitC
 * após um rebuild completo). `subcircuitBoundaryPinsByComponentId` (preenchido em
 * `registerCoreIdsForComponent` a partir de `exposedPins`, que o Core já calculava e devolvia mas a
 * Extension nunca lia) dá o {instanceId,pinId} real do túnel interno que representa esse pino. */
function resolveWireEndpoint(componentId: string, pinId: string): { instanceId: string; pinId: string } | undefined {
  const component = state.schematicState.components.find((item) => item.id === componentId);
  const resolvedPinId = component
    ? canonicalPackagePinId(component.typeId, pinId, component.properties)
    : pinId;
  const boundaryPins = subcircuitBoundaryPinsByComponentId.get(componentId);
  const boundary = boundaryPins?.[pinId] ?? boundaryPins?.[resolvedPinId];
  if (boundary) return boundary;
  const instanceId = coreInstanceIdByComponentId.get(componentId);
  return instanceId ? { instanceId, pinId: resolvedPinId } : undefined;
}

let coreMutationQueue: Promise<unknown> = Promise.resolve();

/** Serializador único para qualquer mutação do Core que leia/escreva `coreInstanceIdByComponentId`
 * ou altere o grafo elétrico. EX-E: rebuild completo, sync por snapshot e pushes incrementais agora
 * entram na mesma fila; nenhuma chamada incremental pode intercalar com `removeComponent`/`addComponent`
 * de um rebuild em andamento. */
export function enqueueCoreMutation<T>(operation: () => Promise<T> | T): Promise<T> {
  const queued = coreMutationQueue
    .catch(() => undefined)
    .then(operation);
  coreMutationQueue = queued.then(
    () => undefined,
    () => undefined
  );
  return queued;
}

/** Aplica as propriedades exportadas guardadas NA INSTÂNCIA (`@interno.prop`, ver
 * `childPropertyOverrides.ts`) aos componentes internos do subcircuito recém-criado no Core. */
async function applyChildPropertyOverridesToCore(coreInstanceId: string, properties: Record<string, unknown>): Promise<void> {
  if (!state.coreClient) return;
  for (const override of childPropertyOverrides(properties)) {
    try {
      await state.coreClient.setSubcircuitChildProperty(coreInstanceId, override.innerComponentId, override.name, override.value);
    } catch (err) {
      reportCoreWarning(`aplicar "${override.innerComponentId}.${override.name}" da instância`, err);
    }
  }
}

/** Cria a instância no Core e só resolve depois que o id da instância foi registrado. Chamadores que
 * não dependem da ordem podem continuar usando `void pushComponentToCore(...)`; fluxos que inserem
 * fios na mesma transação devem aguardar isto antes de chamar `pushWireToCore`. */
async function pushComponentToCoreNow(
  componentId: string,
  typeId: string,
  properties: Record<string, unknown>,
  pins: Array<{ id: string; x: number; y: number }>
): Promise<boolean> {
  if (!state.coreClient || !shouldSyncComponentToCore(typeId)) return false;
  try {
    const model = state.schematicState.components.find((component) => component.id === componentId);
    const runtimeProperties = Object.fromEntries(
      Object.entries(withoutChildPropertyOverrides(properties)).filter(([name]) => !name.startsWith("__ui_"))
    );
    // `fpga` resolvido FRESCO a cada push -- toolchain (ghdlBinary/vpiModulePath/cacheRootDir)
    // nunca é persistido, sempre lido de `lasecsimul.fpga.*`/caminho vendorizado do VPI (mesma
    // disciplina do QEMU, ver `mcuCommands.ts::resolveDefaultQemuBinaryPath`); sources/top/
    // standard/ports vêm de `model.fpga` (componente já presente no estado -- o bloco programável
    // só é criado pela paleta normal de Digital -> GHDL, que já insere o componente em
    // `state.schematicState.components` antes de chamar isto).
    const fpgaConfig = model?.fpga;
    const fpgaPayload = typeId === "digital.generic_fpga" && fpgaConfig
      ? { ...fpgaConfig, ...resolveFpgaToolchainConfig() }
      : undefined;
    const response = await state.coreClient.addComponent(
      typeId, runtimeProperties, pins, componentId, model?.label ? [model.label] : [], fpgaPayload
    );
    registerCoreIdsForComponent(componentId, typeId, response);
    await applyChildPropertyOverridesToCore(response.instanceId, properties);
    if (typeId === "plc.instance") await publishConfiguredPlcArtifact(model, response.instanceId);
    if (typeId === TUNNEL_TYPE_ID) {
      const name = String(properties.name ?? "");
      if (name) await state.coreClient.setTunnelName(response.instanceId, pins[0]?.id ?? "pin", "", name);
    }
    return true;
  } catch (err) {
    reportCoreMutationFailure(`criar "${typeId}"`, err);
    return false;
  }
}

export function pushComponentToCore(
  componentId: string,
  typeId: string,
  properties: Record<string, unknown>,
  pins: Array<{ id: string; x: number; y: number }>
): Promise<boolean> {
  return enqueueCoreMutation(() => pushComponentToCoreNow(componentId, typeId, properties, pins));
}

async function pushWireToCoreNow(wire: WebviewWireModel): Promise<boolean> {
  if (!state.coreClient) return false;
  const a = resolveWireEndpoint(endpointId(wire.from), endpointPinId(wire.from));
  const b = resolveWireEndpoint(endpointId(wire.to), endpointPinId(wire.to));
  if (!a || !b) return false; // um dos lados não existe no Core (typeId não suportado ou ainda não resolvido)
  try {
    await state.coreClient.connectWire(a.instanceId, a.pinId, b.instanceId, b.pinId);
    return true;
  } catch (err) {
    reportCoreMutationFailure("conectar fio", err);
    return false;
  }
}

export function pushWireToCore(wire: WebviewWireModel): Promise<boolean> {
  return enqueueCoreMutation(() => pushWireToCoreNow(wire));
}

/** Nunca deixa uma falha (inclusive `topology_revision_conflict`, ver `CoreClient.wireTopologyRevision`)
 * escapar como exceção -- todo chamador (edição interativa, diff de snapshot, remoção com cascata)
 * trata `false` do mesmo jeito: cai pro `queueCoreRebuild()` de sempre, nunca deixa o Core divergir
 * silenciosamente do que a tela mostra. */
export function pushWireTopologyTransaction(operations: Array<{ kind: "connect" | "disconnect"; wire: WebviewWireModel }>): Promise<boolean> {
  return enqueueCoreMutation(async () => {
    if (!state.coreClient) return false;
    if (operations.length === 0) return true;
    const resolved = operations.map(({ kind, wire }) => {
      const a = resolveWireEndpoint(endpointId(wire.from), endpointPinId(wire.from));
      const b = resolveWireEndpoint(endpointId(wire.to), endpointPinId(wire.to));
      if (!a || !b) return undefined;
      return { kind, from: { componentId: a.instanceId, pinId: a.pinId }, to: { componentId: b.instanceId, pinId: b.pinId } };
    });
    if (resolved.some((operation) => operation === undefined)) return false;
    try {
      await state.coreClient.applyWireTopologyTransaction(resolved as Array<{
        kind: "connect" | "disconnect";
        from: { componentId: string; pinId: string };
        to: { componentId: string; pinId: string };
      }>);
      return true;
    } catch (err) {
      reportCoreMutationFailure("aplicar transação de fio", err);
      return false;
    }
  });
}

/** Inverso de `pushWireToCore` (EX-6.1/EX-6.2) -- remove só ESTE fio via `disconnectWire` (IPC
 * incremental), nunca reconstrói o circuito inteiro. Sem isto, apagar N fios selecionados
 * (`deleteSelectedItems` com seleção múltipla manda um `requestRemoveWire` por fio) disparava N
 * `queueCoreRebuild()` sequenciais -- cada um recriando TODOS os componentes/fios do zero (ver
 * EX-6.3, que já coalesce chamadas concorrentes, mas não evita o trabalho de reconstruir tudo
 * quando SÓ um fio precisava sumir). Cai pro rebuild completo de sempre (fallback seguro, nunca
 * deixa o fio "preso" no Core) se algum dos dois lados ainda não tem instância resolvida (ex: bloco
 * de subcircuito não localizado) -- mesmo espírito do `if (!coreA || !coreB) return` acima. */
export function pushRemoveWireToCore(wire: WebviewWireModel | undefined): void {
  if (!wire) return;
  void enqueueCoreMutation(async () => {
    if (!state.coreClient) return;
    const a = resolveWireEndpoint(endpointId(wire.from), endpointPinId(wire.from));
    const b = resolveWireEndpoint(endpointId(wire.to), endpointPinId(wire.to));
    if (!a || !b) {
      await rebuildCoreFromSchematicStateNow();
      return;
    }
    try {
      await state.coreClient.disconnectWire(a.instanceId, a.pinId, b.instanceId, b.pinId);
    } catch (err) {
      reportCoreMutationFailure("remover fio", err);
    }
  });
}

export function isUiOnlyRuntimeProperty(component: WebviewComponentModel | undefined, name: string): boolean {
  if (name.startsWith("__ui_")) return true;
  // "Modo Placa" da instância (overlay no circuito principal) -- sem PropertyDescriptor no Core,
  // só controla renderização/interação na Webview (ver `toggleInstanceBoardMode`).
  if (name === "boardModeEnabled") return true;
  if (!component || (name !== "firmwarePath" && name !== "qemuBinaryOverride")) return false;
  const catalogEntry = state.schematicState.catalog.find((entry) => entry.typeId === component.typeId);
  return catalogEntry?.mcuHost === true;
}

export function pushPropertyToCore(componentId: string, name: string, value: string | number | boolean): void {
  void enqueueCoreMutation(async () => {
    if (!state.coreClient) return;
    const component = state.schematicState.components.find((entry) => entry.id === componentId);
    if (isUiOnlyRuntimeProperty(component, name)) return;
    const coreId = coreInstanceIdByComponentId.get(componentId);
    if (!coreId) return;
    const child = parseChildPropertyKey(name);
    if (child) {
      try {
        await state.coreClient.setSubcircuitChildProperty(coreId, child.innerComponentId, child.name, value);
      } catch (err) {
        reportCoreWarning(`atualizar "${child.innerComponentId}.${child.name}"`, err);
      }
      return;
    }
    try {
      const { requiresRestart } = await state.coreClient.setProperty(coreId, name, value);
      if (requiresRestart) {
        vscode.window.showInformationMessage(
          `LasecSimul: a propriedade "${name}" só terá efeito completo depois que o componente for recriado.`
        );
      }
    } catch (err) {
      reportCoreWarning(`atualizar propriedade "${name}"`, err);
    }
  });
}

interface PendingPropertyPreview {
  componentId: string;
  name: string;
  value: string | number | boolean;
}

const pendingPropertyPreviews = new Map<string, PendingPropertyPreview>();
const activePropertyPreviewDrains = new Set<string>();

/**
 * Aplica propriedades interativas ao Core sem modificar o documento do host. Eventos pointermove
 * podem chegar mais rápido que o IPC nativo; por isso cada componente/propriedade mantém somente o
 * valor mais recente enquanto uma escrita está em andamento. O commit persistente continua usando
 * `pushPropertyToCore` depois do pointerup e entra na mesma fila, portanto nunca é ultrapassado por
 * uma pré-visualização antiga.
 */
export function previewPropertyInCore(componentId: string, name: string, value: string | number | boolean): void {
  const key = `${componentId}\u0000${name}`;
  pendingPropertyPreviews.set(key, { componentId, name, value });
  if (activePropertyPreviewDrains.has(key)) return;
  activePropertyPreviewDrains.add(key);
  void enqueueCoreMutation(async () => {
    try {
      while (true) {
        const preview = pendingPropertyPreviews.get(key);
        if (!preview) break;
        pendingPropertyPreviews.delete(key);
        if (!state.coreClient) continue;
        const component = state.schematicState.components.find((entry) => entry.id === preview.componentId);
        if (isUiOnlyRuntimeProperty(component, preview.name)) continue;
        const coreId = coreInstanceIdByComponentId.get(preview.componentId);
        if (!coreId) continue;
        try {
          const child = parseChildPropertyKey(preview.name);
          if (child) await state.coreClient.setSubcircuitChildProperty(coreId, child.innerComponentId, child.name, preview.value);
          else await state.coreClient.setProperty(coreId, preview.name, preview.value);
        } catch (err) {
          reportCoreWarning(`pré-visualizar propriedade "${preview.name}"`, err);
        }
      }
    } finally {
      activePropertyPreviewDrains.delete(key);
    }
  });
}

export function pushRemoveToCore(componentId: string): void {
  const coreId = coreInstanceIdByComponentId.get(componentId);
  if (!coreId) return;
  mcuTargetCoreIdByComponentId.delete(componentId);
  void enqueueCoreMutation(async () => {
    if (!state.coreClient) return;
    try {
      await state.coreClient.removeComponent(coreId);
    } catch (err) {
      reportCoreMutationFailure("remover componente", err);
    }
  });
}

export function pushTunnelNameToCore(componentId: string, pinId: string, oldName: string, newName: string): void {
  void enqueueCoreMutation(async () => {
    if (!state.coreClient) return;
    const coreId = coreInstanceIdByComponentId.get(componentId);
    if (!coreId) return;
    try {
      await state.coreClient.setTunnelName(coreId, pinId, oldName, newName);
    } catch (err) {
      reportCoreMutationFailure("renomear túnel", err);
    }
  });
}

/** Lookup único de catálogo por typeId -- usado pelos 3 decodificadores genéricos abaixo (ABI v2,
 * .spec/archive/legacy-v2/lasecsimul-native-devices.spec) pra consultar `readoutFormat` sem repetir
 * `state.schematicState.catalog.find(...)` em cada um. */
export function findCatalogEntry(typeId: string): WebviewComponentCatalogEntry | undefined {
  return state.schematicState.catalog.find((entry) => entry.typeId === typeId);
}

/** Decodifica `getComponentState()` SEM checar typeId quando o catálogo já declara
 * `readoutFormat` (ABI v2) -- mesmo formato binário de sempre (scalar = 1 double; channelHistory =
 * N doubles + contagem + histórico; bitmaskHistory = bitmask + contagem + histórico), só que a
 * FORMA vem do Core, não de um `if (typeId)` aqui. Fallback pros typeIds que ainda não declararam
 * (catálogo não carregou do Core ainda) preserva o comportamento de sempre, nunca quebra. */
export function decodeComponentReadout(typeId: string, state: Buffer): ComponentReadoutValue | undefined {
  const readoutFormat = findCatalogEntry(typeId)?.readoutFormat;
  if (readoutFormat?.kind === "scalar") {
    return state.length >= 8 ? state.readDoubleLE(0) : undefined;
  }
  if (readoutFormat?.kind === "channelHistory") {
    if (state.length < readoutFormat.channels * 8) return undefined;
    return Array.from({ length: readoutFormat.channels }, (_, channel) => state.readDoubleLE(channel * 8));
  }
  if (readoutFormat?.kind === "bitmaskHistory") {
    return state.length >= 4 ? state.readUInt32LE(0) : undefined;
  }
  if (readoutFormat?.kind === "vectorHistory") {
    // O prefixo de compatibilidade é deliberado: mantém o símbolo compacto e projetos/clients V1
    // operacionais enquanto o popup consome o payload vetorial completo abaixo.
    return state.length >= 4 ? state.readUInt32LE(0) : undefined;
  }
  // Fallback legado -- typeId sem readoutFormat no catálogo ainda.
  if (
    typeId === "instruments.voltmeter" ||
    typeId === "meters.probe" ||
    typeId === "meters.ampmeter" ||
    typeId === "meters.freqmeter"
  ) {
    return state.length >= 8 ? state.readDoubleLE(0) : undefined;
  }
  if (typeId === "meters.oscope") {
    if (state.length < 32) return undefined;
    return [0, 1, 2, 3].map((channel) => state.readDoubleLE(channel * 8));
  }
  if (typeId === "meters.logic_analyzer") {
    return state.length >= 4 ? state.readUInt32LE(0) : undefined;
  }
  return undefined;
}

/** Decodifica o histórico REAL (tempo simulado, ver doc de `Oscope.hpp`/`LogicAnalyzer.hpp`) do
 * mesmo `getComponentState()` que `decodeComponentReadout` já usa pra última leitura -- formato:
 * channelHistory = [0..N*8) N doubles + [N*8..N*8+4) uint32 contagem + histórico CHANNEL-MAJOR,
 * cada amostra {uint64 timestampNs, double value}; bitmaskHistory = [0..4) uint32 + [4..8) uint32
 * contagem + histórico {uint64 timestampNs, uint32 bitmask}. `readoutFormat.channels` (ABI v2)
 * substitui o `4`/`8` hardcoded de antes -- espelha EXATAMENTE o `getState()` de cada classe, mudar
 * um lado sem o outro quebra silenciosamente (offsets batem por construção, não por validação em
 * runtime). Fallback legado preserva o comportamento de sempre pra typeId sem readoutFormat. */
export function decodeInstrumentHistory(typeId: string, state: Buffer): InstrumentHistoryPayload["oscope"] | InstrumentHistoryPayload["logic"] | undefined {
  const readoutFormat = findCatalogEntry(typeId)?.readoutFormat;
  if (readoutFormat?.kind === "channelHistory") {
    const headerBytes = readoutFormat.channels * 8;
    if (state.length < headerBytes + 4) return undefined;
    const sampleCount = state.readUInt32LE(headerBytes);
    const channels: Array<{ timestampsNs: number[]; values: number[] }> = [];
    let offset = headerBytes + 4;
    for (let channel = 0; channel < readoutFormat.channels; channel++) {
      const timestampsNs: number[] = [];
      const values: number[] = [];
      for (let i = 0; i < sampleCount; i++) {
        timestampsNs.push(Number(state.readBigUInt64LE(offset)));
        values.push(state.readDoubleLE(offset + 8));
        offset += 16;
      }
      channels.push({ timestampsNs, values });
    }
    return { channels };
  }
  if (readoutFormat?.kind === "bitmaskHistory") {
    if (state.length < 8) return undefined;
    const sampleCount = state.readUInt32LE(4);
    const timestampsNs: number[] = [];
    const masks: number[] = [];
    let offset = 8;
    for (let i = 0; i < sampleCount; i++) {
      timestampsNs.push(Number(state.readBigUInt64LE(offset)));
      masks.push(state.readUInt32LE(offset + 8));
      offset += 12;
    }
    return legacyMasksToVectorHistory(timestampsNs, masks, readoutFormat.channels);
  }
  if (readoutFormat?.kind === "vectorHistory") {
    // LA V2: latest legacy mask, magic/version/count, descritores variáveis e amostras uint64.
    // Todos os acessos são precedidos por bounds checks: estado vindo de plugin/Core incompatível
    // falha fechado em vez de deslocar offsets e fabricar canais.
    const magic = 0x3256414c;
    if (state.length < 12 || state.readUInt32LE(4) !== magic || state.readUInt16LE(8) !== 2) return undefined;
    const channelCount = state.readUInt16LE(10);
    if (channelCount > 32) return undefined;
    let offset = 12;
    const channels: NonNullable<InstrumentHistoryPayload["logic"]>["channels"] = [];
    const readU16 = (): number | undefined => {
      if (offset + 2 > state.length) return undefined;
      const value = state.readUInt16LE(offset); offset += 2; return value;
    };
    for (let channel = 0; channel < channelCount; channel++) {
      const idLength = readU16();
      const labelLength = readU16();
      const sourceLength = readU16();
      const width = readU16();
      const msb = readU16();
      const lsb = readU16();
      if ([idLength, labelLength, sourceLength, width, msb, lsb].some((v) => v === undefined) || offset + 2 > state.length) return undefined;
      const kindByte = state.readUInt8(offset); offset += 2; // kind + reserved
      const textBytes = idLength! + labelLength! + sourceLength!;
      if (offset + textBytes > state.length || width! < 1 || width! > 64) return undefined;
      const channelId = state.toString("utf8", offset, offset + idLength!); offset += idLength!;
      const label = state.toString("utf8", offset, offset + labelLength!); offset += labelLength!;
      const source = state.toString("utf8", offset, offset + sourceLength!); offset += sourceLength!;
      channels.push({
        channelId, label, source, width: width!, msb: msb!, lsb: lsb!,
        kind: kindByte === 0 ? "analog" : kindByte === 1 ? "digital" : "unsigned",
      });
    }
    if (offset + 4 > state.length) return undefined;
    const sampleCount = state.readUInt32LE(offset); offset += 4;
    const packedWidths = channels.map((channel) => Math.max(1, Math.ceil(channel.width / 8)));
    const bytesPerSample = 8 + packedWidths.reduce((sum, width) => sum + width, 0);
    if (sampleCount > 1_000_000 || offset + sampleCount * bytesPerSample > state.length) return undefined;
    const timestampsNs: number[] = [];
    const values: string[][] = [];
    for (let sample = 0; sample < sampleCount; sample++) {
      timestampsNs.push(Number(state.readBigUInt64LE(offset))); offset += 8;
      const row: string[] = [];
      for (let channel = 0; channel < channelCount; channel++) {
        let value = 0n;
        for (let byte = 0; byte < packedWidths[channel]!; byte++) value |= BigInt(state.readUInt8(offset++)) << BigInt(byte * 8);
        row.push(value.toString(10));
      }
      values.push(row);
    }
    return { formatVersion: 2, channels, timestampsNs, values };
  }
  // Fallback legado -- typeId sem readoutFormat no catálogo ainda.
  if (typeId === "meters.oscope") {
    if (state.length < 36) return undefined;
    const sampleCount = state.readUInt32LE(32);
    const channels: Array<{ timestampsNs: number[]; values: number[] }> = [];
    let offset = 36;
    for (let channel = 0; channel < 4; channel++) {
      const timestampsNs: number[] = [];
      const values: number[] = [];
      for (let i = 0; i < sampleCount; i++) {
        timestampsNs.push(Number(state.readBigUInt64LE(offset)));
        values.push(state.readDoubleLE(offset + 8));
        offset += 16;
      }
      channels.push({ timestampsNs, values });
    }
    return { channels };
  }
  if (typeId === "meters.logic_analyzer") {
    if (state.length < 8) return undefined;
    const sampleCount = state.readUInt32LE(4);
    const timestampsNs: number[] = [];
    const masks: number[] = [];
    let offset = 8;
    for (let i = 0; i < sampleCount; i++) {
      timestampsNs.push(Number(state.readBigUInt64LE(offset)));
      masks.push(state.readUInt32LE(offset + 8));
      offset += 12;
    }
    return legacyMasksToVectorHistory(timestampsNs, masks, 8);
  }
  return undefined;
}

export function legacyMasksToVectorHistory(timestampsNs: number[], masks: number[], width = 8): NonNullable<InstrumentHistoryPayload["logic"]> {
  const safeWidth = Math.max(1, Math.min(32, Math.trunc(width)));
  return {
    formatVersion: 2,
    channels: Array.from({ length: safeWidth }, (_, index) => ({
      channelId: `D${index}`,
      label: `D${index}`,
      source: `@self.${index + 1}`,
      kind: "digital" as const,
      width: 1,
      msb: 0,
      lsb: 0,
    })),
    timestampsNs: [...timestampsNs],
    values: masks.map((mask) => Array.from({ length: safeWidth }, (_, bit) => String((mask >>> bit) & 1))),
  };
}

const instrumentHistoryRequestsInFlight = new Set<string>();

function deliverInstrumentHistory(payload: InstrumentHistoryPayload): void {
  if (ElectricalInstrumentPanel.has(payload.componentId)) ElectricalInstrumentPanel.update(payload);
  state.schematicPanel?.postMessage({ version: 1, type: "instrumentHistory", ...payload });
}

/** Histórico real de um instrumento, para a tela pequena no canvas (`origin: "webview"`) e para a
 * janela "Expande" (`origin: "panel"`). Igual ao SimulIDE, as duas telas mostram o mesmo buffer:
 * com a janela aberta só ela pede (no ritmo dela, e a pausa dela congela as duas) e cada lote vai para
 * as duas; fechada, a tela pequena pede o seu. Os dois lados juntam lotes sem repetir amostra
 * (`mergeScopeHistory`), então pedidos cruzados nunca duplicam pontos. */
export async function sendInstrumentHistory(componentId: string, sinceNs?: number, origin: "webview" | "panel" = "webview"): Promise<void> {
  if (!state.coreClient || !state.schematicPanel) return;
  if (origin === "webview" && ElectricalInstrumentPanel.has(componentId)) return;
  // A Webview pede histórico a cada frame enquanto o popup está aberto. Se o snapshot anterior
  // ainda está atravessando Core -> Extension -> Webview, o próximo pedido seria redundante e
  // faria a fila crescer sem limite sob carga.
  if (instrumentHistoryRequestsInFlight.has(componentId)) return;
  const component = state.schematicState.components.find((entry) => entry.id === componentId);
  if (!component) return;
  const coreId = coreInstanceIdByComponentId.get(componentId);
  if (!coreId) return;
  instrumentHistoryRequestsInFlight.add(componentId);
  try {
    const readoutFormat = findCatalogEntry(component.typeId)?.readoutFormat;
    // Janela do Oscope por deltas: com o último instante que a Webview já tem, o Core manda só o que é
    // novo (antes: até 4 × 512 amostras em hex a cada quadro). Relógio que voltou = histórico inteiro.
    if (sinceNs !== undefined && readoutFormat?.kind === "channelHistory") {
      const delta = await state.coreClient.getComponentHistorySince(coreId, readoutFormat.channels, sinceNs);
      if (delta.filtered && (delta.latestNs === undefined || delta.latestNs >= sinceNs)) {
        const channels = decodeInstrumentHistory(component.typeId, delta.state);
        if (channels) {
          const payload: InstrumentHistoryPayload = { componentId, append: true, oscope: channels as InstrumentHistoryPayload["oscope"] };
          deliverInstrumentHistory(payload);
        }
        return;
      }
    }
    const coreState = await state.coreClient.getComponentState(coreId);
    const decoded = decodeInstrumentHistory(component.typeId, coreState);
    if (!decoded) return;
    // `readoutFormat.kind` (ABI v2) diz qual dos 2 formatos `decoded` tem -- `channelHistory` é
    // sempre o payload "oscope" (N canais analógicos), `bitmaskHistory` sempre "logic" (1 palavra
    // digital). Fallback legado (mesmos 2 typeIds do fallback de `decodeInstrumentHistory` acima)
    // cobre o catálogo ainda não ter chegado do Core.
    const isChannelHistory = readoutFormat ? readoutFormat.kind === "channelHistory" : component.typeId === "meters.oscope";
    const payload: InstrumentHistoryPayload = isChannelHistory
      ? { componentId, oscope: decoded as InstrumentHistoryPayload["oscope"] }
      : { componentId, logic: decoded as InstrumentHistoryPayload["logic"] };
    deliverInstrumentHistory(payload);
  } catch {
    // instância ainda não assentou ou foi removida -- ignora, a próxima tentativa (popup ainda aberto) cobre
  } finally {
    instrumentHistoryRequestsInFlight.delete(componentId);
  }
}

export function isReadableInstrument(typeId: string): boolean {
  if (findCatalogEntry(typeId)?.readoutFormat) return true;
  // Fallback legado -- typeId sem readoutFormat no catálogo ainda.
  return (
    typeId === "instruments.voltmeter" ||
    typeId === "meters.probe" ||
    typeId === "meters.ampmeter" ||
    typeId === "meters.freqmeter" ||
    typeId === "meters.oscope" ||
    typeId === "meters.logic_analyzer"
  );
}

function clearTelemetrySnapshotsForDisconnect(): void {
  clearSimulationSpeed();
  postRuntime({ version: 1, type: "componentReadout", readoutsByComponentId: {}, transportStatus: "disconnected" });
  postRuntime({ version: 1, type: "componentVisualState", statesByComponentId: {} });
  postRuntime({ version: 1, type: "boardOverlayReadouts", readoutsByKey: {}, visualStatesByKey: {}, transportStatus: "disconnected" });
  postRuntime({ version: 1, type: "wireVoltages", voltagesByWireId: {}, clear: true });
  postRuntime({ version: 1, type: "simulationRate", rate: undefined });
  postRuntime({ version: 1, type: "mcuRealTimeRatio", rate: undefined });
}

/** Lê o estado de cada "instruments.voltmeter" no projeto e manda pra Webview — único instrumento
 * com leitura via Webview hoje (ver .spec/archive/legacy-v2/lasecsimul.spec sobre instrumentos como plugin ABI).
 * Generaliza naturalmente pra outros: basta interpretar getComponentState() conforme o typeId. */
export async function pollInstrumentReadouts(expectedGeneration?: number): Promise<void> {
  if (!state.coreClient || !hasRuntimeSink()) return;
  const instruments = state.schematicState.components.filter((component) => isReadableInstrument(component.typeId));
  if (instruments.length === 0) return;

  const readoutsByComponentId: Record<string, ComponentReadoutValue> = {};
  const stateItems = instruments.flatMap((component) => {
    const instanceId = coreInstanceIdByComponentId.get(component.id);
    return instanceId ? [{ key: component.id, instanceId }] : [];
  });
  let batchedStates: Record<string, Buffer>;
  try {
    batchedStates = await state.coreClient.getComponentStates(stateItems);
  } catch {
    // A failed batch must invalidate the previous snapshot. Leaving it in the Webview would make
    // bound graphics display an old value indefinitely while the simulator is unreachable.
    if (expectedGeneration !== undefined && expectedGeneration !== telemetryGeneration) return;
    clearTelemetrySnapshotsForDisconnect();
    return;
  }
  for (const component of instruments) {
    const coreState = batchedStates[component.id];
    if (!coreState) continue;
    try {
      const readout = decodeComponentReadout(component.typeId, coreState);
      if (readout !== undefined) readoutsByComponentId[component.id] = readout;
    } catch {
      // instância ainda não assentou ou foi removida nesse meio tempo -- ignora neste tick, tenta de novo no próximo
    }
  }
  if (expectedGeneration !== undefined && expectedGeneration !== telemetryGeneration) return;
  postRuntime({ version: 1, type: "componentReadout", readoutsByComponentId, transportStatus: "connected" });
}

/** Amostras da sintonia PID a partir de UM frame de telemetria: o intervalo entre amostras vem do
 * tempo SIMULADO do frame (`sampleTimestampNs`), nunca do relógio de parede da Extension. */
export function publishPidSamples(readoutsByComponentId: Record<string, ComponentReadoutValue>, sampleTimestampNs: number): void {
  const scalarValue = (id: string | undefined): number | undefined => {
    if (!id) return undefined;
    const value = readoutsByComponentId[id];
    return typeof value === "number" && Number.isFinite(value) ? value : undefined;
  };
  const sourceForInput = (componentId: string, pinId: string): string | undefined => {
    for (const wire of state.schematicState.topology.conductors) {
      const fromIsTarget = wire.from.kind === "port" && wire.from.componentId === componentId && wire.from.pinId === pinId;
      const toIsTarget = wire.to.kind === "port" && wire.to.componentId === componentId && wire.to.pinId === pinId;
      const source = fromIsTarget ? wire.to : toIsTarget ? wire.from : undefined;
      if (source?.kind === "port") return source.componentId;
    }
    return undefined;
  };
  const componentById = new Map(state.schematicState.components.map((component) => [component.id, component]));
  for (const pid of state.schematicState.components.filter((component) => component.typeId === "control.pid" || component.typeId === "control.pid_station")) {
    const spSourceId = sourceForInput(pid.id, "sp");
    const pvSourceId = sourceForInput(pid.id, "pv");
    const amSourceId = pid.typeId === "control.pid_station" ? sourceForInput(pid.id, "am") : undefined;
    const lrSourceId = pid.typeId === "control.pid_station" ? sourceForInput(pid.id, "lr") : undefined;
    const amValue = scalarValue(amSourceId);
    const lrValue = scalarValue(lrSourceId);
    // Paridade com pid_dialog.jsp: A/M 1=Auto e L/R 1=Local.
    const localMode = lrValue === undefined ? pid.properties.localMode === true : lrValue >= 0.5;
    const manual = amValue === undefined ? pid.properties.manual === true : amValue < 0.5;
    const sp = localMode ? Number(pid.properties.localSetpoint ?? 0) : scalarValue(spSourceId);
    const pv = scalarValue(pvSourceId);
    const mv = scalarValue(pid.id);
    PidTuningPanel.updateSample(pid.id, {
      ...(Number.isFinite(sp) ? { sp } : {}),
      ...(pv !== undefined ? { pv } : {}),
      ...(mv !== undefined ? { mv } : {}),
      manual,
      localMode,
      ...(spSourceId && componentById.get(spSourceId)?.typeId === "control.constant" ? { setpointSourceId: spSourceId } : {}),
    }, sampleTimestampNs);
  }
}

/** Atualiza qualquer package que declare `runtimeState`, sem conhecer SSD1306, TFT, servo ou outro
 * typeId. O manifesto decide como os bytes serão projetados; o host apenas transporta o blob em
 * base64 e mantém uma única chamada batelada ao Core. */
export async function pollComponentVisualStates(expectedGeneration?: number): Promise<void> {
  if (!state.coreClient || !hasRuntimeSink()) return;
  const components = state.schematicState.components.filter((component) => {
    const entry = findCatalogEntry(component.typeId);
    return Boolean(entry?.package?.runtimeState || entry?.boardPackage?.runtimeState);
  });
  if (components.length === 0) return;
  const items = components.flatMap((component) => {
    const instanceId = coreInstanceIdByComponentId.get(component.id);
    return instanceId ? [{ key: component.id, instanceId }] : [];
  });
  if (items.length === 0) return;
  let states: Record<string, Buffer>;
  try {
    states = await state.coreClient.getComponentStates(items);
  } catch {
    return;
  }
  if (expectedGeneration !== undefined && expectedGeneration !== telemetryGeneration) return;
  const statesByComponentId = Object.fromEntries(
    Object.entries(states).map(([componentId, bytes]) => [componentId, bytes.toString("base64")])
  );
  postRuntime({ version: 1, type: "componentVisualState", statesByComponentId });
}

/** Quais componentes internos de um `.lssubcircuit` são expostos e possuem leitura ou estado visual
 * (candidatos a acender de verdade no overlay de Modo Placa) -- cacheado por `sourceId` pra não bater
 * disco (`gatherInternalComponentSnapshots` lê o arquivo JSON inteiro) a cada tick de telemetria
 * (~50 ms com o padrão de 20 Hz enquanto rodando). Igual a `boardOverlayDataByComponentId` do lado Webview: a lista de
 * expostos é conceito de EDIÇÃO do subcircuito, não muda durante uma simulação rodando. */
const boardOverlayExposedItemsBySourceId = new Map<string, InternalComponentSnapshot[]>();

function exposedReadableItemsForSource(sourceId: string): InternalComponentSnapshot[] {
  let cached = boardOverlayExposedItemsBySourceId.get(sourceId);
  if (!cached) {
    const items = gatherInternalComponentSnapshots(sourceId) ?? [];
    // Um elemento gráfico de supervisório (`graphics.*`) NUNCA tem leitura própria -- ele projeta a
    // de outro componente interno (`bindSource`, normalmente uma sonda do processo, que não é
    // exposta no símbolo). Sem incluir essas fontes aqui, a tela de processo desenhada sobre a
    // instância ficaria congelada no valor estático enquanto a simulação roda.
    const bindingSources = new Set(
      items
        .filter((item) => item.exposed && item.typeId.startsWith("graphics."))
        .flatMap((item) => ["bindSource", "bindSourceB", "bindSourceC"]
          .map((property) => item.properties?.[property]))
        .filter((value): value is string => typeof value === "string" && value.length > 0)
    );
    cached = items.filter((item) => {
      const entry = findCatalogEntry(item.typeId);
      const hasVisualState = Boolean(entry?.package?.runtimeState || entry?.boardPackage?.runtimeState);
      return (isReadableInstrument(item.typeId) || hasVisualState)
        && ((item.exposed && item.graphical) || bindingSources.has(item.id));
    });
    boardOverlayExposedItemsBySourceId.set(sourceId, cached);
  }
  return cached;
}

/** Todos os internos com leitura ou estado visual (sem o filtro de exposição): candidatos a serem lidos
 * quando um Faceplate ou uma Tela HMI os liga. */
const readableItemsBySourceId = new Map<string, InternalComponentSnapshot[]>();

function readableItemsForSource(sourceId: string): InternalComponentSnapshot[] {
  let cached = readableItemsBySourceId.get(sourceId);
  if (!cached) {
    cached = (gatherInternalComponentSnapshots(sourceId) ?? []).filter((item) => {
      const entry = findCatalogEntry(item.typeId);
      return isReadableInstrument(item.typeId) || Boolean(entry?.package?.runtimeState || entry?.boardPackage?.runtimeState);
    });
    readableItemsBySourceId.set(sourceId, cached);
  }
  return cached;
}

/** Internos ligados por id no Faceplate da definição e por caminho `<instância>:<interno>` nas Telas HMI
 * (docs/62 §9–10): lidos da instância real, nunca copiados. Refeito quando um documento visual muda. */
const boundChildIdsByOuter = new Map<string, Set<string>>();
onScreenChanged(() => boundChildIdsByOuter.clear());

function boundChildIds(outerId: string, sourceId: string): Set<string> {
  const key = `${outerId}|${sourceId}`;
  let cached = boundChildIdsByOuter.get(key);
  if (cached) return cached;
  cached = new Set<string>();
  const sources = (properties: Record<string, unknown> | undefined): string[] => ["bindSource", "bindSourceB", "bindSourceC"]
    .map((name) => properties?.[name]).filter((value): value is string => typeof value === "string" && value.length > 0);
  const subsystemTypeId = typeIdFromSubsystemSourceId(sourceId);
  const faceplate = subsystemTypeId ? getScreen(faceplateDocumentId(subsystemTypeId)) : undefined;
  for (const element of faceplate?.pages.flatMap((page) => page.elements) ?? []) {
    for (const source of sources(element.properties)) if (!source.includes(":")) cached.add(source);
  }
  const prefix = `${outerId}:`;
  for (const element of listScreens().flatMap((doc) => doc.pages.flatMap((page) => page.elements))) {
    for (const source of sources(element.properties)) if (source.startsWith(prefix)) cached.add(source.slice(prefix.length));
  }
  boundChildIdsByOuter.set(key, cached);
  return cached;
}

/** O que se lê de UMA instância: os internos expostos (overlay do símbolo) mais os ligados por Faceplate e Telas. */
function instanceReadableItems(outerId: string, sourceId: string): InternalComponentSnapshot[] {
  const exposed = exposedReadableItemsForSource(sourceId);
  const bound = boundChildIds(outerId, sourceId);
  if (bound.size === 0) return exposed;
  const seen = new Set(exposed.map((item) => item.id));
  return [...exposed, ...readableItemsForSource(sourceId).filter((item) => bound.has(item.id) && !seen.has(item.id))];
}

/** `${outerCoreId}:${innerLocalId}` -> `componentIndex` real do Core, resolvido via
 * `getSubcircuitChildInstanceId` (1 IPC roundtrip) -- cacheado pra sempre DENTRO da mesma corrida de
 * simulação. Chave inclui `outerCoreId` (não só o `componentId` da Webview) de propósito: um novo
 * `run()` sempre gera `coreInstanceIdByComponentId` novo (ver `stopVoltageReadoutPolling`/rebuild em
 * `syncProjectToCore`), então entradas de uma corrida anterior nunca colidem nem precisam de limpeza
 * própria -- só ficam órfãs e inofensivas até o `.clear()` explícito em `stopVoltageReadoutPolling`. */
const boardOverlayChildCoreIdCache = new Map<string, string>();

/** Leitura AO VIVO (corrente/etc) de componentes internos expostos e graficamente visíveis no
 * overlay de Modo Placa de QUALQUER instância de subcircuito colocada no circuito principal --
 * `boardOverlayData`/`gatherInternalComponentSnapshots` só trazem `properties` ESTÁTICAS do arquivo,
 * nunca isto (fix "LED onboard não acende quando exposto no símbolo", 2026-07-18: o LED acendia
 * dentro do modo de edição do subcircuito, que usa `runtimeSymbolProperties` normalmente, mas o
 * overlay do circuito PRINCIPAL nunca tinha telemetria nenhuma). Mesmo padrão de
 * `pollInstrumentReadouts`: resolve instanceId (aqui via `getSubcircuitChildInstanceId`, cacheado),
 * batch `getComponentStates`, decodifica com `decodeComponentReadout` (mesmo `readoutFormat` ABI v2). */
export async function pollBoardOverlayReadouts(expectedGeneration?: number): Promise<void> {
  if (!state.coreClient || !hasRuntimeSink()) return;
  // Mesmo gate de `main.ts::renderBoardOverlaysFor`'s chamador (`registeredSourceKind ===
  // "subcircuit-file"`) -- só um `.lssubcircuit` tem `components[]`/`exposedComponents[]`
  // (`abi-device`/`mcu-adapter` são `.lsdevice` opacos, sem esse conceito).
  const outerComponents = state.schematicState.components.filter(
    (component) => findCatalogEntry(component.typeId)?.registeredSourceKind === "subcircuit-file"
  );
  if (outerComponents.length === 0) return;

  const stateItems: Array<{ key: string; instanceId: string }> = [];
  const typeIdByKey = new Map<string, string>();
  for (const outer of outerComponents) {
    const sourceId = findCatalogEntry(outer.typeId)?.registeredSourceId;
    const outerCoreId = coreInstanceIdByComponentId.get(outer.id);
    if (!sourceId || !outerCoreId) continue;
    for (const item of instanceReadableItems(outer.id, sourceId)) {
      const cacheKey = `${outerCoreId}:${item.id}`;
      let innerInstanceId = boardOverlayChildCoreIdCache.get(cacheKey);
      if (innerInstanceId === undefined) {
        const resolved = await resolveSubcircuitChildCoreId(outer.id, item.id);
        if (!resolved) continue;
        innerInstanceId = resolved;
        boardOverlayChildCoreIdCache.set(cacheKey, innerInstanceId);
      }
      const key = `${outer.id}:${item.id}`;
      stateItems.push({ key, instanceId: innerInstanceId });
      typeIdByKey.set(key, item.typeId);
    }
  }
  if (stateItems.length === 0) return;

  let batchedStates: Record<string, Buffer>;
  try {
    batchedStates = await state.coreClient.getComponentStates(stateItems);
  } catch {
    return;
  }
  const readoutsByKey: Record<string, ComponentReadoutValue> = {};
  for (const { key } of stateItems) {
    const coreState = batchedStates[key];
    const typeId = typeIdByKey.get(key);
    if (!coreState || !typeId) continue;
    try {
      const readout = decodeComponentReadout(typeId, coreState);
      if (readout !== undefined) readoutsByKey[key] = readout;
    } catch {
      // instância ainda não assentou ou foi removida nesse meio tempo -- ignora neste tick, tenta de novo no próximo
    }
  }
  if (expectedGeneration !== undefined && expectedGeneration !== telemetryGeneration) return;
  postRuntime({ version: 1, type: "boardOverlayReadouts", readoutsByKey, transportStatus: "connected" });
}

/** Tensão de cada fio (lida em uma das duas pontas — são o mesmo nó elétrico por definição) pra
 * colorir/animar na Webview. O limiar visual fica em `wirePresentation.ts` (0,7 V); a telemetria
 * transporta a tensão real e não aplica nenhuma classificação elétrica aqui. */
/** Modo leve (docs/70): sem a cor de tensão, nenhum fio é medido nem redesenhado durante a simulação. */
export function wireVoltageColorsEnabled(): boolean {
  return vscode.workspace.getConfiguration("lasecsimul.simulation").get<boolean>("wireVoltageColors", true) !== false;
}

/** Geração de telemetria em que os fios já voltaram à cor neutra por causa do modo leve. */
let wireColorsClearedGeneration = -1;

/** Com a cor desligada, apaga a última cor uma vez (e não a cada quadro). */
function clearWireColorsForLightMode(generation: number): void {
  if (wireColorsClearedGeneration === generation) return;
  wireColorsClearedGeneration = generation;
  postRuntime({ version: 1, type: "wireVoltages", voltagesByWireId: {}, clear: true });
}

export async function pollWireVoltages(expectedGeneration?: number): Promise<void> {
  if (!state.coreClient || !hasRuntimeSink()) return;
  if (state.schematicState.topology.conductors.length === 0) return;
  if (!wireVoltageColorsEnabled()) {
    clearWireColorsForLightMode(expectedGeneration ?? telemetryGeneration);
    return;
  }

  const voltagesByWireId: Record<string, number> = {};
  const batch: Array<{ key: string; instanceId: string; pinId: string }> = [];
  for (const probe of voltageProbesForProject(
    state.schematicState.topology,
    (candidate) => resolveWireEndpoint(candidate.componentId, candidate.pinId) !== undefined
  )) {
    const endpoint = resolveWireEndpoint(probe.componentId, probe.pinId);
    if (endpoint) batch.push({ key: probe.wireId, instanceId: endpoint.instanceId, pinId: endpoint.pinId });
  }
  try {
    Object.assign(voltagesByWireId, await state.coreClient.getNodeVoltages(batch));
  } catch {
    // Um endpoint ainda não assentado não pode apagar a telemetria de TODAS as demais redes.
    // Recupera item a item; no próximo tick o endpoint que falhou será tentado novamente.
    for (const item of batch) {
      try {
        Object.assign(voltagesByWireId, await state.coreClient.getNodeVoltages([item]));
      } catch {
        // nó individual ainda não resolvido
      }
    }
  }
  if (expectedGeneration !== undefined && expectedGeneration !== telemetryGeneration) return;
  postRuntime({ version: 1, type: "wireVoltages", voltagesByWireId });
}

/** Achado de auditoria de UI 2026-07-09 (paridade com `InfoWidget::setRate()` real do SimulIDE --
 * taxa ACHADA, não a configuração estática de `lasecsimul.simulation.targetStepUs`). Janela de 50ms
 * evita ruído de jitter do `setInterval`. */
const simulationRateSampler = new RollingRateSampler(50, true);
/** Achado 2026-07-22: LED de 500ms via millis() levando ~4s reais mesmo com `simulationRate` em
 * 100% -- ver comentário de `RollingRateSampler`. */
const mcuRateSampler = new RollingRateSampler(1000, false);
let telemetryGeneration = 0;
let telemetryPollInFlight = false;

async function pollSimulationRate(expectedGeneration?: number): Promise<void> {
  if (!state.coreClient) return;
  try {
    const { simulatedNs, mcuVirtualNs } = await state.coreClient.getSimulationTime();
    const wallMs = Date.now();
    const canPost = expectedGeneration === undefined || expectedGeneration === telemetryGeneration;
    if (canPost) sampleSimulationSpeed(performance.now(), simulatedNs, mcuVirtualNs);

    const simResult = simulationRateSampler.sample(wallMs, simulatedNs);
    if (simResult.report && canPost) {
      postRuntime({ version: 1, type: "simulationRate", rate: simResult.rate });
    }

    const mcuResult = mcuRateSampler.sample(wallMs, mcuVirtualNs);
    if (mcuResult.report && canPost) {
      postRuntime({ version: 1, type: "mcuRealTimeRatio", rate: mcuResult.rate });
    }
  } catch {
    // Core pode ter parado/desconectado entre o tick e a resposta -- sem taxa neste ciclo, não é erro.
  }
}

let lastTelemetryFrameGeneration = 0;

/** Consumidor de séries gravadas no Core (ADR 0012; hoje o Laboratório de Cálculo): o pedido viaja
 * no MESMO frame do tick de telemetria -- nenhum timer ou canal novo. */
export interface SeriesDrain {
  readonly subscriptionId: number;
  request(): SeriesDrainRequest;
  deliver(chunk: SeriesChunkDto): void;
}
const seriesDrains = new Set<SeriesDrain>();

export function addSeriesDrain(drain: SeriesDrain): () => void {
  seriesDrains.add(drain);
  return () => { seriesDrains.delete(drain); };
}

function deliverSeries(chunks: SeriesChunkDto[]): void {
  for (const chunk of chunks) for (const drain of seriesDrains) if (drain.subscriptionId === chunk.subscriptionId) drain.deliver(chunk);
}

/** Escoa o que restou no Core (pausa/parada: o tick não roda mais). */
export async function flushSeries(): Promise<void> {
  if (!state.coreClient || seriesDrains.size === 0) return;
  for (let round = 0; round < 50; round++) {
    const frame = await state.coreClient.getTelemetryFrame({ items: [], probes: [], series: [...seriesDrains].map((drain) => drain.request()) });
    deliverSeries(frame.series);
    if (!frame.series.some((chunk) => chunk.more)) return;
  }
}

const simulationStatusListeners = new Set<(status: SimulationStatus) => void>();
export function onSimulationStatusChange(listener: (status: SimulationStatus) => void): () => void {
  simulationStatusListeners.add(listener);
  return () => { simulationStatusListeners.delete(listener); };
}

/** Chamado dentro da reconstrução (instâncias novas, ids novos), antes de retomar a execução. Quem
 * escuta usa `state.coreClient` direto -- nunca `enqueueCoreMutation`, que esperaria a si mesma. */
const coreRebuiltListeners = new Set<() => Promise<void> | void>();
export function onCoreRebuilt(listener: () => Promise<void> | void): () => void {
  coreRebuiltListeners.add(listener);
  return () => { coreRebuiltListeners.delete(listener); };
}

/** Um tick visual = um frame logico/um request IPC. A montagem da assinatura permanece na
 * Extension (ela conhece catalogo e ids visuais); o Core resolve todos os grupos contra o mesmo
 * snapshot imutavel de stable step. */
async function pollTelemetryFrame(expectedGeneration: number): Promise<void> {
  // As gravações do Laboratório (uma por planta) escoam mesmo sem vista aberta: o anel do Core é finito.
  if (!state.coreClient || (!hasRuntimeSink() && seriesDrains.size === 0)) return;

  const readable = state.schematicState.components.filter((component) => isReadableInstrument(component.typeId));
  const visual = state.schematicState.components.filter((component) => {
    const entry = findCatalogEntry(component.typeId);
    return Boolean(entry?.package?.runtimeState || entry?.boardPackage?.runtimeState);
  });

  const requestItems = new Map<string, { key: string; instanceId: string }>();
  const requestKeyByInstanceId = new Map<string, string>();
  const addState = (instanceId: string): string => {
    const existing = requestKeyByInstanceId.get(instanceId);
    if (existing) return existing;
    const key = `state:${instanceId}`;
    requestKeyByInstanceId.set(instanceId, key);
    requestItems.set(key, { key, instanceId });
    return key;
  };

  const readoutStateKey = new Map<string, string>();
  for (const component of readable) {
    const instanceId = coreInstanceIdByComponentId.get(component.id);
    if (instanceId) readoutStateKey.set(component.id, addState(instanceId));
  }
  const visualStateKey = new Map<string, string>();
  for (const component of visual) {
    const instanceId = coreInstanceIdByComponentId.get(component.id);
    if (instanceId) visualStateKey.set(component.id, addState(instanceId));
  }

  const overlayTypeId = new Map<string, string>();
  const overlayStateKey = new Map<string, string>();
  for (const outer of state.schematicState.components.filter(
    (component) => findCatalogEntry(component.typeId)?.registeredSourceKind === "subcircuit-file"
  )) {
    const sourceId = findCatalogEntry(outer.typeId)?.registeredSourceId;
    const outerCoreId = coreInstanceIdByComponentId.get(outer.id);
    if (!sourceId || !outerCoreId) continue;
    for (const item of instanceReadableItems(outer.id, sourceId)) {
      const cacheKey = `${outerCoreId}:${item.id}`;
      let innerInstanceId = boardOverlayChildCoreIdCache.get(cacheKey);
      if (innerInstanceId === undefined) {
        innerInstanceId = await resolveSubcircuitChildCoreId(outer.id, item.id);
        if (!innerInstanceId) continue;
        boardOverlayChildCoreIdCache.set(cacheKey, innerInstanceId);
      }
      const key = `${outer.id}:${item.id}`;
      overlayTypeId.set(key, item.typeId);
      overlayStateKey.set(key, addState(innerInstanceId));
    }
  }

  const wireColors = wireVoltageColorsEnabled();
  if (wireColors) wireColorsClearedGeneration = -1;
  const probes: Array<{ key: string; instanceId: string; pinId: string }> = [];
  for (const probe of wireColors ? voltageProbesForProject(
    state.schematicState.topology,
    (candidate) => resolveWireEndpoint(candidate.componentId, candidate.pinId) !== undefined
  ) : []) {
    const endpoint = resolveWireEndpoint(probe.componentId, probe.pinId);
    if (endpoint) probes.push({ key: probe.wireId, instanceId: endpoint.instanceId, pinId: endpoint.pinId });
  }

  let frame: Awaited<ReturnType<NonNullable<typeof state.coreClient>["getTelemetryFrame"]>>;
  try {
    frame = await state.coreClient.getTelemetryFrame(
      { items: [...requestItems.values()], probes, series: [...seriesDrains].map((drain) => drain.request()) },
      lastTelemetryFrameGeneration
    );
  } catch {
    if (expectedGeneration === telemetryGeneration) clearTelemetrySnapshotsForDisconnect();
    return;
  }
  // Séries não dependem da coalescência por geração: cada fatia continua de onde a anterior parou.
  deliverSeries(frame.series);
  if (expectedGeneration !== telemetryGeneration) return;
  if (frame.telemetryGeneration <= lastTelemetryFrameGeneration) return;
  lastTelemetryFrameGeneration = frame.telemetryGeneration;

  const readoutsByComponentId: Record<string, ComponentReadoutValue> = {};
  for (const component of readable) {
    const bytes = frame.componentStates[readoutStateKey.get(component.id) ?? ""];
    if (!bytes) continue;
    const readout = decodeComponentReadout(component.typeId, bytes);
    if (readout !== undefined) readoutsByComponentId[component.id] = readout;
  }
  postRuntime({ version: 1, type: "componentReadout", readoutsByComponentId, transportStatus: "connected", sampleTimestampNs: frame.timestampNs });
  publishPidSamples(readoutsByComponentId, frame.timestampNs);

  const statesByComponentId: Record<string, string> = {};
  for (const component of visual) {
    const bytes = frame.componentStates[visualStateKey.get(component.id) ?? ""];
    if (bytes) statesByComponentId[component.id] = bytes.toString("base64");
  }
  postRuntime({ version: 1, type: "componentVisualState", statesByComponentId });

  const readoutsByKey: Record<string, ComponentReadoutValue> = {};
  // Exposed inner components whose symbol projects live state (e.g. the
  // LCD of a HART transmitter subcircuit) also get their raw runtime state.
  const visualStatesByKey: Record<string, string> = {};
  for (const [key, typeId] of overlayTypeId) {
    const bytes = frame.componentStates[overlayStateKey.get(key) ?? ""];
    if (!bytes) continue;
    const readout = decodeComponentReadout(typeId, bytes);
    if (readout !== undefined) readoutsByKey[key] = readout;
    const entry = findCatalogEntry(typeId);
    if (entry?.package?.runtimeState || entry?.boardPackage?.runtimeState) visualStatesByKey[key] = bytes.toString("base64");
  }
  postRuntime({ version: 1, type: "boardOverlayReadouts", readoutsByKey, visualStatesByKey, transportStatus: "connected", sampleTimestampNs: frame.timestampNs });
  if (wireColors) postRuntime({ version: 1, type: "wireVoltages", voltagesByWireId: frame.nodeVoltages });
  else clearWireColorsForLightMode(expectedGeneration);

  const wallMs = Date.now();
  const simResult = simulationRateSampler.sample(wallMs, frame.runtime.simulatedNs);
  sampleSimulationSpeed(performance.now(), frame.runtime.simulatedNs, frame.runtime.mcuVirtualNs);
  if (simResult.report) postRuntime({ version: 1, type: "simulationRate", rate: simResult.rate });
  const mcuResult = mcuRateSampler.sample(wallMs, frame.runtime.mcuVirtualNs);
  if (mcuResult.report) postRuntime({ version: 1, type: "mcuRealTimeRatio", rate: mcuResult.rate });
}

export function startVoltageReadoutPolling(): void {
  if (state.voltageReadoutTimer) return;
  const generation = ++telemetryGeneration;
  clearSimulationSpeed();
  lastTelemetryFrameGeneration = 0;
  simulationRateSampler.reset();
  mcuRateSampler.reset();
  const telemetryRateHz = vscode.workspace
    .getConfiguration("lasecsimul.simulation")
    .get<number>("telemetryRateHz");
  if (telemetryRateHz === undefined || !Number.isFinite(telemetryRateHz) || telemetryRateHz <= 0) {
    throw new Error("lasecsimul.simulation.telemetryRateHz deve ser uma frequência positiva");
  }
  state.voltageReadoutTimer = setInterval(() => {
    // Backpressure: um único frame visual em trânsito. Frames obsoletos podem ser coalescidos;
    // comandos de controle e estado essencial nunca entram numa fila crescente atrás deles.
    if (telemetryPollInFlight) return;
    telemetryPollInFlight = true;
    void pollTelemetryFrame(generation)
      .catch(() => {
        // Não manter os últimos valores como se ainda fossem atuais quando um frame inteiro falha.
        if (generation === telemetryGeneration) clearTelemetrySnapshotsForDisconnect();
      })
      .finally(() => { telemetryPollInFlight = false; });
  }, Math.round(1000 / telemetryRateHz));
}

export function stopVoltageReadoutPolling(clearVisuals = true): void {
  clearSimulationSpeed();
  ++telemetryGeneration;
  lastTelemetryFrameGeneration = 0;
  if (state.voltageReadoutTimer) {
    clearInterval(state.voltageReadoutTimer);
    state.voltageReadoutTimer = undefined;
  }
  simulationRateSampler.reset();
  mcuRateSampler.reset();
  // Pause preserves the last converged visual state, as SimulIDE does. Only Stop clears it.
  if (!clearVisuals) return;
  // Sem simulação rodando não há tensão "atual" pra mostrar -- volta os fios pra cor neutra em vez
  // de deixar a última cor (vermelho/azul) congelada, o que pareceria que ainda está simulando.
  postRuntime({ version: 1, type: "wireVoltages", voltagesByWireId: {} });
  postRuntime({ version: 1, type: "componentReadout", readoutsByComponentId: {} });
  postRuntime({ version: 1, type: "componentVisualState", statesByComponentId: {} });
  postRuntime({ version: 1, type: "simulationRate", rate: undefined });
  postRuntime({ version: 1, type: "mcuRealTimeRatio", rate: undefined });
  postRuntime({ version: 1, type: "boardOverlayReadouts", readoutsByKey: {} });
  boardOverlayChildCoreIdCache.clear();
}

/** NÃO limpa a status bar de erro/aviso sozinha -- ver `noteSimulationStatusChange`, chamada só nos 3
 * pontos de AÇÃO deliberada do usuário (`runSimulation`/`pauseSimulation`/`stopSimulation`) abaixo.
 * Sem essa separação, um Core que morre (`extension.ts::coreProc.onExit`, que loga o erro E chama
 * `setSimulationStatus("stopped")` em seguida) apagaria o próprio indicador vermelho que acabou de
 * acender -- o usuário nunca veria o aviso na status bar, só um flash. */
export function setSimulationStatus(status: SimulationStatus): void {
  state.simulationStatus = status;
  simulationStatusRevision += 1;
  lasecPlotManager?.updateSimulationState();
  serialTerminalManager?.updateSimulationState();
  serialPortManager?.updateSimulationState();
  // HART-FR-021 / Property Inspector structural-edit guard: the sidebar disables
  // add/remove/direction/type controls while RUN is active (see
  // PropertyInspectorViewProvider::setSimulationStatus).
  state.propertyInspectorView?.setSimulationStatus(status);
  postRuntime({ version: 1, type: "simulationStatus", status });
  for (const listener of simulationStatusListeners) {
    try { listener(status); } catch (err) { reportCoreWarning("notificar estado da simulação", err); }
  }
}

let simulationStatusRevision = 0;
let stopOperationPending = false;

/** Mesma geração de ids de pino que `projectToWebviewState`/a Webview usam ("pin-1".."pin-N", a
 * partir do pinCount do catálogo) — `ProjectComponent` (formato `.lsproj`) não guarda pinos, só
 * posição (`ProjectComponent.visual`); os IDs em si são sempre recalculados do catálogo, nunca
 * persistidos, então é isto que tem que mandar pro Core ao reabrir um projeto. */
export function runSimulation(): Promise<void> {
  if (!state.coreClient) return Promise.resolve();
  const statusBeforeRequest = state.simulationStatus;
  const revisionBeforeRequest = simulationStatusRevision;
  return state.coreClient
    .run()
    .then(() => {
      // Uma condição pode pausar no primeiro settle antes da resposta. A notificação assíncrona é
      // mais nova e não pode ser sobrescrita por esta continuação.
      if (simulationStatusRevision !== revisionBeforeRequest) return;
      startVoltageReadoutPolling();
      setSimulationStatus("running");
      noteSimulationStatusChange("running");
      void pollInstrumentReadouts();
      void pollWireVoltages();
    })
    .catch((err) => {
      if (simulationStatusRevision === revisionBeforeRequest) {
        stopVoltageReadoutPolling(statusBeforeRequest === "stopped");
        setSimulationStatus(statusBeforeRequest);
      }
      reportCoreWarning("iniciar simulação", err);
    });
}

export function pauseSimulation(): void {
  if (!state.coreClient) return;
  if (state.simulationStatus === "paused") {
    // The same toolbar action toggles Pause/Resume. Core `run()` resumes the existing Scheduler;
    // it does not rebuild the circuit or restart the QEMU process.
    runSimulation();
    return;
  }
  if (state.simulationStatus !== "running") return;
  state.coreClient
    .pause()
    .then(() => {
      stopVoltageReadoutPolling(false);
      setSimulationStatus("paused");
      noteSimulationStatusChange("paused");
    })
    .catch((err) => reportCoreWarning("pausar simulação", err));
}

/** Os passos do depurador, um de cada vez: um "continuar" pode chegar com a pausa anterior a caminho. */
let debuggerQueue: Promise<void> = Promise.resolve();

/** O chip parou no depurador (breakpoint, passo): espera o circuito receber tudo o que ele já fez, pausa ali
 * e mostra esse instante. `stillStopped` falso = o usuário já mandou o programa andar. */
export function freezeSimulationForDebugger(mcuInstanceId: string, stillStopped: () => boolean): Promise<void> {
  debuggerQueue = debuggerQueue.then(async () => {
    if (!state.coreClient || state.simulationStatus !== "running" || !stillStopped()) return;
    await state.coreClient.settleMcuDebug(mcuInstanceId);
    if (!stillStopped() || state.simulationStatus !== "running") return;
    await state.coreClient.pause();
    stopVoltageReadoutPolling(false);
    setSimulationStatus("paused");
    noteSimulationStatusChange("paused");
    await pollTelemetryFrame(telemetryGeneration);
  }).catch((err) => reportCoreWarning("pausar no ponto do depurador", err));
  return debuggerQueue;
}

/** O programa vai andar: o circuito anda junto. */
export function thawSimulationForDebugger(): Promise<void> {
  debuggerQueue = debuggerQueue.then(async () => {
    if (state.simulationStatus === "paused") await runSimulation();
  });
  return debuggerQueue;
}

export function stopSimulation(): void {
  if (stopOperationPending || state.simulationStatus === "stopped") return;
  stopOperationPending = true;
  // Corta a produção de telemetria no instante do clique, antes de escrever o comando no pipe.
  // Assim nenhum frame visual novo pode ser enfileirado enquanto a worker está encerrando.
  stopVoltageReadoutPolling();
  if (!state.coreClient) {
    setSimulationStatus("stopped");
    noteSimulationStatusChange("stopped");
    stopOperationPending = false;
    return;
  }
  // Rede de segurança: o "Parar" passa pela fila de mutações, e um Core preso (ou uma mutação
  // anterior presa nele) deixava o botão sem efeito nenhum -- só restava reiniciar o computador.
  // Sem confirmação do Core no prazo, o processo é encerrado à força (QEMU cai junto, Job Object).
  let stopWatchdog: ReturnType<typeof setTimeout> | undefined = setTimeout(() => {
    stopWatchdog = undefined;
    forceKillUnresponsiveCore(`o Parar não foi confirmado em ${STOP_FORCE_KILL_AFTER_MS / 1000} s`);
  }, STOP_FORCE_KILL_AFTER_MS);
  const clearStopWatchdog = () => {
    if (stopWatchdog) clearTimeout(stopWatchdog);
    stopWatchdog = undefined;
  };
  void enqueueCoreMutation(async () => {
    if (!state.coreClient) return;
    try {
      await state.coreClient.stopSimulation(STOP_REQUEST_TIMEOUT_MS);
    } catch (err) {
      clearStopWatchdog();
      forceKillUnresponsiveCore(`o Core não respondeu ao Parar (${err instanceof Error ? err.message : String(err)})`);
      return;
    }
    // Core confirmou: daqui em diante é só reconstrução, que pode demorar em projeto grande.
    clearStopWatchdog();
    // O Core já encerrou QEMU/MCUs e zerou scheduler/eventos. Recriar as instâncias restaura também
    // o estado dos componentes built-in/ABI, sem reiniciar a execução nem recarregar firmware.
    await rebuildCoreFromSchematicStateNow({ alreadyStopped: true, resumeAfter: false });
  })
    .then(() => {
      setSimulationStatus("stopped");
      noteSimulationStatusChange("stopped");
    })
    .catch((err) => {
      // Não confirma "parado" se o teardown falhou; o Stop continua disponível para nova tentativa.
      reportCoreWarning("parar simulação", err);
    })
    .finally(() => {
      clearStopWatchdog();
      stopOperationPending = false;
    });
}

/** Prazo do pedido "stop" ao Core. Normalmente ~1 s, incluindo encerrar o QEMU. */
const STOP_REQUEST_TIMEOUT_MS = 10_000;
/** Prazo total do "Parar", incluindo a espera na fila de mutações. */
const STOP_FORCE_KILL_AFTER_MS = 20_000;

/** Encerra à força um Core que não responde. O `onExit` (extension.ts) limpa o cliente e marca a
 * simulação como parada; o próximo Run sobe um Core novo e reconstrói o circuito
 * (`ensureCoreConnected`), o mesmo caminho de recuperação de um Core que caiu. */
function forceKillUnresponsiveCore(reason: string): void {
  const proc = state.coreProc;
  if (!proc?.isRunning || !proc.forceKill()) return;
  logSimulation("warning", `LasecSimul Core encerrado à força: ${reason}. O próximo Run inicia um Core novo.`, {
    stage: "core-process",
  });
}

export function shouldSyncComponentToCore(typeId: string): boolean {
  // Placeholder do importador SimulIDE (ver `import/simulide/SimulideToLasecConverter.ts`): typeId
  // deliberadamente sem implementação no Core. Sem este corte explícito, o teste genérico abaixo
  // trataria "não está no catálogo" (`descriptor` undefined) como `pinCount ?? 2 > 0` == true, e
  // toda importação best-effort geraria um toast de erro do Core por componente não suportado.
  if (typeId === SIMULIDE_UNRESOLVED_TYPE_ID) return false;
  // `digital.generic_fpga` tem `pinCount: 0` FIXO no catálogo de propósito (o pinset real só é
  // conhecido por instância, depois de "Analyze VHDL" -- ver fpga/fpgaPins.ts/component-catalog.json)
  // -- sem este caso especial, o teste genérico abaixo (`pinCount > 0`) nunca deixaria NENHUMA
  // instância FPGA chegar ao Core, mesmo com portas reais descobertas.
  if (typeId === "digital.generic_fpga" || typeId === "plc.instance") return true;
  const descriptor = state.schematicState.catalog.find((item) => item.typeId === typeId);
  return (descriptor?.pinCount ?? 2) > 0;
}

/** `true` quando um bloco genérico de subcircuito por caminho ainda não foi resolvido nesta sessão
 * (arquivo ausente, ou projeto recém-aberto antes de `resolveProjectSubcircuitReferences` rodar) --
 * usado pra NUNCA tentar `addComponent` no Core enquanto não resolvido (typeId não existe em nenhum
 * `SubcircuitRegistry`, a tentativa só geraria um toast de erro à toa a cada rebuild). */
export function isUnresolvedSubcircuitRef(component: { typeId: string; subcircuitRef?: unknown; deviceRef?: { path: string } }): boolean {
  if (component.subcircuitRef && !state.schematicState.catalog.some((item) => item.typeId === component.typeId)) return true;
  if (!component.deviceRef) return false;
  const absoluteRef = path.isAbsolute(component.deviceRef.path)
    ? path.normalize(component.deviceRef.path)
    : path.resolve(state.currentProjectFilePath ? path.dirname(state.currentProjectFilePath) : process.cwd(), component.deviceRef.path);
  return !state.schematicState.catalog.some((item) =>
    item.typeId === component.typeId && item.externalReferencePath && path.normalize(item.externalReferencePath) === absoluteRef);
}

/** Fila de execução serializada pra `rebuildCoreFromSchematicState` — sem isso, remover vários fios
 * em sequência rápida (ex: `deleteSelectedItems` da Webview, seleção múltipla) dispara várias
 * reconstruções CONCORRENTES, todas lendo/escrevendo `coreInstanceIdByComponentId` ao mesmo tempo:
 * uma reconstrução recria instâncias enquanto outra ainda usa os ids antigos pra `connectWire`,
 * gerando "recriar fio ... falhou: conexão" (sintoma observado, ver docs/mvp-limitacoes.md). Cada
 * chamada nova só começa depois que a anterior (sucesso ou erro) terminou. */
let rebuildQueue: Promise<void> = Promise.resolve();
/** `true` enquanto uma reconstrução já está agendada mas ainda NÃO começou a rodar -- chamadas
 * adicionais nessa janela (EX-6.3) reaproveitam a MESMA promise em vez de empilhar outra
 * reconstrução completa redundante: `rebuildCoreFromSchematicState` sempre lê `state.schematicState` ao
 * vivo quando roda, então uma reconstrução ainda-não-iniciada já cobre qualquer mudança feita
 * enquanto ela espera na fila (ex: `deleteSelectedItems` com seleção múltipla manda um
 * `requestRemoveWire` POR fio -- sem coalescer, N fios selecionados disparavam N reconstruções
 * completas sequenciais, cada uma recriando TODOS os componentes/fios do zero). Volta a `false`
 * assim que a reconstrução agendada COMEÇA a rodar -- uma chamada que chegue durante a execução
 * (não mais só esperando na fila) agenda uma reconstrução SEGUINTE nova, pra nunca perder mudança
 * feita depois que a atual já começou. */
let rebuildScheduled = false;

export function queueCoreRebuild(): Promise<void> {
  if (rebuildScheduled) return rebuildQueue;
  rebuildScheduled = true;
  rebuildQueue = enqueueCoreMutation(async () => {
      rebuildScheduled = false;
      await rebuildCoreFromSchematicStateNow();
    })
    .catch(() => {
      rebuildScheduled = false;
    });
  return rebuildQueue;
}

export function rebuildCoreFromSchematicState(): Promise<void> {
  return queueCoreRebuild();
}

/** SMAR HART field devices and the id of the HART device inside each subcircuit. */
const HART_FIELD_DEVICE_CHILD: Readonly<Record<string, string>> = {
  "subcircuits.hart.smar_ld301": "ld301",
  "subcircuits.hart.smar_tt301": "tt301",
  "subcircuits.hart.smar_fy301": "fy301",
};

/** HART writes received at runtime mutate the field device inside the LD301,
 * TT301 or FY301 subcircuit (the FY301 keeps its whole configuration there:
 * action, air to, characterization, split range, KP/TR, Auto Setup...).
 * Capture its non-volatile properties into the parent project's child
 * overrides before a Core rebuild destroys that runtime instance. This makes a
 * normal Save, Stop, or schematic edit/rebuild preserve DTM (LasecFDT,
 * PACTware) and in-simulator changes in the `.lsproj`. */
/** `getProperty` never blocks the IPC thread on the Scheduler: while a simulation runs it answers
 * `busy` whenever a step holds the lock (most of the time near real time). Saving the project then
 * must retry, or a save mid-run fails ("simulacao ocupada; propriedade adiada"). */
async function getPropertyRetryingBusy(client: NonNullable<typeof state.coreClient>, instanceId: string, name: string): Promise<unknown> {
  const deadline = Date.now() + 5000;
  for (let attempt = 0; ; attempt += 1) {
    try {
      return await client.getProperty(instanceId, name);
    } catch (err) {
      if (!(err instanceof IpcError && err.code === "busy") || Date.now() > deadline) throw err;
      await new Promise((resolve) => setTimeout(resolve, Math.min(2 + attempt, 20)));
    }
  }
}

export async function syncHartSubcircuitPropertiesFromRuntime(): Promise<boolean> {
  const client = state.coreClient;
  if (!client) return false;
  const persistedProperties = [
    "hartVariablesJson", "hartAdditionalJson", "hartBurstJson", "hartDynamicVariableAssignments",
    "tag", "unit", "pollingAddress", "message", "descriptor", "dateDay", "dateMonth", "dateYear",
    "finalAssemblyNumber", "longTag", "loopCurrentMode", "alarmSelectionCode", "writeProtectCode",
    "hartConfigChangeCounter", "configurationChangedFlags",
  ] as const;
  let changed = false;
  for (const component of state.schematicState.components) {
    const child = HART_FIELD_DEVICE_CHILD[component.typeId];
    if (!child) continue;
    const outerId = coreInstanceIdByComponentId.get(component.id);
    if (!outerId) continue;
    const childId = await client.getSubcircuitChildInstanceId(outerId, child);
    for (const name of persistedProperties) {
      const value = await getPropertyRetryingBusy(client, childId, name);
      if (typeof value !== "string" && typeof value !== "number" && typeof value !== "boolean") continue;
      const key = `@${child}.${name}`;
      if (JSON.stringify(component.properties[key]) === JSON.stringify(value)) continue;
      component.properties[key] = value;
      changed = true;
    }
  }
  if (changed) {
    state.schematicPanel?.postMessage({ version: 1, type: "syncState", project: state.schematicState });
    state.schematicPanel?.setDirty(true);
  }
  return changed;
}

/** Registra no Core os subcircuitos do projeto (por caminho ou incorporados ao `.lsproj`). O Core
 * não guarda nada entre reinícios e o projeto pode ter sido aberto antes de ele subir; registrar a
 * cada reconstrução (com `replace`) é idempotente e cobre os dois casos. */
async function registerProjectSubcircuitsInCore(): Promise<void> {
  if (!state.coreClient) return;
  // Sistemas externos usados por referência neste documento (com os subsistemas internos deles).
  for (const entry of state.schematicState.catalog) {
    if (!entry.projectLocal || entry.internalSubsystem) continue;
    const filePath = filePathFromSourceId(entry.registeredSourceId ?? "");
    if (!filePath) continue;
    try {
      await registerExternalSystemFile(filePath, { replace: true });
    } catch (err) {
      reportCoreWarning(`registrar o sistema externo "${entry.label}"`, err);
    }
  }
  // Definições internas do documento aberto, dependências primeiro (antes das instâncias).
  const failures = await registerSubsystemsInCore(state.schematicState.subsystems ?? [], currentDocumentDir());
  for (const [typeId, reason] of failures) {
    const name = state.schematicState.subsystems?.find((definition) => definition.typeId === typeId)?.name ?? typeId;
    reportCoreWarning(`registrar o subsistema interno "${name}"`, new Error(reason));
  }
}

/** Model Workspace do projeto antes dos componentes: os parâmetros dos blocos `sl.*` são avaliados
 * com ele na compilação do plano. Variáveis sem valor não são enviadas (o bloco que as usa acusa). */
export async function applyModelWorkspaceToCore(): Promise<void> {
  if (!state.coreClient) return;
  try {
    const errors = await state.coreClient.setModelWorkspace(workspaceForCore(state.schematicState.modelWorkspace));
    for (const error of errors) reportCoreWarning(`variável "${error.name}" do Model Workspace`, new Error(error.message));
  } catch (err) {
    reportCoreWarning("aplicar o Model Workspace", err);
  }
}

async function rebuildCoreFromSchematicStateNow(options: { alreadyStopped?: boolean; resumeAfter?: boolean } = {}): Promise<void> {
  if (!state.coreClient) return;
  // Espera a carga inicial de bibliotecas de dispositivo terminar antes de recriar componentes --
  // sem isto, um `resolveCustomEditor` do VS Code restaurando a aba do projeto pode disparar esta
  // reconstrução ANTES de tipos como `subcircuits.esp32_devkitc_v4` estarem registrados no Core,
  // corrida real encontrada 2026-07-19 (ver comentário em state.ts::catalogReadyPromise). Resolve
  // imediatamente se já tiver terminado (ou nunca foi disparada).
  if (state.catalogReadyPromise) await state.catalogReadyPromise;
  // Definições (internas ou arquivos) podem ter mudado desde a última corrida: expostos relidos.
  boardOverlayExposedItemsBySourceId.clear();
  readableItemsBySourceId.clear();
  boundChildIdsByOuter.clear();
  await registerProjectSubcircuitsInCore();
  await applyModelWorkspaceToCore();

  // Parar e retomar são decisões diferentes: uma simulação PAUSADA também tem o Core em execução
  // (addComponent/connectWire exigem parada) mas não deve voltar a rodar sozinha depois. Antes só
  // "running" parava, e reconstruir pausado recriava cada componente com erro ("requer simulacao
  // parada"), deixando o circuito vazio no Core.
  const statusBeforeRebuild = state.simulationStatus;
  const runningBeforeRebuild = options.resumeAfter ?? statusBeforeRebuild === "running";
  const mustStopBeforeRebuild = !options.alreadyStopped && statusBeforeRebuild !== "stopped";
  // HART writes arrive on the physical/virtual serial loop. Read them while
  // the old Core instances still exist; stopping/rebuilding first loses the
  // only copy of device-side configuration not yet written to the project.
  try {
    await syncHartSubcircuitPropertiesFromRuntime();
  } catch (err) {
    reportCoreWarning("capturar a configuracao HART antes de reconstruir o circuito", err);
    throw err;
  }
  // Controle vem antes de configuração e mutações. Assim uma reconstrução nunca deixa add/remove
  // atrás de trabalho normal da simulação nem reproduz o timeout visto ao trocar firmware rodando.
  if (mustStopBeforeRebuild) {
    stopVoltageReadoutPolling();
    try {
      await state.coreClient.stopSimulation();
    } catch (err) {
      reportCoreWarning("parar simulação antes de reconstruir o circuito", err);
    }
    setSimulationStatus("stopped");
  }

  const simulation = vscode.workspace.getConfiguration("lasecsimul.simulation");
  await state.coreClient.setSimulationConfig({
    targetStepUs: simulation.get("targetStepUs", 0),
    realTimeRate: simulation.get("realTimeRate", 1),
    maxNonLinearIterations: simulation.get("maxNonLinearIterations", 0),
    performanceProfiling: simulation.get("performanceProfiling", false),
    integrationMethod: simulation.get("integrationMethod", "automatic"),
    adaptiveTimeStep: simulation.get("adaptiveTimeStep", true),
    initialStepNs: simulation.get("initialStepNs", 100),
    minimumStepNs: simulation.get("minimumStepNs", 1),
    maximumStepNs: simulation.get("maximumStepNs", 100_000),
    relativeTolerance: simulation.get("relativeTolerance", 1e-4),
    absoluteTolerance: simulation.get("absoluteTolerance", 1e-9),
  });

  const existingInstanceIds = [...coreInstanceIdByComponentId.values()];
  for (const instanceId of existingInstanceIds) {
    try {
      await state.coreClient.removeComponent(instanceId);
    } catch {
      // Se a instância já sumiu do outro lado, seguimos e reconstruímos o snapshot atual.
    }
  }
  coreInstanceIdByComponentId.clear();
  mcuTargetCoreIdByComponentId.clear();
  subcircuitBoundaryPinsByComponentId.clear();

  for (const component of state.schematicState.components) {
    if (isUnresolvedSubcircuitRef(component) || !shouldSyncComponentToCore(component.typeId)) continue;
    try {
      const fpgaPayload = component.typeId === "digital.generic_fpga" && component.fpga
        ? { ...component.fpga, ...resolveFpgaToolchainConfig() }
        : undefined;
      const response = await state.coreClient.addComponent(
        component.typeId,
        withoutChildPropertyOverrides(component.properties),
        pinsForProjectComponent(component),
        component.id,
        component.label ? [component.label] : [],
        fpgaPayload
      );
      registerCoreIdsForComponent(component.id, component.typeId, response);
      await applyChildPropertyOverridesToCore(response.instanceId, component.properties);
      if (component.typeId === "plc.instance") {
        await publishConfiguredPlcArtifact(component, response.instanceId);
      }
      if (component.typeId === TUNNEL_TYPE_ID) {
        const name = String(component.properties.name ?? "");
        if (name) await state.coreClient.setTunnelName(response.instanceId, component.pins[0]?.id ?? "pin", "", name);
      }
    } catch (err) {
      reportCoreWarning(`recriar "${component.typeId}" (${component.id})`, err);
    }
  }

  // Bloco CLP com projeto IEC só tem pinos no Core depois de carregar o programa; sem build em cache
  // (sessão nova) os fios dele esperam a reconstrução que o Rodar faz depois de compilar, em vez de
  // falhar aqui com um aviso por fio.
  const plcWithoutProgram = new Set(state.schematicState.components
    .filter(component => component.typeId === "plc.instance" && component.plc?.iecProjectRef && !loadedPlcArtifactHashByComponentId.has(component.id))
    .map(component => component.id));
  for (const wire of electricalEdgesForProject({ wires: state.schematicState.topology.conductors, topologyNodes: state.schematicState.topology.nodes })) {
    if (plcWithoutProgram.has(endpointId(wire.from)) || plcWithoutProgram.has(endpointId(wire.to))) continue;
    const a = resolveWireEndpoint(endpointId(wire.from), endpointPinId(wire.from));
    const b = resolveWireEndpoint(endpointId(wire.to), endpointPinId(wire.to));
    if (!a || !b) continue;
    try {
      await state.coreClient.connectWire(a.instanceId, a.pinId, b.instanceId, b.pinId);
    } catch (err) {
      reportCoreWarning(`recriar fio "${wire.id}"`, err);
    }
  }

  for (const listener of coreRebuiltListeners) {
    try { await listener(); } catch (err) { reportCoreWarning("religar consumidores após reconstruir o circuito", err); }
  }

  if (runningBeforeRebuild && mcuTargetCoreIdByComponentId.size > 0 && restartSimulationHandler) {
    // MCUs recriados nascem sem firmware: um simples run() deixava o ESP32 parado. O caminho do
    // botão Run carrega o firmware; agendado para depois desta mutação (ele próprio enfileira
    // mutações no Core e esperaria por esta).
    const restart = restartSimulationHandler;
    setTimeout(() => {
      void restart().catch((err) => reportCoreWarning("reiniciar simulação após reconstruir o circuito", err));
    }, 0);
  } else if (runningBeforeRebuild) {
    try {
      await state.coreClient.run();
      startVoltageReadoutPolling();
      setSimulationStatus("running");
      void pollInstrumentReadouts();
      void pollWireVoltages();
    } catch (err) {
      reportCoreWarning("reiniciar simulação após reconstruir o circuito", err);
    }
  }
}

/** Mesma derivação de `pinsForTypeId`, com fallback extra pro snapshot `subcircuitRef.
 * lastKnownPinIds` quando o typeId de um bloco genérico de subcircuito ainda não está resolvido no
 * catálogo desta sessão (arquivo referenciado por caminho ainda não localizado/registrado) -- sem
 * isto, reabrir um projeto com o arquivo ausente sintetizaria pinos genéricos (`pin-1`/`pin-2`) e os
 * fios salvos ficariam órfãos, perdendo a identidade elétrica que tinham antes de fechar o projeto.
 * Aceita tanto `ProjectComponent` (`.lsproj`) quanto `WebviewComponentModel` (já em memória) --
 * as duas têm `typeId`/`subcircuitRef?` no mesmo shape, e ambas precisam do mesmo fallback ao
 * reconstruir pinos pro Core (`rebuildCoreFromSchematicState` reconstrói do zero a cada rebuild). */
export function pinsForProjectComponent(component: {
  typeId: string;
  subcircuitRef?: { lastKnownPinIds?: string[] };
  deviceRef?: { lastKnownPinIds?: string[] };
  properties?: Record<string, unknown>;
  fpga?: { ports: FpgaPortSpec[] };
  plc?: { exportedIo?: Array<{ ioId: string }> };
}): Array<{ id: string; x: number; y: number }> {
  // `digital.generic_fpga` tem `pinCount: 0` fixo no catálogo (o pinset real só é conhecido por
  // instância, depois de "Analyze VHDL" -- ver fpga/fpgaPins.ts) -- pinsForTypeId nunca acertaria
  // isso sozinho.
  if (component.typeId === "digital.generic_fpga" && component.fpga) {
    return buildFpgaPins(component.fpga.ports);
  }
  if (component.typeId === "plc.instance") {
    return (component.plc?.exportedIo ?? []).map((io, index) => ({ id: io.ioId, x: 0, y: index * 12 }));
  }
  // Placeholder do importador SimulIDE: não existe no catálogo, então o fallback genérico abaixo
  // sintetizaria sempre "pin-1"/"pin-2" (2 pinos fixos), descartando qualquer fio para um
  // componente original com mais (ou outros nomes) de pino. `__ui_simulidePinIds` é gravado pelo
  // conversor com os IDs LOCAIS de pino realmente referenciados pelos fios preservados.
  if (component.typeId === SIMULIDE_UNRESOLVED_TYPE_ID) {
    const raw = component.properties?.__ui_simulidePinIds;
    if (typeof raw === "string") {
      try {
        const ids: unknown = JSON.parse(raw);
        if (Array.isArray(ids)) {
          return ids
            .filter((id): id is string => typeof id === "string" && id.length > 0)
            .map((id, index) => ({ id, x: 0, y: index * 12 }));
        }
      } catch {
        // Propriedade corrompida/editada manualmente -- cai no fallback genérico abaixo.
      }
    }
    return [];
  }
  // HART (`peripherals.udp`) tem seus pinos de canvas derivados de
  // `hartVariablesJson` diretamente dentro de `pinsForTypeId` (mesma assinatura `(typeId,
  // properties)` que já recebe aqui) -- ver o branch lá, não precisa de um segundo aqui.
  const descriptor = state.schematicState.catalog.find((item) => item.typeId === component.typeId);
  const lastKnownPinIds = component.subcircuitRef?.lastKnownPinIds ?? component.deviceRef?.lastKnownPinIds;
  if (!descriptor && lastKnownPinIds && lastKnownPinIds.length > 0) {
    return lastKnownPinIds.map((id, index) => ({ id, x: 0, y: index * 12 }));
  }
  return pinsForTypeId(component.typeId, component.properties);
}
