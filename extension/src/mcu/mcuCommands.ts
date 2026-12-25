import { spawn } from "child_process";
import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import * as vscode from "vscode";
import { fileExists } from "../pathUtils";
import {
  coreInstanceIdByComponentId,
  lastLoadedFirmwareByCoreId,
  mcuSerialMonitorByKey,
  mcuTargetCoreIdByComponentId,
  state,
} from "../state";
import { InternalComponentSnapshot } from "../ui/webview/messages";
import { WebviewComponentModel } from "../ui/webview/model";
import { logSimulation, reportFirmwareDiagnostic } from "../diagnostics/simulationLog";
import { IpcError } from "../ipc/protocol";
import { chooseCheckedProviderIfMissing, loadCheckedProjectFirmware } from "./checkedMcuFirmware";

export interface McuCommandOptions {
  syncSchematicPanel: () => void;
  reportCoreWarning: (action: string, err: unknown) => void;
  gatherInternalComponentSnapshots: (sourceId: string) => InternalComponentSnapshot[] | undefined;
  /** Manifesto pelo `sourceId`: definição interna (tabela do documento) ou arquivo `.lssubcircuit`. */
  readSourceManifest: (sourceId: string) => Record<string, unknown> | undefined;
  writeSourceManifest: (sourceId: string, manifest: Record<string, unknown>) => Promise<"internal" | "file" | undefined>;
  refreshUnifiedCatalogState: (loadLibrariesInCore: boolean) => Promise<void>;
}

function getComponentById(componentId: string): WebviewComponentModel | undefined {
  return state.schematicState.components.find((component) => component.id === componentId);
}

export function resolveMcuTargetCoreId(componentId: string): string | undefined {
  return mcuTargetCoreIdByComponentId.get(componentId) ?? coreInstanceIdByComponentId.get(componentId);
}

/** O emulador que vem com o LasecSimul para este MCU (`mcuRuntime`, do manifesto do adaptador), a partir de onde a
 * Extension foi carregada: o repositório de desenvolvimento ou `bundled/` num pacote instalado. Sem ele, `undefined`:
 * o Core tenta o nome que o adaptador diz, pelo PATH. Guardado: `extensionPath` não muda durante a sessão. */
const DEFAULT_MCU_RUNTIME = "devices/qemu-esp32/bin/qemu-system-xtensa"; // um adaptador de antes de o manifesto dizer
const bundledRuntimePaths = new Map<string, string | undefined>();

function resolveBundledRuntimePath(mcuTypeId: string | undefined): string | undefined {
  const extensionPath = state.extensionContext?.extensionPath;
  if (!extensionPath) return undefined;
  const runtime = state.schematicState.catalog.find((entry) => entry.typeId === mcuTypeId)?.mcuRuntime ?? DEFAULT_MCU_RUNTIME;
  if (!bundledRuntimePaths.has(runtime)) {
    const file = path.join(...runtime.split("/")) + (process.platform === "win32" ? ".exe" : "");
    bundledRuntimePaths.set(runtime, [path.join(extensionPath, "..", file), path.join(extensionPath, "bundled", file)].find(fileExists));
  }
  return bundledRuntimePaths.get(runtime);
}

/** `qemuBinaryOverride` das propriedades do componente MCU: o valor digitado pelo usuário ganha; vazio, vale o
 * emulador que vem com o LasecSimul para aquele chip. */
function resolveQemuBinaryOverride(properties: Record<string, unknown>, mcuTypeId: string | undefined): string | undefined {
  const configured = typeof properties.qemuBinaryOverride === "string" ? properties.qemuBinaryOverride.trim() : "";
  return configured || resolveBundledRuntimePath(mcuTypeId);
}

/** Runtime settings for an MCU inside a subcircuit belong to the outer project instance. */
function exposedMcuRuntimePropertyKey(innerComponentId: string, name: "firmwarePath" | "qemuBinaryOverride"): string {
  return `__ui_exposedMcu_${encodeURIComponent(innerComponentId)}_${name}`;
}

function exposedMcuRuntimeProperty(
  outerProperties: Record<string, unknown>,
  innerComponentId: string,
  name: "firmwarePath" | "qemuBinaryOverride"
): string {
  const value = outerProperties[exposedMcuRuntimePropertyKey(innerComponentId, name)];
  return typeof value === "string" ? value.trim() : "";
}

function setExposedMcuRuntimeProperty(
  outerComponentId: string,
  innerComponentId: string,
  name: "firmwarePath" | "qemuBinaryOverride",
  value: string,
  options: McuCommandOptions
): void {
  const propertyKey = exposedMcuRuntimePropertyKey(innerComponentId, name);
  state.schematicState = {
    ...state.schematicState,
    components: state.schematicState.components.map((entry) =>
      entry.id === outerComponentId
        ? { ...entry, properties: { ...entry.properties, [propertyKey]: value } }
        : entry
    ),
  };
  options.syncSchematicPanel();
}

function resolveSourceIdForComponent(componentId: string): string | undefined {
  const component = getComponentById(componentId);
  if (!component) return undefined;
  return state.schematicState.catalog.find((entry) => entry.typeId === component.typeId)?.registeredSourceId;
}

export function resolveSubcircuitChildCoreId(outerComponentId: string, innerComponentId: string): Promise<string | undefined> {
  const outerCoreId = coreInstanceIdByComponentId.get(outerComponentId);
  if (!state.coreClient || !outerCoreId) return Promise.resolve(undefined);
  return state.coreClient.getSubcircuitChildInstanceId(outerCoreId, innerComponentId).catch(() => undefined);
}

