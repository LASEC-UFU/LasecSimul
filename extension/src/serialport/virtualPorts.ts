import { execFile, spawn } from "child_process";
import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { resolveCoreExecutablePath } from "../core/coreExecutable";
import { listHostSerialPorts } from "./hostPorts";
import { createPosixVirtualPort, listPosixVirtualPorts, removePosixVirtualPort, virtualPortLink } from "./virtualPortsPosix";

/**
 * Portas seriais virtuais criadas pelo próprio LasecSimul. Fora do Windows elas são pseudoterminais e
 * não precisam de driver (`virtualPortsPosix.ts`); o resto deste comentário é sobre o Windows, que usa
 * o driver com0com assinado que vai no VSIX (`bundled/com0com`, montado por `scripts/com0com-payload.js`).
 *
 * Uma porta virtual "COM3" é um par com0com: a ponta COM3 é uma porta normal (classe Ports, aparece
 * no Gerenciador de Dispositivos e nas listas de portas) e é nela que o outro programa (PACTware,
 * terminal...) se conecta; a outra ponta, LSIM_COM3, fica oculta (HiddenMode) e é aberta pela
 * simulação. O componente guarda só "COM3": o Core (`HostSerialPort.hpp`) e o plugin da Serial Port
 * (`devices/simulide-peripherals/src/lib.c`) abrem LSIM_COM3 quando ela existe.
 *
 * Criar e remover exigem administrador (uma confirmação do UAC); listar e abrir, não.
 */

export const VIRTUAL_PORT_PRIVATE_PREFIX = "LSIM_";

export function virtualPortPrivateName(name: string): string {
  return `${VIRTUAL_PORT_PRIVATE_PREFIX}${name}`;
}

export function isComPortName(name: string): boolean {
  return /^COM\d+$/i.test(name);
}

/** Nome digitado pelo usuário → nome da porta (COM1–COM255 em maiúsculas, ou um nome simples). */
export function normalizeVirtualPortName(input: string): { name: string } | { error: string } {
  const text = input.trim();
  if (!text) return { error: "Digite o nome da porta, por exemplo COM3." };
  const com = /^com(\d{1,3})$/i.exec(text);
  if (com) {
    const number = Number(com[1]);
    if (number < 1 || number > 255) return { error: "Use uma porta entre COM1 e COM255." };
    return { name: `COM${number}` };
  }
  if (/^com/i.test(text)) return { error: "Uma porta COM é COM seguido de um número, por exemplo COM3." };
  if (text.toUpperCase().startsWith(VIRTUAL_PORT_PRIVATE_PREFIX)) {
    return { error: `Nomes começados por ${VIRTUAL_PORT_PRIVATE_PREFIX} são reservados ao LasecSimul.` };
  }
  if (!/^[A-Za-z][A-Za-z0-9_]{0,23}$/.test(text)) {
    return { error: "Use COM seguido de um número (ex.: COM3) ou um nome só com letras, números e _." };
  }
  return { name: text };
}

/** `reg query HKLM\SYSTEM\CurrentControlSet\Services\com0com\Parameters /s` → parâmetros de cada
 * ponta (CNCA0, CNCB0, ...). */
export function parseCom0comParameters(output: string): Map<string, Record<string, string>> {
  const ports = new Map<string, Record<string, string>>();
  let current: Record<string, string> | undefined;
  for (const line of output.split(/\r?\n/)) {
    const key = /\\Parameters\\([^\\\s]+)\s*$/i.exec(line);
    if (key?.[1]) {
      current = {};
      ports.set(key[1].toUpperCase(), current);
      continue;
    }
    const value = /^\s+(\S+)\s+REG_\w+\s+(.*?)\s*$/.exec(line);
    if (value?.[1] && current) current[value[1]] = value[2] ?? "";
  }
  return ports;
}

/** Portas virtuais do LasecSimul presentes agora: pares cuja ponta oculta se chama LSIM_<nome> e
 * cuja ponta pública aparece em SERIALCOMM (o registro de SERIALCOMM só lista portas presentes; os
 * parâmetros do com0com ficam no registro mesmo depois de o par ser removido). */
