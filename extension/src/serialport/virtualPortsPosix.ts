import { spawn } from "child_process";
import * as fs from "fs";
import * as path from "path";

/**
 * Portas seriais virtuais no Linux/macOS: sem driver e sem administrador. Cada porta é um processo do
 * Core (`lasecsimul-core --virtual-serial-port COM3`, ver `core/src/protocols/VirtualSerialPort.hpp`)
 * que liga dois pseudoterminais e os publica como links numa pasta do usuário: `COM3`, onde o outro
 * programa se conecta, e `LSIM_COM3`, que a simulação abre. O processo não depende da janela do VS
 * Code: o outro programa continua conectado com a simulação parada, como no Windows.
 */

const PRIVATE_PREFIX = "LSIM_";

/** Mesma regra de `virtualSerialPortDirectory()` no Core e do plugin da Serial Port. */
export function virtualPortDirectory(env: NodeJS.ProcessEnv = process.env): string {
  if (env.LASECSIMUL_VIRTUAL_PORT_DIR) return env.LASECSIMUL_VIRTUAL_PORT_DIR;
  if (env.XDG_RUNTIME_DIR) return path.join(env.XDG_RUNTIME_DIR, "lasecsimul");
  return `/tmp/lasecsimul-${process.getuid?.() ?? 0}`;
}

/** Onde o outro programa se conecta. */
export function virtualPortLink(name: string, directory = virtualPortDirectory()): string {
  return path.join(directory, name);
}

function linkExists(link: string): boolean {
  try { return fs.lstatSync(link).isSymbolicLink(); } catch { return false; }
}

/** O processo que mantém a porta ainda vive? (Só um processo morto à força deixa os links para trás.) */
function portIsAlive(directory: string, name: string): boolean {
  try {
    const pid = Number(fs.readFileSync(path.join(directory, `.${name}.lock`), "utf8").trim());
    if (!Number.isInteger(pid) || pid <= 0) return false;
    process.kill(pid, 0);
    // O número pode ter sido reaproveitado por outro programa.
    return process.platform !== "linux" || fs.readFileSync(`/proc/${pid}/cmdline`, "utf8").includes("--virtual-serial-port");
  } catch {
    return false;
  }
}

/** Portas virtuais existentes. Links órfãos são apagados: o pseudoterminal que eles apontam pode já ser
 * de outro programa. */
export function listPosixVirtualPorts(directory = virtualPortDirectory()): string[] {
  let entries: string[];
  try { entries = fs.readdirSync(directory); } catch { return []; }
  const names: string[] = [];
  for (const entry of entries) {
    if (!entry.startsWith(PRIVATE_PREFIX)) continue;
    const name = entry.slice(PRIVATE_PREFIX.length);
    if (portIsAlive(directory, name)) {
      if (linkExists(path.join(directory, name))) names.push(name);
      continue;
    }
    for (const orphan of [entry, name, `.${name}.lock`]) fs.rmSync(path.join(directory, orphan), { force: true });
  }
  return names.sort((a, b) => a.localeCompare(b, undefined, { numeric: true }));
}

async function waitFor(check: () => boolean, timeoutMs: number): Promise<boolean> {
  const deadline = Date.now() + timeoutMs;
  while (!check()) {
    if (Date.now() >= deadline) return false;
    await new Promise((resolve) => setTimeout(resolve, 50));
  }
  return true;
}

/** Sobe o processo da porta `name` e espera o link aparecer. */
export async function createPosixVirtualPort(corePath: string, name: string, directory = virtualPortDirectory()): Promise<void> {
  const child = spawn(corePath, ["--virtual-serial-port", name], {
    detached: true,
    stdio: ["ignore", "ignore", "pipe"],
    env: { ...process.env, LASECSIMUL_VIRTUAL_PORT_DIR: directory },
  });
  let message = "";
  let ended = false;
  child.stderr.on("data", (data) => { message += String(data); });
  child.on("error", (error) => { message += error.message; ended = true; });
  child.on("exit", () => { ended = true; });
  await waitFor(() => ended || linkExists(virtualPortLink(name, directory)), 5000);
  if (ended || !linkExists(virtualPortLink(name, directory))) {
    if (!ended) child.kill();
    throw new Error(`A criação da porta ${name} falhou: ${message.trim() || "o processo da porta não respondeu"}.`);
  }
  // A porta segue viva sem esta janela: nada aqui pode segurá-la nem ser segurado por ela.
  child.stderr.destroy();
  child.unref();
}

/** Apagar o link público encerra o processo da porta, que leva o resto. */
export async function removePosixVirtualPort(name: string, directory = virtualPortDirectory()): Promise<void> {
  fs.rmSync(virtualPortLink(name, directory), { force: true });
  await waitFor(() => !linkExists(path.join(directory, `${PRIVATE_PREFIX}${name}`)), 5000);
}