/** Atualiza `lastLoadedFirmwareByCoreId` (ver `state.ts`) depois de um push BEM-SUCEDIDO de
 * `loadMcuFirmware` -- chamado tanto por "Carregar firmware" (push imediato, só quando a simulação já
 * está rodando) quanto por `ensureAllMcuFirmwareUpToDate` (antes de "Run"). Sem isto no caminho de
 * "Carregar firmware", trocar o `.bin` enquanto já rodando e depois Parar/Rodar de novo recarregaria
 * o MESMO arquivo à toa no próximo Run (a marca nunca teria sido registrada) -- inofensivo (mesmo
 * arquivo, sem efeito elétrico diferente), mas um refresh desnecessário que o pedido explicitamente
 * quer evitar. Falha silenciosa em `fs.statSync` (arquivo sumiu entre o push e aqui, janela minúscula)
 * -- não vale abortar um push que já teve sucesso por causa disso; o próximo Run só vai re-verificar.
 */
function recordFirmwareLoaded(coreId: string, firmwarePath: string): void {
  try {
    const stat = fs.statSync(firmwarePath);
    lastLoadedFirmwareByCoreId.set(coreId, { path: firmwarePath, mtimeMs: stat.mtimeMs, size: stat.size });
  } catch {
    lastLoadedFirmwareByCoreId.delete(coreId);
  }
}

/** Pára o polling e some com o painel na Webview (`opened:false`) -- usado tanto pelo botão "×"
 * (`requestCloseMcuSerialMonitor`) quanto pelas limpezas em lote abaixo. */
export function closeMcuSerialMonitorByKey(key: string): void {
  const monitor = mcuSerialMonitorByKey.get(key);
  if (!monitor) return;
  clearInterval(monitor.timer);
  mcuSerialMonitorByKey.delete(key);
  state.schematicPanel?.postMessage({ version: 1, type: "mcuSerialMonitorStatus", key, label: monitor.label, portLabel: monitor.portLabel, opened: false, online: false });
}

export function closeMcuSerialMonitor(componentId: string, usartIndex?: number): void {
  for (const key of [...mcuSerialMonitorByKey.keys()]) {
    const parts = key.split(":");
    const currentComponentId = parts[0];
    const currentUsartIndex = parts[parts.length - 1];
    if (currentComponentId !== componentId) continue;
    if (usartIndex !== undefined && Number(currentUsartIndex) !== usartIndex) continue;
    closeMcuSerialMonitorByKey(key);
  }
}

export function closeAllMcuSerialMonitors(): void {
  for (const key of [...mcuSerialMonitorByKey.keys()]) closeMcuSerialMonitorByKey(key);
}

export function updateBoardOverlayPropertyCommand(
  outerComponentId: string,
  innerComponentId: string,
  name: string,
  value: string | number | boolean,
  options: McuCommandOptions
): void {
  // O `value` de um controle gráfico é estado de tela: o widget não existe no Core.
  if (persistBoardOverlayOperatorWrite(outerComponentId, innerComponentId, name, value, options) === "graphical") return;
  if (!state.coreClient) return;
  const coreId = coreInstanceIdByComponentId.get(outerComponentId);
  if (!coreId) return;
  state.coreClient
    .setSubcircuitChildProperty(coreId, innerComponentId, name, value)
    .catch((err) => options.reportCoreWarning(`atualizar "${innerComponentId}.${name}" (Modo Placa)`, err));
}

/**
 * Operador num controle HMI exposto (slider, botão, setpoint dentro de um subsistema/subcircuito):
 * o valor escrito no componente-alvo interno fica na INSTÂNCIA (`@interno.prop`, o mesmo lugar das
 * Propriedades exportadas, ver `childPropertyOverrides.ts`) e vai junto quando o projeto é salvo --
 * reabrir o projeto recria o filho já com ele (`applyChildPropertyOverridesToCore`). Só o alvo de
 * processo é gravado: o `value` do próprio controle gráfico é estado de tela.
 */
function persistBoardOverlayOperatorWrite(
  outerComponentId: string,
  innerComponentId: string,
  name: string,
  value: string | number | boolean,
  options: McuCommandOptions
): "graphical" | "persisted" | "unchanged" | undefined {
  const outer = getComponentById(outerComponentId);
  const sourceId = resolveSourceIdForComponent(outerComponentId);
  if (!outer || !sourceId) return undefined;
  const inner = options.gatherInternalComponentSnapshots(sourceId)?.find((entry) => entry.id === innerComponentId);
  if (!inner) return undefined;
  // (`graphical` do catálogo não serve: uma constante de processo também é marcada assim)
  if (inner.typeId.startsWith("graphics.")) return "graphical";
  const key = `@${innerComponentId}.${name}`;
  if (outer.properties[key] === value) return "unchanged";
  state.schematicState = {
    ...state.schematicState,
    components: state.schematicState.components.map((entry) =>
      entry.id === outerComponentId ? { ...entry, properties: { ...entry.properties, [key]: value } } : entry
    ),
  };
  options.syncSchematicPanel();
  state.schematicPanel?.setDirty(true);
  return "persisted";
}

