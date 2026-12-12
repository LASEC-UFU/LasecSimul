import * as vscode from "vscode";
import { logSimulation } from "../diagnostics/simulationLog";
import { listHostSerialPorts } from "./hostPorts";
import {
  createVirtualPort,
  listVirtualPorts,
  normalizeVirtualPortName,
  removeVirtualPort,
  virtualPortAddress,
  VirtualPortError,
  virtualPortsAvailable,
} from "./virtualPorts";

/** Interface das portas seriais virtuais (ver `virtualPorts.ts`): pergunta o nome, cria/remove (no
 * Windows, com uma confirmação do UAC) e avisa onde o outro programa deve se conectar. */

let extensionPath = "";
let remembered: vscode.Memento | undefined;

/** Portas a recriar ao abrir o VS Code: no Windows o driver as mantém depois de reiniciar o PC; nos
 * outros sistemas elas vivem em processos, que acabam com a sessão do usuário. */
const REMEMBERED_PORTS_KEY = "lasecsimul.virtualSerialPorts";

async function rememberPort(name: string, exists: boolean): Promise<void> {
  if (process.platform === "win32" || !remembered) return;
  const others = remembered.get<string[]>(REMEMBERED_PORTS_KEY, []).filter((port) => port !== name);
  await remembered.update(REMEMBERED_PORTS_KEY, exists ? [...others, name] : others);
}

async function restoreRememberedPorts(): Promise<void> {
  if (process.platform === "win32" || !remembered || !canCreateVirtualPorts()) return;
  for (const name of remembered.get<string[]>(REMEMBERED_PORTS_KEY, [])) {
    try {
      await createVirtualPort(extensionPath, name);
    } catch (error) {
      logSimulation("warning", `A porta serial virtual ${name} não foi recriada: ${error instanceof Error ? error.message : String(error)}`,
        { stage: "porta serial virtual" });
    }
  }
}

/** Criar porta virtual só é oferecido quando este pacote consegue criá-la. */
export function canCreateVirtualPorts(): boolean {
  return Boolean(extensionPath) && virtualPortsAvailable(extensionPath);
}

function firstFreeComName(used: readonly string[]): string {
  const taken = new Set(used.map((name) => name.toUpperCase()));
  for (let number = 3; number <= 255; number += 1) if (!taken.has(`COM${number}`)) return `COM${number}`;
  return "COM3";
}

function reportFailure(error: unknown): void {
  const message = error instanceof Error ? error.message : String(error);
  if (error instanceof VirtualPortError && error.setupLog) {
    logSimulation("error", `${message}\n${error.setupLog}`, { stage: "porta serial virtual" });
  }
  void vscode.window.showErrorMessage(message);
}

/** Pergunta o nome (ou usa `suggested`), cria a porta e devolve o nome criado; `undefined` se o
 * usuário desistiu ou a criação falhou (o erro já foi mostrado). */
export async function promptCreateVirtualPort(suggested?: string): Promise<string | undefined> {
  // Several selected components choosing "Criar porta virtual…" at once ask only once.
  if (prompting) return undefined;
  prompting = true;
  try {
    return await promptCreateVirtualPortOnce(suggested);
  } finally {
    prompting = false;
  }
}

let prompting = false;

async function promptCreateVirtualPortOnce(suggested?: string): Promise<string | undefined> {
  if (!canCreateVirtualPorts()) {
    void vscode.window.showErrorMessage(process.platform === "win32"
      ? "Este pacote do LasecSimul não traz o driver de porta virtual (com0com)."
      : "O Core do LasecSimul, que mantém as portas virtuais, não foi encontrado.");
    return undefined;
  }
  const used = await listHostSerialPorts();
  const input = await vscode.window.showInputBox({
    title: "Criar porta serial virtual",
    prompt: "Nome da porta em que o outro programa (PACTware, terminal…) vai se conectar. " +
      (process.platform === "win32"
        ? "O Windows vai pedir permissão de administrador; na primeira vez o LasecSimul também instala o driver."
        : `Nele, use o caminho ${virtualPortAddress("COM3")} (com o nome escolhido no lugar de COM3).`),
    value: suggested ?? firstFreeComName(used),
    validateInput: (value) => {
      const result = normalizeVirtualPortName(value);
      if ("error" in result) return result.error;
      return used.some((port) => port.toUpperCase() === result.name.toUpperCase())
        ? `A porta ${result.name} já existe neste PC.`
        : undefined;
    },
  });
  if (input === undefined) return undefined;
  const normalized = normalizeVirtualPortName(input);
  if ("error" in normalized) return undefined;
  const name = normalized.name;
  try {
    await vscode.window.withProgress(
      { location: vscode.ProgressLocation.Notification, title: `Criando a porta serial virtual ${name}…` },
      () => createVirtualPort(extensionPath, name));
  } catch (error) {
    reportFailure(error);
    return undefined;
  }
  await rememberPort(name, true);
  const address = virtualPortAddress(name);
  logSimulation("info", `Porta serial virtual ${name} criada; o outro programa se conecta em ${address}.`, { stage: "porta serial virtual" });
  void vscode.window.showInformationMessage(`Porta virtual ${name} criada. No outro programa, conecte em ${address}.`);
  return name;
}

/** Oferece criar `name` como porta virtual quando a simulação não consegue abri-la por não existir. */
export async function offerCreateMissingPort(name: string): Promise<boolean> {
  if (!canCreateVirtualPorts() || "error" in normalizeVirtualPortName(name)) return false;
  const ports = await listHostSerialPorts();
  if (ports.some((port) => port.toUpperCase() === name.toUpperCase())) return false;
  const create = "Criar porta virtual";
  const choice = await vscode.window.showWarningMessage(
    `A porta ${name} não existe neste PC. Criar ${name} como porta virtual para outro programa se conectar nela?`, create);
  if (choice !== create) return false;
  return (await promptCreateVirtualPort(name)) !== undefined;
}

async function removeVirtualPortCommand(): Promise<void> {
  const ports = await listVirtualPorts();
  if (ports.length === 0) {
    void vscode.window.showInformationMessage("Não há portas seriais virtuais do LasecSimul neste PC.");
    return;
  }
  const name = await vscode.window.showQuickPick(ports, { title: "Remover porta serial virtual", placeHolder: "Porta a remover" });
  if (!name) return;
  try {
    await vscode.window.withProgress(
      { location: vscode.ProgressLocation.Notification, title: `Removendo a porta serial virtual ${name}…` },
      () => removeVirtualPort(extensionPath, name));
  } catch (error) {
    reportFailure(error);
    return;
  }
  await rememberPort(name, false);
  void vscode.window.showInformationMessage(`Porta virtual ${name} removida.`);
}

export function registerVirtualPortCommands(context: vscode.ExtensionContext): vscode.Disposable[] {
  extensionPath = context.extensionPath;
  remembered = context.globalState;
  void restoreRememberedPorts();
  return [
    vscode.commands.registerCommand("lasecsimul.serial.createVirtualPort", () => promptCreateVirtualPort()),
    vscode.commands.registerCommand("lasecsimul.serial.removeVirtualPort", () => removeVirtualPortCommand()),
  ];
}
