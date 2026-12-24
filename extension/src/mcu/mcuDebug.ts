import { execFile } from "child_process";
import * as fs from "fs";
import * as net from "net";
import * as path from "path";
import * as vscode from "vscode";
import { lastLoadedFirmwareByCoreId, state } from "../state";
import { freezeSimulationForDebugger, onSimulationStatusChange, stopSimulation, thawSimulationForDebugger } from "../core/coreLifecycle";
import { logSimulation } from "../diagnostics/simulationLog";
import { ARM_CORTEX_M, elfEntryAddress, entryFunction, findGdb, findSymbolFiles, GdbChip, gdbChipOf, hasSourceLine, isKnownGdbName } from "./gdbTools";
import { collectMcuFirmwareTargets, McuCommandOptions, McuFirmwareTarget } from "./mcuCommands";

/**
 * Depurar o firmware (GDB) com a simulação junto.
 *
 * O tempo simulado anda com o relógio do chip: com o chip parado num breakpoint o Core espera por ele, e
 * a simulação é pausada no ponto exato -- o circuito mostra o que o programa fez até a linha em que parou.
 * Tudo que faz o chip andar, inclusive um passo, solta o Core antes (senão o passo travaria na primeira
 * instrução que depende do circuito, um digitalWrite).
 *
 * O firmware é carregado quando a sessão do VS Code começa, e não antes: assim o botão "Reiniciar" do
 * depurador, que recomeça a sessão com a mesma configuração, também reinicia o chip com o .bin atual.
 */

export interface McuDebugOptions extends McuCommandOptions {
  /** Inicia a simulação parada, sem carregar o firmware do MCU `debuggedTargetId`. true = está rodando. */
  startSimulation: (debuggedTargetId: string) => Promise<boolean>;
}

const CPPTOOLS = "ms-vscode.cpptools";
const GDB_INSTALL_HELP = "https://docs.platformio.org/en/latest/integration/ide/vscode.html";
/** Do clique em Depurar ao chip parado na primeira instrução, num computador lento. */
const CHIP_START_TIMEOUT_S = 60;

/** O que esta extensão acrescenta à configuração `cppdbg`, e recebe de volta em cada (re)início. */
interface DebuggedChip { targetId: string; port: number }

interface DebugSession {
  session: vscode.DebugSession;
  stopped: boolean;
  /** Encerrada pelo botão "Reiniciar": a simulação continua, só o chip recomeça. */
  restarting: boolean;
}

const debugSessions = new Map<string, DebugSession>();
let debugOptions: McuDebugOptions | undefined;

/** Pedidos do depurador que fazem o chip executar. */
const RUN_REQUESTS = new Set(["continue", "next", "stepIn", "stepOut", "goto", "reverseContinue", "stepBack"]);

function debuggedChip(session: vscode.DebugSession): DebuggedChip | undefined {
  return session.configuration.lasecsimulChip as DebuggedChip | undefined;
}

function freeTcpPort(): Promise<number> {
  return new Promise((resolve, reject) => {
    const server = net.createServer();
    server.once("error", reject);
    server.listen(0, "127.0.0.1", () => {
      const address = server.address();
      if (!address || typeof address === "string") { server.close(); reject(new Error("porta GDB indisponível")); return; }
      const port = address.port;
      server.close((error) => error ? reject(error) : resolve(port));
    });
  });
}

/** O ELF ao lado do firmware; pergunta só quando não há nenhum, ou há vários sem como escolher. */
async function selectSymbolFile(firmwarePath: string): Promise<string | undefined> {
  const candidates = findSymbolFiles(firmwarePath);
  if (candidates.length === 1) return candidates[0];
  if (candidates.length > 1) {
    const picked = await vscode.window.showQuickPick(
      candidates.map((file) => ({ label: path.basename(file), description: path.dirname(file), file })),
      { placeHolder: "Qual arquivo tem os símbolos deste firmware?" });
    return picked?.file;
  }
  const choice = await vscode.window.showWarningMessage(
    "Não achei o arquivo .elf ao lado do firmware. Sem ele o depurador não sabe ligar o programa às linhas do código. " +
    "No PlatformIO ele fica em .pio/build/<placa>/firmware.elf.", { modal: true }, "Procurar o .elf...");
  if (!choice) return undefined;
  const picked = await vscode.window.showOpenDialog({
    canSelectMany: false,
    defaultUri: vscode.Uri.file(path.dirname(firmwarePath)),
    openLabel: "Usar estes símbolos",
    filters: { "Firmware com símbolos": ["elf", "axf", "out"] },
  });
  return picked?.[0]?.fsPath;
}