export async function chooseMcuFirmwareCommand(componentId: string, options: McuCommandOptions): Promise<void> {
  const component = getComponentById(componentId);
  if (!component) return;
  if (component.typeId === "mcu.checked" && state.simulationStatus !== "stopped") {
    options.reportCoreWarning("selecionar firmware checked", new Error("Pare a simulacao antes de trocar o firmware MCU checked."));
    return;
  }
  const picked = await vscode.window.showOpenDialog({
    canSelectMany: false,
    filters: { Firmware: component.typeId === "mcu.checked" ? ["bin", "elf"] : ["bin", "elf", "hex"] },
    title: `Selecionar firmware para ${component.label}`,
  });
  const selected = picked?.[0];
  if (!selected) return;
  if (component.typeId === "mcu.checked" && !(await chooseCheckedProviderIfMissing(component.checkedMcu?.profile))) return;

  const firmwarePath = selected.fsPath;
  const qemuBinaryOverride = component.typeId === "mcu.checked" ? undefined : resolveQemuBinaryOverride(component.properties, component.typeId);
  state.schematicState = {
    ...state.schematicState,
    components: state.schematicState.components.map((entry) =>
      entry.id === componentId
        ? { ...entry, properties: { ...entry.properties, firmwarePath } }
        : entry
    ),
  };
  options.syncSchematicPanel();

  if (state.simulationStatus === "running") {
    const targetCoreId = resolveMcuTargetCoreId(componentId);
    if (state.coreClient && targetCoreId) {
      try {
        await state.coreClient.loadMcuFirmware(targetCoreId, firmwarePath, qemuBinaryOverride);
        recordFirmwareLoaded(targetCoreId, firmwarePath);
      } catch (err) {
        options.reportCoreWarning(`carregar firmware de "${component.label}"`, err);
      }
    }
  }
}

export async function chooseExposedMcuFirmwareCommand(
  outerComponentId: string,
  innerComponentId: string,
  options: McuCommandOptions
): Promise<void> {
  const sourceId = resolveSourceIdForComponent(outerComponentId);
  const inner = sourceId ? options.gatherInternalComponentSnapshots(sourceId)?.find((entry) => entry.id === innerComponentId) : undefined;
  const label = inner?.label ?? innerComponentId;
  const picked = await vscode.window.showOpenDialog({
    canSelectMany: false,
    filters: { Firmware: ["bin", "elf", "hex"] },
    title: `Selecionar firmware para ${label}`,
  });
  const selected = picked?.[0];
  if (!selected || !sourceId) return;

  const firmwarePath = selected.fsPath;
  const outer = getComponentById(outerComponentId);
  const configuredQemu = outer
    ? exposedMcuRuntimeProperty(outer.properties, innerComponentId, "qemuBinaryOverride")
    : "";
  const qemuBinaryOverride = configuredQemu || resolveQemuBinaryOverride(inner?.properties ?? {}, inner?.typeId);
  setExposedMcuRuntimeProperty(outerComponentId, innerComponentId, "firmwarePath", firmwarePath, options);

  if (state.simulationStatus === "running") {
    const targetCoreId = await resolveSubcircuitChildCoreId(outerComponentId, innerComponentId);
    if (state.coreClient && targetCoreId) {
      try {
        await state.coreClient.loadMcuFirmware(targetCoreId, firmwarePath, qemuBinaryOverride);
        recordFirmwareLoaded(targetCoreId, firmwarePath);
      } catch (err) {
        options.reportCoreWarning(`carregar firmware de "${label}"`, err);
      }
    }
  }
}

export interface McuFirmwareTarget {
  /** Estável enquanto o projeto está aberto: id do componente, ou "instância/componente interno". */
  id: string;
  label: string;
  firmwarePath: string;
  qemuBinaryOverride: string | undefined;
  backend?: "lqemu";
  checkedMcu?: WebviewComponentModel["checkedMcu"];
  resolveCoreId: () => Promise<string | undefined>;
}

export function mcuFirmwareTargetId(componentId: string, innerComponentId?: string): string {
  return innerComponentId === undefined ? componentId : `${componentId}/${innerComponentId}`;
}

/** O arquivo do firmware de um componente. Relativo, vale a partir da pasta do projeto: assim um exemplo leva o seu
 * firmware junto. */
function projectFirmwarePath(value: unknown): string {
  const firmware = typeof value === "string" ? value.trim() : "";
  if (!firmware || path.isAbsolute(firmware) || !state.currentProjectFilePath) return firmware;
  return path.resolve(path.dirname(state.currentProjectFilePath), firmware);
}

function isMcuHostTypeId(typeId: string): boolean {
  return state.schematicState.catalog.find((entry) => entry.typeId === typeId)?.mcuHost === true;
}

/** Um item por MCU/CPU emulado no esquemático atual -- direto (`mcu-adapter` solto no circuito
 * principal) OU exposto dentro de uma instância de subcircuito (`registeredSourceKind ===
 * "subcircuit-file"`, ex: ESP32 dentro do DevKitC) -- INCLUI hosts ainda sem `firmwarePath`
 * configurado (`firmwarePath: ""`), ao contrário de `collectMcuFirmwareTargets` (que filtra esses
 * fora). Traversal única compartilhada entre `collectMcuFirmwareTargets` e a checagem de "MCU sem
 * firmware" de `ensureAllMcuFirmwareUpToDate` -- percorrer os dois ramos (direto vs. exposto em
 * subcircuito) separadamente duplicaria a lógica e divergiria com o tempo. */
