import * as vscode from "vscode";
import * as fs from "fs";
import * as path from "path";
import * as crypto from "crypto";
import * as net from "net";
import { execFile, spawn } from "child_process";
import { fileExists, readJsonFile } from "../pathUtils";
import { logSimulation } from "../diagnostics/simulationLog";
import { resolveCoreExecutablePath } from "../core/coreExecutable";
import {
  groupsIncludeAdministrators,
  isMachineNetworkConfigCurrent,
  linuxLabNetworkCommand,
  machineGatewayPort,
  MachineNetworkConfig,
  REQUIRED_NETWORK_INFRASTRUCTURE,
  setupFailureSummary,
  shouldOfferMachineNetworkSetup,
} from "./machineNetworkState";
import { openReleaseAsset, readBody, type ReleaseAssetSource } from "./releaseAssets";

/** A rede do LasecSimul, uma só para todos os usuários do computador: no Windows o driver TAP-Windows6, a placa
 * LasecSimul TAP (10.42.0.1) e o gateway (LasecSimul.NetworkGateway.exe, uma tarefa do sistema), que liga os ESP32
 * simulados a este computador e à internet; no Linux, a interface lasecsimul0, o NAT e o serviço (lab-network.sh).
 * Ver docs/17-modos-de-rede-esp32.md.
 *
 * A extensão (instalada pelo Marketplace) não pode instalar isso sozinha: precisa de administrador. Quando a rede falta
 * ou é mais antiga que a que esta versão precisa (`REQUIRED_NETWORK_INFRASTRUCTURE`), ela pergunta; com
 * consentimento, baixa o setup.exe da release do GitHub da própria versão, confere o SHA-256 de `SHA256SUMS.txt` e o
 * executa elevado só com `--provision-network`. Quem não é administrador recebe o aviso para pedir a um. Uma
 * atualização da extensão que não muda a rede não pergunta nada.
 *
 * Pré-requisito operacional: a release `vX.Y.Z` precisa existir publicamente no GitHub (`RELEASE_REPO`) com
 * `lasecsimul-X.Y.Z-win32-x64-setup.exe` e `SHA256SUMS.txt` (scripts/package-release.js e
 * .github/workflows/package-installers.yml). */

const RELEASE_REPO = "LASEC-UFU/LasecSimul";
/** A versão da rede cuja oferta o usuário dispensou (antes da rede única, a versão da extensão). */
const DISMISSED_INFRASTRUCTURE_KEY = "lasecsimul.network.setupDismissedForInfrastructure";
/** Código de saída do Win32 (`ERROR_CANCELLED`) que o script PowerShell de elevação repassa quando o
 * usuário nega o prompt de UAC -- distinto de uma falha real do instalador, pra mostrar uma mensagem
 * apropriada em vez de "erro desconhecido". */
const UAC_CANCELLED_EXIT_CODE = 1223;

function machineNetworkConfigPath(): string {
  if (process.platform === "linux") return "/usr/local/lib/lasecsimul/network.json";
  return path.join(process.env.ProgramData ?? "C:\\ProgramData", "LasecSimul", "network.json");
}

function machineProgramDataSetupLogPath(): string {
  return path.join(process.env.ProgramData ?? "C:\\ProgramData", "LasecSimul", "setup.log");
}

function readMachineSetupLogTail(maxCharacters = 12000): string {
  try {
    const log = fs.readFileSync(machineProgramDataSetupLogPath(), "utf8").trim();
    return log.length > maxCharacters ? log.slice(-maxCharacters) : log;
  } catch {
    return "";
  }
}

/** Checagem leve (sem elevação, sem `netsh`/`schtasks`): só decide se vale OFERECER a instalação. A verificação
 * completa (TAP, tarefa, endereço, registro) é a de `LasecSimul.Setup.exe --machine-status`; uma instalação quebrada
 * de outro jeito é reparada pelo comando `lasecsimul.network.installMachineSetup`. */