/** A extensão C/C++ da Microsoft fala com o GDB. Oferece instalar quando falta. */
async function ensureCppTools(): Promise<boolean> {
  if (vscode.extensions.getExtension(CPPTOOLS)) return true;
  const choice = await vscode.window.showWarningMessage(
    "Para depurar o firmware é preciso a extensão C/C++ da Microsoft.", { modal: true }, "Instalar");
  if (!choice) return false;
  try {
    await vscode.window.withProgress({ location: vscode.ProgressLocation.Notification, title: "Instalando a extensão C/C++..." },
      () => vscode.commands.executeCommand("workbench.extensions.installExtension", CPPTOOLS));
  } catch (err) {
    void vscode.window.showErrorMessage(`Não consegui instalar a extensão C/C++: ${err instanceof Error ? err.message : String(err)}`);
    return false;
  }
  for (let attempt = 0; attempt < 50 && !vscode.extensions.getExtension(CPPTOOLS); attempt++)
    await new Promise((resolve) => setTimeout(resolve, 200));
  if (vscode.extensions.getExtension(CPPTOOLS)) return true;
  void vscode.window.showInformationMessage("Extensão C/C++ instalada. Recarregue a janela e rode \"Debug Firmware\" de novo.");
  return false;
}

async function ensureGdb(chip: GdbChip): Promise<string | undefined> {
  const configured = vscode.workspace.getConfiguration("lasecsimul.debug").get<string>("gdbPath", "");
  const found = findGdb(configured, chip);
  if (found) return found;
  const wrongSetting = configured.trim() !== "" && !isKnownGdbName(configured);
  const comesWith = chip === ARM_CORTEX_M
    ? "Ele vem com o PlatformIO (plataforma ST STM32), com o STM32CubeIDE e com o Arm GNU Toolchain, junto com o compilador."
    : "Ele vem com o PlatformIO, com o ESP-IDF e com a Arduino IDE, junto com o compilador desse chip.";
  const choice = await vscode.window.showErrorMessage(
    wrongSetting ? `O GDB configurado em lasecsimul.debug.gdbPath não existe: ${configured}`
      : `Não achei o GDB do ${chip.name} (${chip.gdb}). ${comesWith}`,
    { modal: true }, "Abrir o ajuste", "Como instalar");
  if (choice === "Abrir o ajuste") await vscode.commands.executeCommand("workbench.action.openSettings", "lasecsimul.debug.gdbPath");
  else if (choice) await vscode.env.openExternal(vscode.Uri.parse(GDB_INSTALL_HELP));
  return undefined;
}

async function selectTarget(options: McuDebugOptions, targetId: string | undefined): Promise<McuFirmwareTarget | undefined> {
  const targets = collectMcuFirmwareTargets(options);
  if (targetId !== undefined) {
    const target = targets.find((entry) => entry.id === targetId);
    if (!target) void vscode.window.showErrorMessage("Carregue um firmware neste MCU antes de depurar.");
    return target;
  }
  if (targets.length === 0) {
    void vscode.window.showErrorMessage("Nenhum MCU com firmware no esquemático. Carregue um firmware antes de depurar.");
    return undefined;
  }
  if (targets.length === 1) return targets[0];
  const picked = await vscode.window.showQuickPick(
    targets.map((target) => ({ label: target.label, description: target.firmwarePath, target })),
    { placeHolder: "Qual MCU depurar?" });
  return picked?.target;
}