function collectMcuHostEntries(options: McuCommandOptions): McuFirmwareTarget[] {
  const entries: McuFirmwareTarget[] = [];
  for (const component of state.schematicState.components) {
    const catalogEntry = state.schematicState.catalog.find((entry) => entry.typeId === component.typeId);
    if (catalogEntry?.registeredSourceKind === "subcircuit-file") {
      // Runtime settings prefer the outer project instance. The inner value remains only as a
      // compatibility fallback for third-party subcircuits created by older releases.
      const sourceId = catalogEntry.registeredSourceId;
      const innerComponents = sourceId ? options.gatherInternalComponentSnapshots(sourceId) : undefined;
      if (!innerComponents) continue;
      for (const inner of innerComponents) {
        if (!isMcuHostTypeId(inner.typeId)) continue;
        const instanceFirmwarePath = exposedMcuRuntimeProperty(component.properties, inner.id, "firmwarePath");
        const instanceQemuOverride = exposedMcuRuntimeProperty(component.properties, inner.id, "qemuBinaryOverride");
        entries.push({
          id: mcuFirmwareTargetId(component.id, inner.id),
          label: inner.label,
          firmwarePath: projectFirmwarePath(instanceFirmwarePath || inner.properties.firmwarePath),
          qemuBinaryOverride: instanceQemuOverride || resolveQemuBinaryOverride(inner.properties, inner.typeId),
          resolveCoreId: () => resolveSubcircuitChildCoreId(component.id, inner.id),
        });
      }
      continue;
    }
    if (component.typeId !== "mcu.checked" && !isMcuHostTypeId(component.typeId)) continue;
    entries.push({
      id: mcuFirmwareTargetId(component.id),
      label: component.label,
      firmwarePath: projectFirmwarePath(component.properties.firmwarePath),
      qemuBinaryOverride: component.typeId === "mcu.checked" ? undefined : resolveQemuBinaryOverride(component.properties, component.typeId),
      ...(component.typeId === "mcu.checked" ? { backend: "lqemu" as const, checkedMcu: component.checkedMcu } : {}),
      resolveCoreId: () => Promise.resolve(resolveMcuTargetCoreId(component.id)),
    });
  }
  return entries;
}

/** Emuladores já abertos nesta sessão por `warmMcuRuntimes`. */
const warmedRuntimes = new Set<string>();

/** Abre uma vez, em segundo plano e com prioridade baixa, o emulador de cada MCU do projeto que acabou de abrir. Na
 * primeira partida depois de instalar ou atualizar, o antivírus examina o executável e as DLLs: 2,1 s num servidor com
 * o Defender (docs/78), bem mais num notebook lento, e era o Run que pagava. Com `--version` o emulador só carrega e
 * sai, sem montar máquina. Uma vez por emulador e por sessão; projeto sem MCU não abre nada. Serve a qualquer emulador
 * que o adaptador do MCU indique (`mcuRuntime`). */
export function warmMcuRuntimes(options: McuCommandOptions): void {
  for (const { qemuBinaryOverride: runtime } of collectMcuHostEntries(options)) {
    if (!runtime || !path.isAbsolute(runtime) || warmedRuntimes.has(runtime)) continue;
    warmedRuntimes.add(runtime);
    try {
      const started = Date.now();
      const child = spawn(runtime, ["--version"], { stdio: "ignore", windowsHide: true });
      child.on("error", () => undefined); // sem aquecimento: o Run faz o mesmo trabalho
      child.on("exit", (code) => logSimulation(code === 0 ? "info" : "warning",
        `Emulador preparado para o Run em ${Date.now() - started} ms: ${runtime}`, { stage: "firmware" }));
      if (child.pid !== undefined) {
        try { os.setPriority(child.pid, os.constants.priority.PRIORITY_LOW); } catch { /* já terminou */ }
      }
    } catch {
      // idem
    }
  }
}

/** Um alvo por MCU/CPU emulado no esquemático atual COM firmware configurado -- usado por
 * `ensureAllMcuFirmwareUpToDate` (chamado antes de "Run", ver `extension.ts::
 * runSimulationWithFirmwareCheck`) e pelo comando de depuração GDB (`mcuDebug.ts`). Substitui os
 * antigos comandos manuais "Recarregar firmware" (removidos do menu 2026-07-09): o recarregamento
 * agora é sempre automático, nunca uma ação que o usuário precisa lembrar de clicar. */
export function collectMcuFirmwareTargets(options: McuCommandOptions): McuFirmwareTarget[] {
  return collectMcuHostEntries(options).filter((entry) => entry.firmwarePath.length > 0);
}

const FIRMWARE_DIAGNOSTIC_KEY = "firmware";