export function virtualPortsFrom(parameters: Map<string, Record<string, string>>, presentPorts: readonly string[]): string[] {
  const present = new Set(presentPorts.map((name) => name.toUpperCase()));
  const names: string[] = [];
  for (const [id, values] of parameters) {
    if (!/^CNCB\d+$/.test(id)) continue;
    const portName = values.PortName ?? "";
    if (!portName.toUpperCase().startsWith(VIRTUAL_PORT_PRIVATE_PREFIX)) continue;
    const publicName = portName.slice(VIRTUAL_PORT_PRIVATE_PREFIX.length);
    if (publicName && present.has(publicName.toUpperCase())) names.push(publicName);
  }
  return [...new Set(names)].sort((a, b) => a.localeCompare(b, undefined, { numeric: true }));
}

function regQuery(key: string, recursive: boolean): Promise<string> {
  return new Promise((resolve) => {
    execFile("reg", ["query", key, ...(recursive ? ["/s"] : [])], { windowsHide: true, timeout: 5000 },
      (error, stdout) => resolve(error ? "" : String(stdout)));
  });
}

/** Portas virtuais do LasecSimul neste PC (nomes públicos, ex.: ["COM3"]). */
export async function listVirtualPorts(): Promise<string[]> {
  if (process.platform !== "win32") return listPosixVirtualPorts();
  const [parameters, present] = await Promise.all([
    regQuery("HKLM\\SYSTEM\\CurrentControlSet\\Services\\com0com\\Parameters", true),
    listHostSerialPorts(),
  ]);
  return parameters ? virtualPortsFrom(parseCom0comParameters(parameters), present) : [];
}

/** Pasta com `setupc.exe` e o driver: `bundled/com0com/x64` no VSIX; no repositório, o cache de
 * `node scripts/com0com-payload.js`. */
export function resolveCom0comSetupDir(extensionPath: string): string | undefined {
  const candidates = [
    path.join(extensionPath, "bundled", "com0com", "x64"),
    path.resolve(extensionPath, "..", "dist", "cache", "com0com", "3.0.0.0", "payload", "x64"),
  ];
  return candidates.find((dir) => fs.existsSync(path.join(dir, "setupc.exe")) && fs.existsSync(path.join(dir, "com0com.inf")));
}

function psLiteral(value: string): string {
  return `'${value.replace(/'/g, "''")}'`;
}

/** Trecho comum aos scripts elevados: roda o setupc da pasta do driver e registra tudo no log. */
function setupcPrelude(setupDir: string, logPath: string): string[] {
  return [
    "$ErrorActionPreference = 'Stop'",
    `$log = ${psLiteral(logPath)}`,
    "function Invoke-Setupc([string[]]$SetupcArgs, [switch]$AllowFailure) {",
    "  $out = Join-Path $env:TEMP ('lasecsimul-setupc-' + [guid]::NewGuid().ToString('N') + '.txt')",
    "  & .\\setupc.exe --silent --output $out @SetupcArgs | Out-Null",
    "  $code = $LASTEXITCODE",
    "  $text = if (Test-Path -LiteralPath $out) { Get-Content -LiteralPath $out -Raw } else { '' }",
    "  Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue",
    "  Add-Content -LiteralPath $log -Value ('> setupc ' + ($SetupcArgs -join ' ') + [Environment]::NewLine + $text + 'exit ' + $code)",
    "  if ($code -ne 0 -and -not $AllowFailure) { throw ('setupc ' + $SetupcArgs[0] + ' falhou (' + $code + ')') }",
    "  return $text",
    "}",
    "function Find-Pair([string]$Text, [string]$PrivateName) {",
    "  $m = [regex]::Match($Text, '(?im)^\\s*CNCB(\\d+)\\s+PortName=' + [regex]::Escape($PrivateName) + '(,|\\s|$)')",
    "  if ($m.Success) { return $m.Groups[1].Value }",
    "  return $null",
    "}",
  ];
}