let starting = false;

/** `targetId`: o MCU do menu de contexto (ver McuFirmwareTarget.id); sem ele, pergunta se houver mais de um. */
export async function debugMcuFirmwareCommand(targetId?: string): Promise<void> {
  if (starting || !debugOptions) return;
  starting = true;
  try {
    await startDebugging(debugOptions, targetId);
  } catch (err) {
    reportDebugFailure(err);
  } finally {
    starting = false;
  }
}

function reportDebugFailure(err: unknown): void {
  const message = `Não foi possível depurar o firmware: ${err instanceof Error ? err.message : String(err)}`;
  logSimulation("error", message, { stage: "debug" });
  void vscode.window.showErrorMessage(message);
}

/** Um Cortex-M sai do reset direto no programa: o Reset_Handler tem fonte (compilado com -g)? */
async function startsInSource(gdb: string, symbolFile: string, elf: Buffer): Promise<boolean> {
  const entry = elfEntryAddress(elf);
  if (entry === undefined) return false;
  return new Promise((resolve) => {
    execFile(gdb, ["-nx", "-batch", "-ex", `info line *0x${(entry & ~1).toString(16)}`, symbolFile], { timeout: 15_000, windowsHide: true },
      (_error, stdout) => resolve(hasSourceLine(stdout)));
  });
}

async function startDebugging(options: McuDebugOptions, targetId: string | undefined): Promise<void> {
  const target = await selectTarget(options, targetId);
  if (!target) return;
  if (target.backend === "lqemu") throw new Error("O perfil MCU checked ainda nao oferece depuracao GDB.");
  if (!fs.existsSync(target.firmwarePath)) throw new Error(`o firmware de "${target.label}" não existe mais: ${target.firmwarePath}`);
  const symbolFile = await selectSymbolFile(target.firmwarePath);
  if (!symbolFile || !(await ensureCppTools())) return;
  const chipOfFirmware = gdbChipOf(target.firmwarePath, symbolFile);
  const gdb = await ensureGdb(chipOfFirmware);
  if (!gdb) return;

  for (const { session } of debugSessions.values())
    if (debuggedChip(session)?.targetId === target.id) await vscode.debug.stopDebugging(session);
  if (state.simulationStatus === "stopped" && !(await options.startSimulation(target.id))) return;

  const chip: DebuggedChip = { targetId: target.id, port: await freeTcpPort() };
  const elf = fs.readFileSync(symbolFile);
  const entry = entryFunction(elf, chipOfFirmware);
  // O ESP32 sai do reset na ROM, que não tem fonte, e não no ponto de entrada do ELF.
  const firstStopIsEntry = chipOfFirmware === ARM_CORTEX_M && await startsInSource(gdb, symbolFile, elf);
  logSimulation("info", `Depurando ${target.firmwarePath} (símbolos: ${symbolFile}, GDB: ${gdb})`, { device: target.label, stage: "debug" });
  await vscode.debug.startDebugging(undefined, {
    name: `LasecSimul: ${target.label}`,
    type: "cppdbg",
    request: "launch",
    program: symbolFile,
    cwd: vscode.workspace.workspaceFolders?.[0]?.uri.fsPath ?? path.dirname(symbolFile),
    MIMode: "gdb",
    miDebuggerPath: gdb,
    miDebuggerServerAddress: `127.0.0.1:${chip.port}`,
    // A extensão C/C++ trata a primeira parada que não é de um breakpoint do usuário como a "entrada". Ela
    // procura "main", que o firmware do ESP32 não tem: quem marca a entrada é postRemoteConnectCommands. A parada da
    // própria conexão ela ignora, mas só sem fonte naquele ponto. Com fonte (o Reset_Handler de um STM32) essa já
    // vale como a entrada: sem stopAtEntry ela segue sozinha dali, e para no breakpoint da entrada de verdade.
    stopAtEntry: entry !== undefined && !firstStopIsEntry,
    externalConsole: false,
    setupCommands: [
      { text: "-enable-pretty-printing", ignoreFailures: true },
      { text: `-gdb-set tcp connect-timeout ${CHIP_START_TIMEOUT_S}`, ignoreFailures: true }, // o GDB tenta até o chip estar pronto
    ],
    // Só aqui os símbolos já foram lidos.
    postRemoteConnectCommands: entry ? [{ text: `-break-insert -t ${entry}`, ignoreFailures: true }] : [],
    lasecsimulChip: chip,
  });
}