/** Roda ANTES de "Run" (`extension.ts::runSimulationWithFirmwareCheck`) -- BLOQUEIA a simulação (nunca
 * deixa rodar "no escuro") em dois casos: (1) algum MCU/CPU emulado no esquemático não tem
 * `firmwarePath` configurado -- achado real: sem isto, `collectMcuFirmwareTargets` (que só enxerga
 * hosts COM firmware) simplesmente ignorava o MCU inteiro, e "Run" seguia em frente com o MCU
 * parado/sem responder, SEM NENHUM feedback de por quê; (2) pra cada MCU COM firmware configurado,
 * confirma que o arquivo ainda existe, compara `mtime`+tamanho contra o que foi efetivamente empurrado
 * da ÚLTIMA vez pra ESSA instância do Core (`lastLoadedFirmwareByCoreId`, ver `state.ts`) e só chama
 * `loadMcuFirmware` de novo quando algo mudou -- nunca a cada Run incondicionalmente (evitaria
 * reiniciar o processo QEMU sem necessidade, mais lento e reseta o estado do firmware à toa). MCU
 * ainda sem instância no Core (`resolveCoreId` undefined -- circuito nunca foi construído, ou
 * subcircuito ainda não expandiu) é silenciosamente ignorado aqui: nada pra recarregar ainda,
 * `rebuildCoreFromSchematicState` não carrega firmware sozinho (`firmwarePath`/`qemuBinaryOverride`
 * são propriedades "UI-only", ver `coreLifecycle.ts::isUiOnlyRuntimeProperty`) -- por isso mesmo TODA
 * instância nova precisa passar por aqui pelo menos uma vez, o que já acontece automaticamente (nunca
 * está em `lastLoadedFirmwareByCoreId` ainda). Toda falha já é logada (canal de saída + painel de
 * Problemas + status bar, ver `diagnostics/simulationLog.ts`) ANTES de devolver -- o chamador só
 * decide se aborta o Run, sem precisar formatar mensagem nenhuma de novo.
 * `debuggedTargetId`: este MCU fica para o depurador carregar (`mcuDebug.ts`), parado na primeira instrução. */
export async function ensureAllMcuFirmwareUpToDate(options: McuCommandOptions, debuggedTargetId?: string): Promise<{ ok: true } | { ok: false; message: string }> {
  const entries = collectMcuHostEntries(options);
  if (entries.some(entry => entry.checkedMcu?.profile === "stm32f411ce") &&
      entries.filter(entry => entry.checkedMcu?.profile === "stm32f411ce" || entry.checkedMcu?.profile === "sam3x-pio-clock").length > 1) {
    const message = "O perfil STM32F411CE experimental suporta um MCU ARM checked por execucao. Clocks independentes ainda nao estao disponiveis.";
    logSimulation("error", message, { stage: "firmware" });
    reportFirmwareDiagnostic(state.currentProjectFilePath, FIRMWARE_DIAGNOSTIC_KEY, message);
    return { ok: false, message };
  }
  if (entries.filter(entry => entry.checkedMcu?.profile === "sam3x-pio-clock").length > 1) {
    const message = "O perfil SAM3X experimental suporta um MCU por execucao. Clocks independentes de varios SAM3X ainda nao estao disponiveis.";
    logSimulation("error", message, { stage: "firmware" });
    reportFirmwareDiagnostic(state.currentProjectFilePath, FIRMWARE_DIAGNOSTIC_KEY, message);
    return { ok: false, message };
  }
  const missingFirmware = entries.filter((entry) => entry.firmwarePath.length === 0);
  if (missingFirmware.length > 0) {
    const labels = missingFirmware.map((entry) => entry.label).join(", ");
    const message = `Nenhum firmware selecionado para: ${labels}. Configure o firmware antes de rodar a simulação.`;
    logSimulation("error", message, { stage: "firmware" });
    reportFirmwareDiagnostic(state.currentProjectFilePath, FIRMWARE_DIAGNOSTIC_KEY, message);
    return { ok: false, message };
  }

  for (const target of entries) {
    if (!fileExists(target.firmwarePath)) {
      const message = `Firmware não encontrado: ${target.firmwarePath}`;
      logSimulation("error", message, { device: target.label, stage: "firmware" });
      reportFirmwareDiagnostic(state.currentProjectFilePath, FIRMWARE_DIAGNOSTIC_KEY, `${target.label}: ${message}`);
      return { ok: false, message: `Firmware de "${target.label}" não encontrado: ${target.firmwarePath}` };
    }
    let stat: fs.Stats;
    try {
      stat = fs.statSync(target.firmwarePath);
    } catch (err) {
      const message = `Não foi possível acessar o firmware: ${err instanceof Error ? err.message : String(err)}`;
      logSimulation("error", message, { device: target.label, stage: "firmware" });
      reportFirmwareDiagnostic(state.currentProjectFilePath, FIRMWARE_DIAGNOSTIC_KEY, `${target.label}: ${message}`);
      return { ok: false, message: `Não foi possível acessar o firmware de "${target.label}": ${err instanceof Error ? err.message : String(err)}` };
    }
    if (target.id === debuggedTargetId) continue;
    const targetCoreId = await target.resolveCoreId();
    if (!state.coreClient || !targetCoreId) {
      if (target.backend === "lqemu") return { ok: false, message: `MCU checked sem instancia ativa no Core: ${target.label}` };
      continue;
    }
    const previous = lastLoadedFirmwareByCoreId.get(targetCoreId);
    if (target.backend !== "lqemu" && previous && previous.path === target.firmwarePath && previous.mtimeMs === stat.mtimeMs && previous.size === stat.size) continue;
    try {
      if (target.backend === "lqemu") {
        if (!(await loadCheckedProjectFirmware(state.coreClient, targetCoreId, target.firmwarePath, target.checkedMcu,
          state.currentProjectFilePath ? path.dirname(state.currentProjectFilePath) : process.cwd()))) continue;
      } else {
        await state.coreClient.loadMcuFirmware(targetCoreId, target.firmwarePath, target.qemuBinaryOverride);
        lastLoadedFirmwareByCoreId.set(targetCoreId, { path: target.firmwarePath, mtimeMs: stat.mtimeMs, size: stat.size });
      }
      logSimulation("info", `Firmware carregado: ${target.firmwarePath}`, { device: target.label, stage: "firmware" });
    } catch (err) {
      const detail = await state.coreClient.getMcuLogs(targetCoreId).catch(() => undefined);
      const message = `Falha ao recarregar firmware: ${err instanceof Error ? err.message : String(err)}`;
      logSimulation("error", message, { device: target.label, stage: "firmware", detail: detail ? detail.slice(-2000) : undefined });
      reportFirmwareDiagnostic(state.currentProjectFilePath, FIRMWARE_DIAGNOSTIC_KEY, `${target.label}: ${message}`);
      return { ok: false, message: `Falha ao recarregar firmware de "${target.label}": ${err instanceof Error ? err.message : String(err)}` };
    }
  }
  reportFirmwareDiagnostic(state.currentProjectFilePath, FIRMWARE_DIAGNOSTIC_KEY, undefined);
  return { ok: true };
}