/** Script elevado que instala o driver (se preciso) e cria o par `name` ↔ LSIM_`name`. Uma porta
 * COMn nasce como COM# (o instalador de portas do Windows a registra na classe Ports e reserva o
 * número) e depois recebe o número pedido. */
export function buildCreateScript(setupDir: string, name: string, logPath: string): string {
  const privateName = virtualPortPrivateName(name);
  const publicParams = isComPortName(name) ? "PortName=COM#" : `PortName=${name}`;
  return [
    ...setupcPrelude(setupDir, logPath),
    "try {",
    `  Set-Location -LiteralPath ${psLiteral(setupDir)}`,
    "  # Antes do driver existir o list pode falhar: não é erro, o install a seguir instala o driver.",
    `  $existing = Find-Pair (Invoke-Setupc @('list') -AllowFailure) ${psLiteral(privateName)}`,
    "  if ($null -eq $existing) {",
    `    Invoke-Setupc @('--wait', '60', 'install', ${psLiteral(publicParams)}, ${psLiteral(`PortName=${privateName},HiddenMode=yes`)}) | Out-Null`,
    `    $existing = Find-Pair (Invoke-Setupc @('list')) ${psLiteral(privateName)}`,
    "    if ($null -eq $existing) { throw 'o par novo não apareceu na lista do com0com' }",
    "  }",
    ...(isComPortName(name)
      ? [`  Invoke-Setupc @('--wait', '30', 'change', ('CNCA' + $existing), ${psLiteral(`RealPortName=${name}`)}) | Out-Null`]
      : []),
    "  exit 0",
    "} catch {",
    "  Add-Content -LiteralPath $log -Value ('ERRO: ' + $_.Exception.Message)",
    "  exit 1",
    "}",
  ].join("\n");
}

/** Script elevado que remove o par de `name` (nada a fazer se ele já não existe). */
export function buildRemoveScript(setupDir: string, name: string, logPath: string): string {
  return [
    ...setupcPrelude(setupDir, logPath),
    "try {",
    `  Set-Location -LiteralPath ${psLiteral(setupDir)}`,
    `  $pair = Find-Pair (Invoke-Setupc @('list')) ${psLiteral(virtualPortPrivateName(name))}`,
    "  if ($null -ne $pair) { Invoke-Setupc @('remove', $pair) | Out-Null }",
    "  exit 0",
    "} catch {",
    "  Add-Content -LiteralPath $log -Value ('ERRO: ' + $_.Exception.Message)",
    "  exit 1",
    "}",
  ].join("\n");
}

const UAC_CANCELLED_EXIT_CODE = 1223;

/** Roda `script` num PowerShell elevado (uma confirmação do UAC) e espera ele terminar. O script vai
 * codificado na linha de comando, sem arquivo intermediário que outro processo pudesse trocar. */