function isMachineNetworkInfraCurrent(): boolean {
  return isMachineNetworkConfigCurrent(readMachineNetworkConfig());
}

/** A porta do gateway desta máquina, para o Core. */
export function installedGatewayPort(): number {
  return machineGatewayPort(readMachineNetworkConfig());
}

/** A rede está instalada e atende esta versão (o Core liga os ESP32 ao gateway). */
export function machineNetworkInstalled(): boolean {
  return isMachineNetworkInfraCurrent();
}

function readMachineNetworkConfig(): MachineNetworkConfig | undefined {
  const configPath = machineNetworkConfigPath();
  if (!fileExists(configPath)) return undefined;
  try {
    return readJsonFile(configPath) as MachineNetworkConfig;
  } catch {
    return undefined;
  }
}

function openSetupLog(): void {
  void vscode.window.showTextDocument(vscode.Uri.file(machineProgramDataSetupLogPath()));
}

function extensionVersion(context: vscode.ExtensionContext): string {
  const packageJson = context.extension.packageJSON as { version?: string };
  return packageJson.version ?? "0.0.0";
}

const RELEASE_SOURCE: ReleaseAssetSource = { repo: RELEASE_REPO };

async function downloadText(version: string, fileName: string): Promise<string> {
  return (await readBody(await openReleaseAsset(RELEASE_SOURCE, version, fileName))).toString("utf8");
}

async function downloadToFile(version: string, fileName: string, destinationPath: string): Promise<void> {
  const response = await openReleaseAsset(RELEASE_SOURCE, version, fileName);
  await fs.promises.mkdir(path.dirname(destinationPath), { recursive: true });
  await new Promise<void>((resolve, reject) => {
    const fileStream = fs.createWriteStream(destinationPath);
    response.on("error", reject);
    fileStream.on("error", reject);
    fileStream.on("finish", () => fileStream.close(() => resolve()));
    response.pipe(fileStream);
  });
}

function sha256OfFile(filePath: string): Promise<string> {
  return new Promise((resolve, reject) => {
    const hash = crypto.createHash("sha256");
    const stream = fs.createReadStream(filePath);
    stream.on("data", (chunk) => hash.update(chunk));
    stream.on("end", () => resolve(hash.digest("hex")));
    stream.on("error", reject);
  });
}

/** Mesmo formato que `scripts/package-release.js` escreve: `"<hash>  <nome-do-arquivo>"`, uma linha
 * por artefato. */
function findExpectedHash(sumsText: string, fileName: string): string | undefined {
  for (const rawLine of sumsText.split(/\r?\n/)) {
    const parts = rawLine.trim().split(/\s+/);
    if (parts.length >= 2 && parts[parts.length - 1] === fileName) return parts[0]?.toLowerCase();
  }
  return undefined;
}

interface ElevatedRunResult {
  code: number;
  stderr: string;
}

/** Node não tem um equivalente de `ProcessStartInfo.Verb = "runas"` (usado pelo próprio
 * `Program.cs::RunElevated` em C#) -- o caminho padrão pra pedir elevação UAC a partir de um processo
 * Node no Windows é delegar a um `Start-Process -Verb RunAs` do PowerShell. Roda só com
 * `--provision-network` (nunca sem argumentos): a extensão já está instalada por definição -- este
 * fluxo cobre apenas a etapa de máquina (TAP e gateway), pulando a reinstalação do `.vsix` que o
 * `Program.cs::Main()` sem argumentos faria. */