function serialPortLabelForTypeId(typeId: string | undefined, usartIndex: number): string | undefined {
  if (!typeId) return undefined;
  const entry = state.schematicState.catalog.find((item) => item.typeId === typeId);
  return entry?.serialPorts?.find((port) => port.usartIndex === usartIndex)?.label;
}

/** Corpo compartilhado de `openMcuSerialMonitorCommand`/`openExposedMcuSerialMonitorCommand` --
 * diferiam só em como `key`/`label`/`targetCoreId` eram resolvidos, com o resto (painel na Webview,
 * polling a cada 500ms) idêntico e duplicado (achado de auditoria 2026-07-08). `state.coreClient`
 * já verificado não-nulo pelos dois chamadores antes de entrar aqui.
 *
 * Migrado de `vscode.OutputChannel` pra painel na própria Webview (2026-07-22, réplica visual do
 * `SerialMonitor` real do SimulIDE -- ver `renderMcuSerialMonitorWindows`, `main.ts`), e a fonte de
 * dados de `getMcuLogs()` (saída combinada do processo QEMU, nunca separada por UART) pra
 * `uart{N}_tx_monitor_hex`/`uart{N}_rx_monitor_hex` -- propriedades ATÔMICAS de dreno (hex, byte-
 * exato) que `McuComponent::propertyDescriptors()` (Core) expõe por USART, lidas via `getProperty`
 * (RPC genérico já existente, sem verbo IPC novo) e alimentadas por um buffer de monitor fora da
 * banda no próprio módulo USART do adaptador (`EspAdapter.cpp::UsartState::txMonitor`/`rxMonitor`,
 * tocado quando um frame completa TX/RX) -- equivalente direto ao `SerialMonitor` real do SimulIDE,
 * que lê pelo mesmo `UsartModule` do MCU, sem exigir fio nenhum. */
function openSerialMonitor(key: string, label: string, serialPortLabel: string, targetCoreId: string, usartIndex: number, canWrite = true): void {
  const status = (online: boolean, error?: string): void => {
    state.schematicPanel?.postMessage({ version: 1, type: "mcuSerialMonitorStatus", key, label, portLabel: serialPortLabel, opened: true, online, canWrite, ...(error ? { error } : {}) });
  };

  const existing = mcuSerialMonitorByKey.get(key);
  if (existing) {
    if (existing.targetCoreId === targetCoreId && (existing.canWrite ?? true) === canWrite) {
      status(state.simulationStatus !== "stopped");return;
    }
    closeMcuSerialMonitorByKey(key);
  }

  const txProperty = `uart${usartIndex}_tx_monitor_hex`;
  const rxProperty = `uart${usartIndex}_rx_monitor_hex`;
  let polling = false;
  let droppedTx = 0, droppedRx = 0;
  let registration: ReturnType<typeof mcuSerialMonitorByKey.get>;
  const poll = async (): Promise<void> => {
    if (polling || mcuSerialMonitorByKey.get(key) !== registration) return;
    polling = true;
    try {
      // Each property destructively drains its own queue. A busy/error on the
      // other side must never discard an already successful drain.
      for (const [direction, property] of [["tx", txProperty], ["rx", rxProperty]] as const) {
        try {
          const dataHex = await state.coreClient!.getProperty(targetCoreId, property);
          if (mcuSerialMonitorByKey.get(key) !== registration) return;
          if (typeof dataHex === "string" && dataHex)
            state.schematicPanel?.postMessage({ version: 1, type: "mcuSerialMonitorData", key, direction, dataHex });
        } catch (error) { if (!(error instanceof IpcError && error.code === "busy")) throw error; }
      }
      let overflow: string | undefined;
      if (!canWrite) {
        const [tx, rx] = await Promise.all([
          state.coreClient!.getProperty(targetCoreId, `uart${usartIndex}_tx_monitor_dropped_count`),
          state.coreClient!.getProperty(targetCoreId, `uart${usartIndex}_rx_monitor_dropped_count`),
        ]);
        droppedTx = Math.max(droppedTx, Number(tx));droppedRx = Math.max(droppedRx, Number(rx));
        if (droppedTx || droppedRx) overflow = `Buffer do monitor excedido: ${droppedTx} bytes TX e ${droppedRx} bytes RX.`;
      }
      if (mcuSerialMonitorByKey.get(key) !== registration) return;
      status(state.simulationStatus !== "stopped", overflow);
    } catch (err) {
      if (mcuSerialMonitorByKey.get(key) !== registration) return;
      // [FIX] getProperty IPC head-of-line blocking (2026-08-28) -- "busy" is the Scheduler
      // mutex being transiently held, not a real fault: skip this sample silently (no status()
      // call at all, so the last-published UI state is preserved untouched) and let the next
      // 500ms tick retry naturally. Never mark offline/log/burst-retry for this specific code.
      if (err instanceof IpcError && err.code === "busy") return;
      status(state.simulationStatus !== "stopped", err instanceof Error ? err.message : String(err));
    } finally { polling = false; }
  };

  const timer = setInterval(() => void poll(), 500);
  registration = { timer, label, portLabel: serialPortLabel, targetCoreId, usartIndex, canWrite };
  mcuSerialMonitorByKey.set(key, registration);
  status(state.simulationStatus !== "stopped");
  void poll();
}

