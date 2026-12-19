// A sessao de teste das placas: o Core, uma placa generica (carregar o firmware, ler a serial, mexer nos pinos e no botao) e a
// contagem do que falhou. O circuito e as verificacoes de cada familia ficam em esp-board.mjs e stm32-board.mjs.
import { spawn } from "node:child_process";
import { existsSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import path from "node:path";
import { fileURLToPath } from "node:url";

export const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const argvEarly = process.argv.slice(2);
// --bundle <pasta>: o que vai no pacote (o Core, os adaptadores, os QEMUs, as bibliotecas e os subcircuitos), de uma
// extensao instalada ou de um VSIX aberto; os firmwares de teste continuam vindo do repositorio.
export const assets = argvEarly.includes("--bundle") ? path.resolve(argvEarly[argvEarly.indexOf("--bundle") + 1]) : root;
const { CoreClient } = createRequire(import.meta.url)(path.join(root, "extension/out/ipc/CoreClient.js"));

const argv = process.argv.slice(2);
export const exe = process.platform === "win32" ? ".exe" : "";
export const option = (name, fallback) => (argv.includes(`--${name}`) ? argv[argv.indexOf(`--${name}`) + 1] : fallback);
export const verbose = argv.includes("--verbose");
export const timeoutMs = Number(option("timeout", "60")) * 1000;
export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

export const result = { failures: 0 };
export function check(where, name, ok, detail) {
  if (!ok) result.failures++;
  if (!ok || verbose) console.log(`  ${ok ? "ok    " : "FALHOU"} ${where} ${name}: ${detail}`);
}

// O Core responde "busy" quando a propriedade chega no meio de um passo: e' so' tentar de novo.
export async function whenFree(request) {
  for (let attempt = 0; ; attempt++) {
    try {
      return await request();
    } catch (error) {
      // getComponentState diz "simulacao ocupada; telemetria adiada" sem o codigo
      if ((error?.code !== "busy" && !/ocupada/.test(String(error?.message))) || attempt >= 200) throw error;
      await sleep(10);
    }
  }
}

/** Sobe um Core com as bibliotecas do repositorio. `log()` e' tudo o que ele escreveu. */
export async function startCore() {
  const coreExe = path.resolve(option("core", [`core/build/Release/lasecsimul-core${exe}`, `core/build/lasecsimul-core${exe}`, `bin/lasecsimul-core${exe}`,
    `core/bin/lasecsimul-core${exe}`].map((file) => path.join(assets, file)).find(existsSync) ?? "core/build/Release"));
  // So' o nome: o Core e o CoreClient fazem dele o pipe do Windows ou o socket do Linux (/tmp/<nome>.sock).
  const pipe = `lasecsimul-board-${process.pid}`;
  if (verbose) console.log(`Core: ${coreExe}; bibliotecas de ${assets}`);
  const core = spawn(coreExe, ["--pipe", pipe], {
    cwd: root, windowsHide: true, stdio: ["ignore", "pipe", "pipe"],
    env: { LASECSIMUL_MCU_TRANSPORT: "VNEXT_B", LASECSIMUL_NETWORK_MODE: "disabled", ...process.env },
  });
  let log = "";
  core.stdout.on("data", (data) => { log += data; });
  core.stderr.on("data", (data) => { log += data; });
  const client = new CoreClient(pipe, { requestTimeoutMs: 60000 });
  await client.start();
  await client.loadDeviceLibrary(path.join(assets, "devices/library.json"));
  await client.loadDeviceLibrary(path.join(assets, "mcu-adapters/library.json"));
  return {
    client, log: () => log, pid: core.pid, executable: coreExe,
    stop() {
      core.kill();
      if (option("log")) writeFileSync(option("log"), log);
    },
  };
}

/** O que toda placa tem. Cada familia define build() (que poe this.mcu, this.pin e this.button), firmware(), qemu() e verify(). */
export class Board {
  parts = 0;
  text = "";
  constructor(client, chip, index) {
    Object.assign(this, { client, chip, index, name: `${chip}#${index + 1}` });
  }
  async wire(a, b) {
    await this.client.connectWire(a.instanceId, a.pinId, b.instanceId, b.pinId);
  }
  async part(typeId, pinIds, properties = {}) {
    const added = await this.client.addComponent(typeId, properties, pinIds.map((id) => ({ id, x: 0, y: 0 })), `${this.name}-${typeId}-${this.parts++}`, []);
    return (pinId) => ({ instanceId: added.instanceId, pinId });
  }
  async start() {
    this.text = "";
    if (verbose) console.log(`${this.name}: ${this.qemu()} com ${this.firmware()}`);
    await this.client.loadMcuFirmware(this.mcu, this.firmware(), this.qemu());
  }
  async poll() {
    const hex = await whenFree(() => this.client.getProperty(this.mcu, "uart0_tx_monitor_hex"));
    if (hex) this.text += Buffer.from(String(hex), "hex").toString("latin1");
  }
  async waitFor(marker, limitMs = timeoutMs) {
    const start = Date.now();
    while (Date.now() - start < limitMs) {
      await this.poll();
      if (this.text.includes(marker)) return true;
      await sleep(20);
    }
    return false;
  }
  voltage(id) {
    const { instanceId, pinId } = this.pin(id);
    return whenFree(() => this.client.getNodeVoltage(instanceId, pinId));
  }
  /** Uma linha "[T] <nome> OK <detalhe>" do firmware por teste. */
  checkTests(names) {
    for (const test of names) {
      const line = this.text.split(/\r?\n/).find((text) => text.startsWith(`[T] ${test} `));
      check(this.name, test, !!line?.includes(" OK "), line?.slice(5 + test.length) ?? "sem resposta");
    }
  }
  async ledTest(id) {
    const levels = new Set();
    for (let i = 0; i < 400 && levels.size < 2; i++) { // vira a cada 50 ms da placa; duas juntas andam a ~0,1x
      const volts = await this.voltage(id);
      if (volts < 0.3 || volts > 3.0) levels.add(volts > 1);
      await sleep(15);
    }
    check(this.name, "led no circuito", levels.size === 2, `niveis vistos: ${[...levels]}`);
  }
  async buttonTest() {
    const button = this.button("p1").instanceId;
    for (let i = 1; i <= 3; i++) {
      await whenFree(() => this.client.setProperty(button, "closed", true));
      const seen = await this.waitFor(`[BOTAO] ${i}`, 3000);
      await whenFree(() => this.client.setProperty(button, "closed", false));
      await sleep(60);
      check(this.name, `botao ${i}`, seen, seen ? "interrupcao" : this.text.slice(-200));
    }
    // Cliques em qualquer instante do programa, e o botao ainda responde: uma interrupcao perdida calava todos os pinos.
    const press = (closed) => whenFree(() => this.client.setProperty(button, "closed", closed));
    for (let i = 0; i < 300; i++) {
      await press(true);
      await sleep(1);
      await press(false);
      await sleep(1);
    }
    await sleep(300);
    await this.poll();
    const from = this.text.length;
    await press(true);
    for (let i = 0; i < 100 && !this.text.slice(from).includes("[BOTAO]"); i++) { await sleep(20); await this.poll(); }
    await press(false);
    check(this.name, "botao depois de 300 cliques", this.text.slice(from).includes("[BOTAO]"), JSON.stringify(this.text.slice(from).trim() || "sem interrupcao"));
  }
  async echo(message) {
    const from = this.text.length;
    await whenFree(() => this.client.setProperty(this.mcu, "uart0_rx_inject_hex", Buffer.from(message).toString("hex")));
    for (let i = 0; i < 100 && !this.text.slice(from).includes(message.toUpperCase()); i++) {
      await sleep(20);
      await this.poll();
    }
    check(this.name, "eco na serial", this.text.slice(from).includes(message.toUpperCase()), JSON.stringify(this.text.slice(from)));
  }
}
