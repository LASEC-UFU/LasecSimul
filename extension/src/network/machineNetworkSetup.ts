import * as vscode from "vscode";
import * as fs from "fs";
import * as path from "path";
import * as crypto from "crypto";
import * as net from "net";
import { spawn } from "child_process";
import { fileExists, readJsonFile } from "../pathUtils";
import { logSimulation } from "../diagnostics/simulationLog";
import { resolveCoreExecutablePath } from "../core/coreExecutable";
import { isMachineNetworkConfigCurrent, linuxLabNetworkCommand, MachineNetworkConfig, setupFailureSummary, shouldOfferMachineNetworkSetup } from "./machineNetworkState";
import { resolveNetworkMode } from "./networkMode";
import { openReleaseAsset, readBody, type ReleaseAssetSource } from "./releaseAssets";

/** Instala sob demanda (a partir da própria Extension, já rodando via Marketplace) o driver
 * TAP-Windows6, a Windows Network Bridge e o `LasecSimul.NetworkGateway.exe` que o modo de rede
 * "lab-bridge" (ver docs/17-modos-de-rede-esp32.md) precisa -- sem isso, publicar a extensão no
 * Marketplace não bastaria pra quem quer esse modo: o `.vsix` sozinho nunca poderia rodar
 * `pnputil`/`netsh bridge`/`schtasks` com elevação. Em vez de exigir que o usuário baixe e rode o
 * `LasecSimul.Setup.exe` manualmente antes de instalar a extensão, a extensão detecta a ausência da
 * infraestrutura, pergunta explicitamente (mesmo espírito da pergunta já feita pelo bootstrapper
 * nativo, `packaging/windows-bootstrapper/Program.cs::ShouldProvisionTapInfrastructure`) e, com
 * consentimento, baixa o `.exe` da release do GitHub correspondente à própria versão da extensão,
 * confere o SHA-256 publicado em `SHA256SUMS.txt` e o executa elevado só com `--provision-network`
 * (pula a reinstalação do `.vsix`, que já está satisfeita por definição -- este código só roda dentro
 * da extensão já instalada).
 *
 * Pré-requisito operacional: a release `vX.Y.Z` correspondente precisa existir publicamente no
 * GitHub (`RELEASE_REPO`) com `lasecsimul-X.Y.Z-win32-x64-setup.exe` e `SHA256SUMS.txt` anexados --
 * é o mesmo par que `scripts/package-release.js` já gera e que o workflow
 * `.github/workflows/package-installers.yml` já publica. Repo precisa ser público: download de asset
 * de release privada sem token autenticado retorna 404. */

const RELEASE_REPO = "LASEC-UFU/LasecSimul";
const DISMISSED_VERSION_KEY = "lasecsimul.network.setupDismissedForVersion";
/** Código de saída do Win32 (`ERROR_CANCELLED`) que o script PowerShell de elevação repassa quando o
 * usuário nega o prompt de UAC -- distinto de uma falha real do instalador, pra mostrar uma mensagem
 * apropriada em vez de "erro desconhecido". */
const UAC_CANCELLED_EXIT_CODE = 1223;
/** O instalador recusa criar uma bridge automaticamente sobre IPv4 estático porque o Windows pode
 * retirar IP/rota da placa física sem transferi-los para BridgeMP. */
const UNSAFE_STATIC_IPV4_EXIT_CODE = 20;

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

/** Checagem leve (sem elevação, sem `netsh`/`schtasks`) só pra decidir se vale a pena OFERECER a
 * instalação -- não substitui a verificação completa que `LasecSimul.Setup.exe --machine-status` faz
 * (TAP, bridge, tarefa agendada, registro). Desde a v0.0.14 exige também a versão exata do produto:
 * uma atualização pelo Marketplace precisa buscar o setup.exe correspondente, mesmo quando TAP e
 * gateway de uma versão anterior já existem. Inconsistências mais sutis ainda podem ser reparadas
 * pelo comando manual `lasecsimul.network.installMachineSetup`. */