/** Caixa de envio do Monitor Serial (achado 2026-07-22, completando o par com a leitura acima) --
 * `dataHex` chega já codificado pela Webview (mesmo padrão de `requestSerialTerminalWrite`); aqui
 * só resolve `targetCoreId`/`usartIndex` a partir de `key` (cacheados em `mcuSerialMonitorByKey`
 * na abertura do painel, ver `openSerialMonitor` acima) e escreve na propriedade write-only
 * `uart{N}_rx_inject_hex` (`McuComponent::propertyDescriptors()`, Core) -- injeta os bytes direto
 * no RX real da USART via `QemuModule::injectRxBytes` (mcu_abi.h minor 7), sem exigir fio nenhum,
 * equivalente a digitar no SerialMonitor real do SimulIDE. Silenciosamente ignora um `key` sem
 * painel aberto (painel pode ter fechado entre o clique e a resposta). */
export function writeMcuSerialMonitorCommand(key: string, dataHex: string): void {
  const monitor = mcuSerialMonitorByKey.get(key);
  if (!monitor || !state.coreClient) return;
  if (monitor.canWrite === false) { void vscode.window.showErrorMessage("Esta porta permite observar os bytes. O envio pelo monitor ainda nao esta disponivel.");return; }
  void state.coreClient
    .setProperty(monitor.targetCoreId, `uart${monitor.usartIndex}_rx_inject_hex`, dataHex)
    .catch((error) => vscode.window.showErrorMessage(`Monitor serial: ${error instanceof Error ? error.message : String(error)}`));
}

/** Motivo específico de "Monitor serial indisponível" -- achado ao vivo 2026-07-22: a mensagem
 * genérica não distinguia "simulação não conectada ao Core" de "componente sem porta serial
 * declarada", deixando o usuário sem pista nenhuma de qual das 4 pré-condições falhou. */
function serialMonitorUnavailableReason(
  hasCoreClient: boolean, hasTargetCoreId: boolean, hasComponent: boolean, hasSerialPortLabel: boolean
): string {
  if (!hasComponent) return "Componente não encontrado no esquemático.";
  if (!hasCoreClient) return "O Core não está conectado -- rode a simulação (▶) e tente de novo.";
  if (!hasTargetCoreId) return "Este componente ainda não foi sincronizado com o Core -- rode a simulação (▶) e tente de novo.";
  if (!hasSerialPortLabel) return "Este componente não declara essa porta serial no catálogo.";
  return "Monitor serial indisponível para este componente.";
}

export function openMcuSerialMonitorCommand(componentId: string, usartIndex: number): void {
  const targetCoreId = resolveMcuTargetCoreId(componentId);
  const component = getComponentById(componentId);
  const checkedPort = component?.typeId === "mcu.checked" ? component.checkedSerialPorts?.find(port => port.usartIndex === usartIndex) : undefined;
  const serialPortLabel = component?.typeId === "mcu.checked" ? checkedPort?.label : serialPortLabelForTypeId(component?.typeId, usartIndex);
  if (!state.coreClient || !targetCoreId || !component || !serialPortLabel) {
    vscode.window.showWarningMessage(
      serialMonitorUnavailableReason(Boolean(state.coreClient), Boolean(targetCoreId), Boolean(component), Boolean(serialPortLabel))
    );
    return;
  }
  openSerialMonitor(`${componentId}:${usartIndex}`, component.label, serialPortLabel, targetCoreId, usartIndex, checkedPort?.canInjectRx ?? true);
}

export async function openExposedMcuSerialMonitorCommand(
  outerComponentId: string,
  innerComponentId: string,
  usartIndex: number,
  options: McuCommandOptions
): Promise<void> {
  const sourceId = resolveSourceIdForComponent(outerComponentId);
  const inner = sourceId ? options.gatherInternalComponentSnapshots(sourceId)?.find((entry) => entry.id === innerComponentId) : undefined;
  const label = inner?.label ?? innerComponentId;
  const serialPortLabel = serialPortLabelForTypeId(inner?.typeId, usartIndex);
  const targetCoreId = await resolveSubcircuitChildCoreId(outerComponentId, innerComponentId);
  if (!state.coreClient || !targetCoreId || !serialPortLabel) {
    vscode.window.showWarningMessage(
      serialMonitorUnavailableReason(Boolean(state.coreClient), Boolean(targetCoreId), true, Boolean(serialPortLabel))
    );
    return;
  }
  openSerialMonitor(`${outerComponentId}:${innerComponentId}:${usartIndex}`, label, serialPortLabel, targetCoreId, usartIndex);
}