/** Põe o chip parado na primeira instrução, com o GDB escutando na porta da sessão. */
async function loadChipForDebugger({ targetId, port }: DebuggedChip): Promise<void> {
  if (!debugOptions) return;
  if (state.simulationStatus === "stopped" && !(await debugOptions.startSimulation(targetId))) throw new Error("a simulação não iniciou");
  await thawSimulationForDebugger(); // pausada, ela não deixaria o chip dar o primeiro passo
  const target = collectMcuFirmwareTargets(debugOptions).find((entry) => entry.id === targetId);
  const instanceId = await target?.resolveCoreId();
  if (!state.coreClient || !target || !instanceId) throw new Error("o MCU não está mais na simulação");
  lastLoadedFirmwareByCoreId.delete(instanceId); // o próximo Run normal carrega de novo, sem o depurador
  await state.coreClient.loadMcuFirmware(instanceId, target.firmwarePath, target.qemuBinaryOverride, { gdbPort: port, startPaused: true });
}

async function chipStopped(entry: DebugSession, targetId: string): Promise<void> {
  entry.stopped = true;
  const target = debugOptions && collectMcuFirmwareTargets(debugOptions).find((candidate) => candidate.id === targetId);
  const instanceId = await target?.resolveCoreId();
  if (instanceId) await freezeSimulationForDebugger(instanceId, () => entry.stopped);
}

function chipRuns(entry: DebugSession): void {
  entry.stopped = false;
  void thawSimulationForDebugger();
}

function sessionEnded(session: vscode.DebugSession): void {
  const entry = debugSessions.get(session.id);
  if (!entry) return;
  debugSessions.delete(session.id);
  entry.stopped = false;
  if (!entry.restarting && debugSessions.size === 0) stopSimulation(); // o GDB encerra o chip ao sair
}

export function registerMcuDebugTracking(context: vscode.ExtensionContext, options: McuDebugOptions): void {
  debugOptions = options;
  context.subscriptions.push(vscode.debug.registerDebugAdapterTrackerFactory("cppdbg", {
    createDebugAdapterTracker(session) {
      const chip = debuggedChip(session);
      if (!chip) return undefined;
      const entry: DebugSession = { session, stopped: false, restarting: false };
      return {
        onWillStartSession() {
          debugSessions.set(session.id, entry);
          loadChipForDebugger(chip).catch((err) => {
            reportDebugFailure(err);
            void vscode.debug.stopDebugging(session);
          });
        },
        onWillReceiveMessage(message: { type?: string; command?: string; arguments?: { restart?: boolean } }) {
          if (message.type !== "request") return;
          if (RUN_REQUESTS.has(message.command ?? "")) chipRuns(entry);
          else if ((message.command === "disconnect" || message.command === "terminate") && message.arguments?.restart) entry.restarting = true;
        },
        onDidSendMessage(message: { type?: string; event?: string }) {
          if (message.type !== "event") return;
          if (message.event === "stopped") void chipStopped(entry, chip.targetId);
          else if (message.event === "continued") chipRuns(entry);
        },
      };
    },
  }));
  context.subscriptions.push(vscode.debug.onDidTerminateDebugSession(sessionEnded));
  // Parar a simulação encerra o chip: o depurador sai junto, em vez de ficar esperando uma resposta.
  context.subscriptions.push({ dispose: onSimulationStatusChange((status) => {
    if (status !== "stopped") return;
    for (const { session } of [...debugSessions.values()]) {
      debugSessions.delete(session.id);
      void vscode.debug.stopDebugging(session);
    }
  }) });
}