function isMachineNetworkInfraCurrent(expectedGatewayPort: number, expectedProductVersion: string): boolean {
  return isMachineNetworkConfigCurrent(
    readMachineNetworkConfig(),
    expectedGatewayPort,
    process.platform === "linux" ? undefined : expectedProductVersion,
  );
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
 * fluxo cobre apenas a etapa de máquina (TAP/bridge/gateway), pulando a reinstalação do `.vsix` que o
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

async function installMachineNetworkInfra(context: vscode.ExtensionContext, version: string, gatewayPort: number): Promise<void> {
  await vscode.window.withProgress(
    {
      location: vscode.ProgressLocation.Notification,
      title: "LasecSimul: instalando driver TAP e infraestrutura de rede",
      cancellable: false,
    },
    async (progress) => {
      progress.report({ message: `Baixando lasecsimul-${version}-win32-x64-setup.exe...` });
      const exePath = await downloadAndVerifySetupExe(context, version);

      progress.report({ message: "Aguardando elevação administrativa (UAC)..." });
      const result = await runElevatedProvisioning(exePath);

      if (result.code === UAC_CANCELLED_EXIT_CODE) {
        logSimulation(
          "warning",
          "Elevação administrativa negada; driver TAP, bridge e gateway não foram instalados.",
          { stage: "network-setup" }
        );
        return;
      }
      if (result.code === UNSAFE_STATIC_IPV4_EXIT_CODE) {
        throw new Error(
          "A placa da rota padrão usa IPv4 estático. A bridge foi recusada antes de alterar a rede " +
            "para evitar que o computador perca o IP. Use o modo \"lab-router\" ou configure a bridge manualmente."
        );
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
      const config = readMachineNetworkConfig();
      if (!isMachineNetworkInfraCurrent(gatewayPort, version)) {
        throw new Error(
          `o instalador terminou, mas ${machineNetworkConfigPath()} registra a versão ` +
            `${config?.productVersion ?? "nenhuma"} e a porta ${config?.gatewayPort ?? "nenhuma"} ` +
            `(esperadas ${version} e ${gatewayPort}).`
        );
      }
      logSimulation(
        "info",
        "Driver TAP, rede roteada e gateway instalados/reparados com sucesso.",
        { stage: "network-setup", notify: true }
      );
      if (config?.natConflict) {
        const message =
          "A rede do laboratório foi instalada, mas o NAT do Windows (WinNAT) já é usado por outra rede " +
          "(Docker, WSL ou Hyper-V): o ESP32 alcança este computador (ping, HTTP, nome .local), mas não a internet. " +
          "Para a internet, remova a outra rede NAT (Get-NetNat no PowerShell) ou use o modo de rede \"isolated\".";
        logSimulation("warning", message, { stage: "network-setup" });
        void vscode.window.showWarningMessage(message);
      }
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
  const networkConfig = vscode.workspace.getConfiguration("lasecsimul.network");
  const terminal = vscode.window.createTerminal({ name: "LasecSimul: rede do laboratório" });
  terminal.show();
  terminal.sendText(linuxLabNetworkCommand({
    script,
    core: resolveCoreExecutablePath(context.extensionPath),
    gatewayPort: networkConfig.get<number>("gatewayPort", 9011),
    namespace: networkConfig.get<number>("namespace", -1),
    version,
  }));
}

/** Pergunta e, com consentimento, instala -- usado tanto pelo gatilho automático (`activate()`,
 * quando a infraestrutura opcional está ausente ou desatualizada) quanto
 * pelo comando manual `lasecsimul.network.installMachineSetup` (sempre pergunta, sem os gates de
 * modo/versão-dispensada -- ação explícita do usuário). */
async function offerInstall(context: vscode.ExtensionContext, version: string, options: { allowDismiss: boolean }): Promise<void> {
  const install = "Instalar agora";
  const later = "Mais tarde";
  const dontAskAgain = "Não perguntar novamente";
  const buttons = options.allowDismiss ? [install, later, dontAskAgain] : [install, later];

  const choice = await vscode.window.showInformationMessage(
    process.platform === "linux"
      ? `O modo de rede "lab-router" precisa de uma interface de rede, NAT e um serviço neste computador. ` +
        `Deseja instalar agora? Abre um terminal e pede a senha de administrador (sudo). Sem isso, a ESP32 usa a rede isolada.`
      : `O LasecSimul pode instalar o suporte ao modo de rede "lab-router": driver TAP-Windows6, TAP roteada privada, NAT e gateway central. Deseja baixar e instalar agora ` +
      `(lasecsimul-${version}-win32-x64-setup.exe, a partir da release v${version} no GitHub)? ` +
      `Isso exige elevação administrativa (UAC). Sem isso, a extensão continua funcionando ` +
      `normalmente no modo "disabled" até a infraestrutura ser instalada.`,
    ...buttons
  );

  if (choice === dontAskAgain) {
    await context.globalState.update(DISMISSED_VERSION_KEY, version);
    return;
  }
  if (choice !== install) return;
  if (process.platform === "linux") {
    installLinuxLabNetwork(context, version);
    return;
  }
  // Outra janela do VS Code pode ter instalado enquanto esta pergunta esperava: cada janela decide ao abrir.
  const gatewayPort = vscode.workspace.getConfiguration("lasecsimul.network").get<number>("gatewayPort", 9011);
  if (options.allowDismiss && isMachineNetworkInfraCurrent(gatewayPort, version)) {
    void vscode.window.showInformationMessage("A rede do laboratório já está instalada nesta versão (por outra janela do VS Code).");
    return;
  }

  try {
    await installMachineNetworkInfra(context, version, gatewayPort);
  } catch (err) {
    const detail = err instanceof Error ? err.message : String(err);
    logSimulation("error", `Falha ao instalar a infraestrutura de rede: ${detail}`, { stage: "network-setup" });
    // A janela do instalador fecha; o motivo fica aqui, com o registro completo a um clique.
    const summary = setupFailureSummary(readMachineSetupLogTail()) ?? detail.split(/\r?\n/)[0];
    const open = "Abrir o registro do instalador";
    if (await vscode.window.showErrorMessage(`A instalação da rede do laboratório falhou: ${summary}`, open) === open) openSetupLog();
  }
}

/** Chamado (fire-and-forget) na ativação da extensão: oferece instalar a rede do laboratório a quem já
 * escolheu um modo que precisa dela (`lab-router`; `lab-bridge`, só no Windows). Não pergunta se ela já
 * estiver instalada nem se o usuário dispensou a oferta nesta versão. */
export function maybeOfferMachineNetworkSetup(context: vscode.ExtensionContext): void {
  if (process.platform !== "win32" && process.platform !== "linux") return;
  const networkConfig = vscode.workspace.getConfiguration("lasecsimul.network");
  // Only lab-router / lab-bridge need the TAP driver + bridge + gateway. The
  // transparent default (`isolated`, SLIRP) and `disabled` need none of it, so
  // never nag those users with the admin TAP install (and never let them trigger
  // the elevated provisioning by accident). A user opts in by first choosing a
  // lab mode; the offer then appears.
  const effectiveMode = resolveNetworkMode(networkConfig.get<string>("mode", "isolated")).effectiveMode;
  if (effectiveMode !== "lab-router" && effectiveMode !== "lab-bridge") return;
  if (process.platform === "linux" && effectiveMode === "lab-bridge") {
    const message = "O modo de rede \"lab-bridge\" só existe no Windows. No Linux, use \"lab-router\".";
    logSimulation("warning", message, { stage: "network-setup" });
    void vscode.window.showWarningMessage(message);
    return;
  }
  const gatewayPort = networkConfig.get<number>("gatewayPort", 9011);
  const version = extensionVersion(context);
  const infrastructureCurrent = isMachineNetworkInfraCurrent(gatewayPort, version);
  const shouldOffer = shouldOfferMachineNetworkSetup({
    platform: process.platform,
    infrastructureCurrent,
    extensionVersion: version,
    dismissedVersion: context.globalState.get<string>(DISMISSED_VERSION_KEY),
  });
  if (shouldOffer) {
    void offerInstall(context, version, { allowDismiss: true });
    return;
  }
  if (infrastructureCurrent) void warnWhenGatewayIsDown(context, version, gatewayPort);
}

/** O gateway roda como serviço do sistema. Parado, o Core põe o ESP32 na rede isolada (McuController.cpp), onde o
 * computador não chega nele: ping, HTTP e `.local` falham sem nenhum erro. Foi o que aconteceu com a tarefa
 * agendada antiga, que o Windows encerrava depois de 72 h. A tarefa nova religa o gateway a cada minuto: só avisa
 * quem continua sem ele depois disso. */
async function warnWhenGatewayIsDown(context: vscode.ExtensionContext, version: string, port: number): Promise<void> {
  const retryMs = 75_000;
  if (await gatewayAnswers(port)) return;
  await new Promise((resolve) => setTimeout(resolve, retryMs));
  if (await gatewayAnswers(port)) return;
  const message =
    `A rede do laboratório não está ativa: o gateway do LasecSimul não responde na porta ${port}. ` +
    "O ESP32 fica na rede isolada e o computador não o alcança (ping, HTTP, nome .local).";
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
      vscode.window.showInformationMessage("A rede do laboratório (lab-router) só existe no Windows e no Linux.");
      return;
    }
    await offerInstall(context, extensionVersion(context), { allowDismiss: false });
  });
}