export async function requestBoardOverlayDataCommand(
  componentId: string,
  sourceId: string,
  options: McuCommandOptions
): Promise<void> {
  if (!state.schematicPanel) return;
  const snapshots = options.gatherInternalComponentSnapshots(sourceId);
  if (!snapshots) return;
  const outer = getComponentById(componentId);
  const items = snapshots.map((original) => {
    // Valores gravados na instância (`@interno.prop`: Propriedades exportadas e operação dos
    // controles expostos) valem sobre os da definição também para a tela.
    const prefix = `@${original.id}.`;
    const overrides = outer ? Object.entries(outer.properties).filter(([key]) => key.startsWith(prefix)) : [];
    const item = overrides.length === 0 ? original : {
      ...original,
      properties: { ...original.properties, ...Object.fromEntries(overrides.map(([key, value]) => [key.slice(prefix.length), value])) },
    } as typeof original;
    if (!outer || !isMcuHostTypeId(item.typeId)) return item;
    const firmwarePath = exposedMcuRuntimeProperty(outer.properties, item.id, "firmwarePath");
    const qemuBinaryOverride = exposedMcuRuntimeProperty(outer.properties, item.id, "qemuBinaryOverride");
    if (!firmwarePath && !qemuBinaryOverride) return item;
    return {
      ...item,
      properties: {
        ...item.properties,
        ...(firmwarePath ? { firmwarePath } : {}),
        ...(qemuBinaryOverride ? { qemuBinaryOverride } : {}),
      },
    };
  });
  state.schematicPanel.postMessage({ version: 1, type: "boardOverlayData", componentId, items });
}

export async function updateExposedComponentPropertyCommand(
  outerComponentId: string,
  sourceId: string | undefined,
  innerComponentId: string,
  name: string,
  value: string | number | boolean,
  options: McuCommandOptions
): Promise<void> {
  if (!state.extensionContext || !sourceId) return;
  const runtimeInnerTypeId = options.gatherInternalComponentSnapshots(sourceId)?.find((entry) => entry.id === innerComponentId)?.typeId;
  const isRuntimeOnlyMcuProperty =
    (name === "firmwarePath" || name === "qemuBinaryOverride") &&
    runtimeInnerTypeId !== undefined &&
    isMcuHostTypeId(runtimeInnerTypeId);
  if (isRuntimeOnlyMcuProperty) {
    setExposedMcuRuntimeProperty(outerComponentId, innerComponentId, name, String(value), options);
    await requestBoardOverlayDataCommand(outerComponentId, sourceId, options);
    return;
  }

  const json = options.readSourceManifest(sourceId);
  if (!json) return;

  if (Array.isArray(json.components)) {
    json.components = json.components.map((entry) => {
      if (typeof entry !== "object" || entry === null) return entry;
      const component = entry as Record<string, unknown>;
      if (component.id !== innerComponentId) return component;
      const properties = typeof component.properties === "object" && component.properties !== null
        ? (component.properties as Record<string, unknown>)
        : {};
      return { ...component, properties: { ...properties, [name]: value } };
    });
  }

  // Subsistema interno: a definição muda na tabela do documento (todas as instâncias seguem).
  const written = await options.writeSourceManifest(sourceId, json);
  if (!written) return;
  if (written === "internal") options.syncSchematicPanel();

  updateBoardOverlayPropertyCommand(outerComponentId, innerComponentId, name, value, options);
  await requestBoardOverlayDataCommand(outerComponentId, sourceId, options);
}

export async function updateBoardOverlayVisualCommand(
  sourceId: string,
  innerComponentId: string,
  x: number,
  y: number,
  options: McuCommandOptions
): Promise<void> {
  if (!state.extensionContext) return;
  const json = options.readSourceManifest(sourceId);
  if (!json) return;

  // Escreve em `exposedComponents[]` (schemaVersion 3, `catalog/subcircuitDocument.ts`) -- só x/y
  // mudam aqui (este comando só cobre arrasto no overlay do circuito principal, nunca rotação/
  // espelhamento/escala, ajustáveis dentro de "Abrir Subcircuito", Modo Símbolo). Preserva
  // rotação/espelhamento/escala/camada já salvos, cria a entrada com os padrões de sempre só se
  // ainda não existir (nunca deveria acontecer -- só se expõe algo que já tinha entrada -- mas
  // nunca quebra o arrasto se acontecer).
  if (Array.isArray(json.exposedComponents)) {
    const existing = json.exposedComponents.find(
      (entry): entry is Record<string, unknown> => typeof entry === "object" && entry !== null && (entry as Record<string, unknown>).componentId === innerComponentId
    );
    const updatedEntry = { rotation: 0, flipH: false, flipV: false, scale: 1, layer: 0, ...existing, componentId: innerComponentId, x, y };
    json.exposedComponents = existing
      ? json.exposedComponents.map((entry) => (entry === existing ? updatedEntry : entry))
      : [...json.exposedComponents, updatedEntry];
  } else {
    json.exposedComponents = [{ componentId: innerComponentId, x, y, rotation: 0, flipH: false, flipV: false, scale: 1, layer: 0 }];
  }

  const written = await options.writeSourceManifest(sourceId, json);
  if (written === "internal") options.syncSchematicPanel();
  else if (written === "file") await options.refreshUnifiedCatalogState(true);
}