function runElevatedProvisioning(exePath: string): Promise<ElevatedRunResult> {
  const escapedExePath = exePath.replace(/'/g, "''");
  const script = [
    "try {",
    `  $p = Start-Process -FilePath '${escapedExePath}' -ArgumentList '--provision-network' -Verb RunAs -Wait -PassThru -ErrorAction Stop;`,
    "  exit $p.ExitCode",
    "} catch {",
    "  Write-Error $_.Exception.Message",
    `  exit ${UAC_CANCELLED_EXIT_CODE}`,
    "}",
  ].join("\n");

  return new Promise((resolve, reject) => {
    const child = spawn(
      "powershell.exe",
      ["-NoLogo", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", script],
      { windowsHide: true }
    );
    let stderr = "";
    child.stderr?.on("data", (chunk: Buffer) => { stderr += chunk.toString("utf8"); });
    child.on("error", reject);
    child.on("exit", (code) => resolve({ code: code ?? 1, stderr: stderr.trim() }));
  });
}

async function downloadAndVerifySetupExe(context: vscode.ExtensionContext, version: string): Promise<string> {
  const assetName = `lasecsimul-${version}-win32-x64-setup.exe`;
  const sumsText = await downloadText(version, "SHA256SUMS.txt");
  const expectedHash = findExpectedHash(sumsText, assetName);
  if (!expectedHash) {
    throw new Error(`SHA256SUMS.txt da release v${version} não tem uma entrada para "${assetName}".`);
  }

  const exePath = path.join(context.globalStorageUri.fsPath, "machine-setup", version, assetName);
  const cachedIsValid = fileExists(exePath) && (await sha256OfFile(exePath)) === expectedHash;
  if (!cachedIsValid) {
    await downloadToFile(version, assetName, exePath);
    const actualHash = await sha256OfFile(exePath);
    if (actualHash !== expectedHash) {
      await fs.promises.rm(exePath, { force: true });
      throw new Error(`Checksum SHA-256 não confere para "${assetName}" (esperado ${expectedHash}, obtido ${actualHash}).`);
    }
  }
  return exePath;
}

async function installMachineNetworkInfra(context: vscode.ExtensionContext, version: string): Promise<void> {
  await vscode.window.withProgress(
    {
      location: vscode.ProgressLocation.Notification,
      title: "LasecSimul: instalando a rede do LasecSimul",
      cancellable: false,
    },
    async (progress) => {
      progress.report({ message: `Baixando lasecsimul-${version}-win32-x64-setup.exe...` });
      const exePath = await downloadAndVerifySetupExe(context, version);

      progress.report({ message: "Aguardando elevação administrativa (UAC)..." });
      const result = await runElevatedProvisioning(exePath);

      if (result.code === UAC_CANCELLED_EXIT_CODE) {
        logSimulation("warning", "Elevação administrativa negada; a rede do LasecSimul não foi instalada.", { stage: "network-setup" });
        return;
      }
      if (result.code !== 0) {
        const setupLog = readMachineSetupLogTail();
        if (setupLog) {
          result.stderr = [
            result.stderr,
            `Diagnóstico do instalador (${machineProgramDataSetupLogPath()}):\n${setupLog}`,
          ].filter(Boolean).join("\n");
        }
        throw new Error(result.stderr || `LasecSimul.Setup.exe --provision-network retornou código ${result.code}.`);
      }
      // Conferido pelo que a extensao le na proxima vez: sem isso, uma instalacao que nao gravasse a versao certa
      // voltaria a ser oferecida a cada abertura, sem dizer por que.
      if (!isMachineNetworkInfraCurrent()) {
        const config = readMachineNetworkConfig();
        throw new Error(
          `o instalador terminou, mas ${machineNetworkConfigPath()} registra a rede ` +
            `${config?.infrastructureVersion ?? "nenhuma"} (esperada ${REQUIRED_NETWORK_INFRASTRUCTURE} ou mais nova).`
        );
      }
      logSimulation(
        "info",
        "Rede do LasecSimul instalada: os ESP32 alcançam este computador e a internet. Recarregue a janela para usá-la.",
        { stage: "network-setup", notify: true }
      );
    }
  );
}

/** No Linux não há driver nem download: o script que vem na extensão cria a interface, o NAT e o
 * serviço. Roda num terminal à vista, onde o `sudo` pede a senha. */
function installLinuxLabNetwork(context: vscode.ExtensionContext, version: string): void {
  const packaged = context.asAbsolutePath(path.join("bundled", "network", "lab-network.sh"));
  const script = fileExists(packaged)
    ? packaged
    : path.resolve(context.extensionPath, "..", "packaging", "linux-network", "lab-network.sh");
  const terminal = vscode.window.createTerminal({ name: "LasecSimul: rede" });
  terminal.show();
  terminal.sendText(linuxLabNetworkCommand({ script, core: resolveCoreExecutablePath(context.extensionPath), version }));
}

/** Quem não é administrador não consegue instalar (a elevação pede a senha de um): só fica sabendo. */
function windowsUserIsAdministrator(): Promise<boolean> {
  return new Promise((resolve) => {
    execFile("whoami.exe", ["/groups", "/fo", "csv", "/nh"], { windowsHide: true }, (error, stdout) => {
      // Sem resposta, pergunta como antes: o UAC decide.
      resolve(error ? true : groupsIncludeAdministrators(stdout));
    });
  });
}

const WITHOUT_NETWORK =
  "Sem ela, o ESP32 tem internet, mas este computador não o alcança (ping, HTTP, nome .local).";

/** Pergunta e, com consentimento, instala -- usado tanto pelo gatilho automático (`activate()`, quando a rede falta ou
 * é mais antiga que a necessária) quanto pelo comando manual `lasecsimul.network.installMachineSetup` (sempre pergunta,
 * sem a recusa guardada -- ação explícita do usuário). */
async function offerInstall(context: vscode.ExtensionContext, version: string, options: { allowDismiss: boolean }): Promise<void> {
  const dontAskAgain = "Não perguntar novamente";
  if (process.platform === "win32" && !(await windowsUserIsAdministrator())) {
    const choice = await vscode.window.showInformationMessage(
      "A rede do LasecSimul precisa ser instalada (ou atualizada) por um administrador deste computador, uma vez para " +
        `todos os usuários: basta ele abrir o VS Code e aceitar a instalação. ${WITHOUT_NETWORK}`,
      ...(options.allowDismiss ? [dontAskAgain] : [])
    );
    if (choice === dontAskAgain) await context.globalState.update(DISMISSED_INFRASTRUCTURE_KEY, REQUIRED_NETWORK_INFRASTRUCTURE);
    return;
  }

  const install = "Instalar agora";
  const later = "Mais tarde";
  const buttons = options.allowDismiss ? [install, later, dontAskAgain] : [install, later];
  const choice = await vscode.window.showInformationMessage(
    process.platform === "linux"
      ? "A rede do LasecSimul liga os ESP32 simulados a este computador e à internet: uma interface de rede, NAT e um " +
        "serviço, uma vez para todos os usuários. Deseja instalar agora? Abre um terminal e pede a senha de administrador " +
        `(sudo). ${WITHOUT_NETWORK}`
      : "A rede do LasecSimul liga os ESP32 simulados a este computador e à internet: o driver TAP-Windows6, uma placa de " +
        "rede virtual e um gateway, uma vez para todos os usuários. Deseja baixar e instalar agora " +
        `(lasecsimul-${version}-win32-x64-setup.exe, da release v${version} no GitHub)? Isso exige administrador (UAC). ` +
        WITHOUT_NETWORK,
    ...buttons
  );

  if (choice === dontAskAgain) {
    await context.globalState.update(DISMISSED_INFRASTRUCTURE_KEY, REQUIRED_NETWORK_INFRASTRUCTURE);
    return;
  }
  if (choice !== install) return;
  if (process.platform === "linux") {
    installLinuxLabNetwork(context, version);
    return;
  }
  // Outra janela do VS Code (ou outro usuário) pode ter instalado enquanto esta pergunta esperava.
  if (options.allowDismiss && isMachineNetworkInfraCurrent()) {
    void vscode.window.showInformationMessage("A rede do LasecSimul já foi instalada (por outra janela ou outro usuário).");
    return;
  }

  try {
    await installMachineNetworkInfra(context, version);
  } catch (err) {
    const detail = err instanceof Error ? err.message : String(err);
    logSimulation("error", `Falha ao instalar a rede do LasecSimul: ${detail}`, { stage: "network-setup" });
    // A janela do instalador fecha; o motivo fica aqui, com o registro completo a um clique.
    const summary = setupFailureSummary(readMachineSetupLogTail()) ?? detail.split(/\r?\n/)[0];
    const open = "Abrir o registro do instalador";
    if (await vscode.window.showErrorMessage(`A instalação da rede do LasecSimul falhou: ${summary}`, open) === open) openSetupLog();
  }
}

/** Chamado (fire-and-forget) na ativação da extensão: oferece a rede a todos, no Windows e no Linux, quando ela falta ou
 * é mais antiga que a necessária, a não ser que o usuário tenha dispensado esta versão da rede. Com a rede atual,
 * confere se o gateway responde. */
export function maybeOfferMachineNetworkSetup(context: vscode.ExtensionContext): void {
  if (process.platform !== "win32" && process.platform !== "linux") return;
  const version = extensionVersion(context);
  const infrastructureCurrent = isMachineNetworkInfraCurrent();
  const shouldOffer = shouldOfferMachineNetworkSetup({
    platform: process.platform,
    infrastructureCurrent,
    dismissedInfrastructure: context.globalState.get<number>(DISMISSED_INFRASTRUCTURE_KEY),
  });
  if (shouldOffer) {
    void offerInstall(context, version, { allowDismiss: true });
    return;
  }
  if (infrastructureCurrent) void warnWhenGatewayIsDown(context, version, installedGatewayPort());
}

/** O gateway roda como serviço do sistema. Parado, o Core põe o ESP32 na rede interna do QEMU (McuController.cpp),
 * onde o computador não chega nele: ping, HTTP e `.local` falham sem nenhum erro. Foi o que aconteceu com a tarefa
 * agendada antiga, que o Windows encerrava depois de 72 h. A tarefa nova religa o gateway a cada minuto: só avisa
 * quem continua sem ele depois disso. */
async function warnWhenGatewayIsDown(context: vscode.ExtensionContext, version: string, port: number): Promise<void> {
  const retryMs = 75_000;
  if (await gatewayAnswers(port)) return;
  await new Promise((resolve) => setTimeout(resolve, retryMs));
  if (await gatewayAnswers(port)) return;
  const message =
    `A rede do LasecSimul não está ativa: o gateway do LasecSimul não responde na porta ${port}. ` +
    "O ESP32 fica na rede interna do QEMU e o computador não o alcança (ping, HTTP, nome .local).";
  logSimulation("warning", message, { stage: "network-setup" });
  const repair = "Reparar a rede";
  if (await vscode.window.showWarningMessage(message, repair) === repair) {
    await offerInstall(context, version, { allowDismiss: false });
  }
}

function gatewayAnswers(port: number, timeoutMs = 1000): Promise<boolean> {
  return new Promise((resolve) => {
    const socket = net.connect({ host: "127.0.0.1", port });
    const done = (answers: boolean): void => {
      socket.destroy();
      resolve(answers);
    };
    socket.setTimeout(timeoutMs, () => done(false));
    socket.once("connect", () => done(true));
    socket.once("error", () => done(false));
  });
}

/** Comando manual (Command Palette) pra instalar/reparar a infraestrutura de rede mesmo fora do
 * gatilho automático -- por exemplo, depois de "Não perguntar novamente", ou pra reparar uma
 * instalação que ficou incompleta sem esperar o próximo restart do VS Code. */
export function registerMachineNetworkSetupCommand(context: vscode.ExtensionContext): vscode.Disposable {
  return vscode.commands.registerCommand("lasecsimul.network.installMachineSetup", async () => {
    if (process.platform !== "win32" && process.platform !== "linux") {
      vscode.window.showInformationMessage("A rede do LasecSimul só existe no Windows e no Linux.");
      return;
    }
    await offerInstall(context, extensionVersion(context), { allowDismiss: false });
  });
}