function runElevatedScript(script: string): Promise<number> {
  const encoded = Buffer.from(script, "utf16le").toString("base64");
  const launcher = [
    "try {",
    "  $p = Start-Process -FilePath 'powershell.exe' -Verb RunAs -WindowStyle Hidden -Wait -PassThru -ErrorAction Stop " +
      `-ArgumentList '-NoLogo','-NoProfile','-NonInteractive','-ExecutionPolicy','Bypass','-EncodedCommand','${encoded}'`,
    "  exit $p.ExitCode",
    "} catch {",
    `  exit ${UAC_CANCELLED_EXIT_CODE}`,
    "}",
  ].join("\n");
  return new Promise((resolve, reject) => {
    const child = spawn("powershell.exe", ["-NoLogo", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", launcher],
      { windowsHide: true });
    child.on("error", reject);
    child.on("exit", (code) => resolve(code ?? 1));
  });
}

function readLog(logPath: string): string {
  try { return fs.readFileSync(logPath, "utf8").trim(); } catch { return ""; }
}

async function runSetupc(extensionPath: string, build: (setupDir: string, logPath: string) => string, action: string): Promise<string> {
  const setupDir = resolveCom0comSetupDir(extensionPath);
  if (!setupDir) {
    throw new Error("O driver de porta virtual (com0com) não está neste pacote do LasecSimul. " +
      "No repositório, rode 'node scripts/com0com-payload.js'.");
  }
  const logPath = path.join(os.tmpdir(), `lasecsimul-virtual-port-${process.pid}-${Date.now()}.log`);
  fs.writeFileSync(logPath, "");
  const code = await runElevatedScript(build(setupDir, logPath));
  const log = readLog(logPath);
  fs.rmSync(logPath, { force: true });
  if (code === UAC_CANCELLED_EXIT_CODE) throw new Error(`${action} cancelada: a permissão de administrador não foi dada.`);
  if (code !== 0) {
    const reason = /ERRO: (.*)$/m.exec(log)?.[1] ?? `código ${code}`;
    throw new VirtualPortError(`${action} falhou: ${reason}.`, log);
  }
  return log;
}

/** Falha do setupc, com o registro completo dos comandos para o log da simulação. */
export class VirtualPortError extends Error {
  constructor(message: string, readonly setupLog: string) {
    super(message);
    this.name = "VirtualPortError";
  }
}

async function waitFor(check: () => Promise<boolean>, timeoutMs: number): Promise<boolean> {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    if (await check()) return true;
    if (Date.now() >= deadline) return false;
    await new Promise((resolve) => setTimeout(resolve, 500));
  }
}

/** O que o outro programa usa para se conectar: "COM3" no Windows, o caminho do link nos demais. */
export function virtualPortAddress(name: string): string {
  return process.platform === "win32" ? name : virtualPortLink(name);
}

/** O driver está no pacote (Windows) ou o Core que mantém a porta existe (demais)? */
export function virtualPortsAvailable(extensionPath: string): boolean {
  if (process.platform === "win32") return resolveCom0comSetupDir(extensionPath) !== undefined;
  try { return fs.existsSync(resolveCoreExecutablePath(extensionPath)); } catch { return false; }
}

let busy = false;

async function exclusive<T>(run: () => Promise<T>): Promise<T> {
  if (busy) throw new Error("Já há uma porta virtual sendo criada ou removida; aguarde.");
  busy = true;
  try { return await run(); } finally { busy = false; }
}

/** Cria a porta virtual `name` (já normalizado). Instala o driver na primeira vez. */
export function createVirtualPort(extensionPath: string, name: string): Promise<void> {
  return exclusive(async () => {
    if ((await listVirtualPorts()).some((port) => port.toUpperCase() === name.toUpperCase())) return;
    if ((await listHostSerialPorts()).some((port) => port.toUpperCase() === name.toUpperCase())) {
      throw new Error(`A porta ${name} já existe neste PC e não é uma porta virtual do LasecSimul. Escolha outro nome.`);
    }
    if (process.platform !== "win32") return createPosixVirtualPort(resolveCoreExecutablePath(extensionPath), name);
    await runSetupc(extensionPath, (setupDir, logPath) => buildCreateScript(setupDir, name, logPath), `A criação da porta ${name}`);
    const ready = await waitFor(async () => (await listVirtualPorts()).some((port) => port.toUpperCase() === name.toUpperCase()), 15000);
    if (!ready) throw new Error(`O Windows não terminou de registrar a porta ${name}. Veja no Gerenciador de Dispositivos.`);
  });
}

/** Remove a porta virtual `name` (só as criadas pelo LasecSimul). */
export function removeVirtualPort(extensionPath: string, name: string): Promise<void> {
  return exclusive(async () => {
    if (process.platform !== "win32") return removePosixVirtualPort(name);
    await runSetupc(extensionPath, (setupDir, logPath) => buildRemoveScript(setupDir, name, logPath), `A remoção da porta ${name}`);
    await waitFor(async () => !(await listVirtualPorts()).some((port) => port.toUpperCase() === name.toUpperCase()), 10000);
  });
}
