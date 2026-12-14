#!/usr/bin/env node
// Autoteste de placa ESP: sobe o Core, poe uma ou mais placas num circuito e roda em cada uma o firmware
// vnext_prototype/guest_board_selftest. O mesmo firmware e o mesmo circuito servem a qualquer chip da familia;
// um chip novo so' acrescenta a sua linha em CHIPS (os mesmos pinos que estao no firmware).
//
// Uso: node scripts/test-esp-board.mjs [--boards esp32s3,esp32] [--qemu <executavel>] [--firmware-dir <pasta .pio/build>]
//      [--core <lasecsimul-core>] [--rate 1] [--timeout 60] [--verbose] [--log <arquivo>: o log do Core]
// Repetir um chip em --boards poe duas placas dele na mesma sessao.
import { spawn } from "node:child_process";
import { existsSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const { CoreClient } = createRequire(import.meta.url)(path.join(root, "extension/out/ipc/CoreClient.js"));

const CHIPS = {
  esp32: {
    board: "esp32_devkitc_v4", gnd: "GND1",
    led: "G04", button: "G15", pwm: ["G26", "G27"], adc: "G34", uart: ["G17", "G16"], remap: ["G32", "G33"],
    spi: { mosi: "G23", miso: "G19" }, i2c: { sda: "G21", scl: "G22" }, touch: ["G14", "G25"],
    i2s: ["G12", "G00", "G02"], // BCK, WS e o dado, num analisador logico
  },
  esp32s3: {
    board: "esp32_s3_devkitc_1", gnd: "GND",
    led: "G04", button: "G05", pwm: ["G06", "G07"], adc: "G01", uart: ["G17", "G18"], remap: ["G15", "G16"],
    spi: { mosi: "G11", miso: "G13" }, i2c: { sda: "G08", scl: "G09" }, touch: ["G02", "G21"], hold: ["G41", "G42"],
    i2s: ["G38", "G39", "G40"],
    tests: ["psram", "adc_continuo"], usbCdc: 3, // a porta serial do USB nativo
  },
};
CHIPS.esp32s3_otg = CHIPS.esp32s3; // a mesma placa, com o firmware compilado no modo "USB-OTG (TinyUSB)"
const TESTS = ["clock", "timer", "dois_nucleos", "acorda_nucleo", "uart1_115200", "uart1_921600_8E2", "uart1_outros_pinos", "uart2",
  "pwm_1kHz_25", "pwm_vira_gpio", "pcnt", "rmt", "rmt_longo", "mcpwm", "twai", "pulls", "toque", "i2s", "spi_arduino", "spi_dma_cs0_modo0", "spi_dma_cs1_modo3", "i2c_varredura",
  "i2c_ram", "troca_de_clock", "sono_leve", "reinicio", "retencao", "sono_profundo", "retencao_sono", "acorda_toque"];

const argv = process.argv.slice(2);
const option = (name, fallback) => (argv.includes(`--${name}`) ? argv[argv.indexOf(`--${name}`) + 1] : fallback);
const exe = process.platform === "win32" ? ".exe" : "";
const boards = option("boards", "esp32,esp32s3,esp32s3_otg").split(",").filter(Boolean);
const rate = Number(option("rate", "1"));
const timeoutMs = Number(option("timeout", "60")) * 1000;
const verbose = argv.includes("--verbose");
// Como na bateria (test-esp32-firmware.mjs): o versionado, que no Linux a CI compila e poe no mesmo lugar.
const qemu = path.resolve(root, option("qemu", process.env.LASECSIMUL_TEST_QEMU_BINARY || `devices/qemu-esp32/bin/qemu-system-xtensa${exe}`));
const firmwareDir = path.resolve(option("firmware-dir", path.join(root, "vnext_prototype/guest_board_selftest/.pio/build")));
const coreExe = path.resolve(option("core", [`core/build/Release/lasecsimul-core${exe}`, `core/build/lasecsimul-core${exe}`]
  .map((file) => path.join(root, file)).find(existsSync) ?? "core/build/Release"));
for (const chip of boards) {
  if (!CHIPS[chip]) throw new Error(`Chip sem tabela de pinos: ${chip}. Ha': ${Object.keys(CHIPS).join(", ")}`);
  const image = path.join(firmwareDir, chip, "merged.bin");
  if (!existsSync(image)) throw new Error(`Falta ${image}. Compile com: pio run -d vnext_prototype/guest_board_selftest -e ${chip}`);
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
// So' o nome: o Core e o CoreClient fazem dele o pipe do Windows ou o socket do Linux (/tmp/<nome>.sock).
const pipe = `lasecsimul-board-${process.pid}`;
const core = spawn(coreExe, ["--pipe", pipe], {
  cwd: root, windowsHide: true, stdio: ["ignore", "pipe", "pipe"],
  env: { LASECSIMUL_MCU_TRANSPORT: "VNEXT_B", LASECSIMUL_NETWORK_MODE: "disabled", ...process.env },
});
let coreLog = "";
core.stdout.on("data", (data) => { coreLog += data; });
core.stderr.on("data", (data) => { coreLog += data; });

let failures = 0;
function check(where, name, ok, detail) {
  if (!ok) failures++;
  if (!ok || verbose) console.log(`  ${ok ? "ok    " : "FALHOU"} ${where} ${name}: ${detail}`);
}

// O Core responde "busy" quando a propriedade chega no meio de um passo: e' so' tentar de novo.
async function whenFree(request) {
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

// O que o analisador logico gravou (LogicAnalyzer::getState, versao 2): BCK, WS e o dado nos canais 0, 1 e 2. Na subida
// do BCK le' WS e o dado; no padrao Philips o MSB vem no BCK seguinte a' mudanca do WS.
function decodeI2s(state) {
  const empty = { bckNs: 0, words: [] };
  if (!state || state.length < 12) return empty;
  let o = 8;
  if (state.readUInt16LE(o) !== 2) return empty;
  const channels = state.readUInt16LE(o + 2);
  o += 4;
  const widths = [];
  for (let ch = 0; ch < channels; ch++) {
    widths.push(state.readUInt16LE(o + 6));
    o += 14 + state.readUInt16LE(o) + state.readUInt16LE(o + 2) + state.readUInt16LE(o + 4);
  }
  const count = state.readUInt32LE(o);
  o += 4;
  const rises = [];
  let previous = 1;
  for (let i = 0; i < count; i++) {
    const t = Number(state.readBigUInt64LE(o));
    o += 8;
    const bits = [];
    for (let ch = 0; ch < channels; ch++) { bits.push(state[o] & 1); o += Math.max(1, Math.ceil(widths[ch] / 8)); }
    if (!previous && bits[0]) rises.push({ t, ws: bits[1], d: bits[2] });
    previous = bits[0];
  }
  if (rises.length < 40) return empty;
  const periods = rises.slice(1).map((rise, i) => rise.t - rises[i].t).sort((a, b) => a - b);
  const bckNs = periods[periods.length >> 1]; // a mediana: uma borda adiantada (o intervalo do analisador) nao conta
  const words = [];
  for (let i = 1; i + 16 < rises.length; i++) {
    if (rises[i].ws === rises[i - 1].ws) continue;
    let word = 0;
    for (let k = 1; k <= 16; k++) word = (word << 1) | rises[i + k].d;
    words.push(`${rises[i].ws ? "R" : "L"}:${word.toString(16).padStart(4, "0")}`);
  }
  return { bckNs, words };
}

class Board {
  constructor(client, chip, index) {
    Object.assign(this, { client, chip, pins: CHIPS[chip], name: `${chip}#${index + 1}`, text: "", index });
  }
  async wire(a, b) {
    await this.client.connectWire(a.instanceId, a.pinId, b.instanceId, b.pinId);
  }
  async part(typeId, pinIds, properties = {}) {
    const added = await this.client.addComponent(typeId, properties, pinIds.map((id) => ({ id, x: 0, y: 0 })), `${this.name}-${typeId}-${this.parts++}`, []);
    return (pinId) => ({ instanceId: added.instanceId, pinId });
  }
  parts = 0;
  async build() {
    const { client, pins } = this;
    const added = await client.addComponent(`subcircuits.${pins.board}`, {}, [], this.name, []);
    this.mcu = added.primaryMcuInstanceId ?? await client.getSubcircuitChildInstanceId(added.instanceId, "mcu1");
    this.pin = (id) => {
      if (!added.exposedPins[id]) throw new Error(`${pins.board} nao tem o pino ${id}: ${Object.keys(added.exposedPins)}`);
      return added.exposedPins[id];
    };
    const ground = this.pin(pins.gnd);
    const rail = (await this.part("sources.rail", ["out"], { voltage: 3.3 }))("out");
    // o par da retencao: o do PWM (pads de RTC) e o digital, que no ESP32 e' o da UART1
    for (const [a, b] of [pins.pwm, pins.uart, pins.remap, [pins.spi.mosi, pins.spi.miso], ...(pins.hold ? [pins.hold] : [])])
      await this.wire(this.pin(a), this.pin(b));
    const resistor = async (ohms, a, b) => {
      const r = await this.part("passive.resistor", ["p1", "p2"], { resistance: ohms });
      await this.wire(r("p1"), a);
      await this.wire(r("p2"), b);
    };
    await resistor(2000, rail, this.pin(pins.adc)); // divisor: 1,1 V
    await resistor(1000, this.pin(pins.adc), ground);
    await resistor(4700, rail, this.pin(pins.i2c.sda));
    await resistor(4700, rail, this.pin(pins.i2c.scl));
    const ram = await this.part("logic.i2c_ram", ["sda", "scl", "a0", "a1", "a2"]);
    await this.wire(ram("sda"), this.pin(pins.i2c.sda));
    await this.wire(ram("scl"), this.pin(pins.i2c.scl));
    for (const address of ["a0", "a1", "a2"]) await this.wire(ram(address), ground);
    const finger = await this.part("passive.capacitor", ["p1", "p2"], { capacitance: 100e-12 }); // o "dedo" do toque
    await this.wire(finger("p1"), this.pin(pins.touch[0]));
    await this.wire(finger("p2"), this.pin(pins.touch[1]));
    // O I2S no pino (mcu_abi.h 3.9): so' com alguem olhando. 100 ns por amostra so' enquanto ele toca (verify).
    const channels = ["d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7"];
    const analyzer = await this.part("meters.logic_analyzer", channels, { thresholdRising: 1.6, thresholdFalling: 1.6 });
    this.analyzer = analyzer("d0").instanceId;
    for (let i = 0; i < 3; i++) await this.wire(this.pin(pins.i2s[i]), analyzer(channels[i]));
    this.button = await this.part("switches.push", ["p1", "p2"]);
    await this.wire(this.button("p1"), this.pin(pins.button));
    await this.wire(this.button("p2"), ground);
  }
  async start() {
    this.text = "";
    await this.client.loadMcuFirmware(this.mcu, path.join(firmwareDir, this.chip, "merged.bin"), qemu);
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
  // Os testes do firmware, e o que so' quem esta' de fora pode conferir.
  async verify() {
    // O analisador guarda uma janela curta: e' lido enquanto o I2S toca, nao no fim.
    const playing = await this.waitFor("[I2S] tocando");
    const interval = (ns) => whenFree(() => this.client.setProperty(this.analyzer, "sampleIntervalNs", ns));
    if (playing) await interval(100); // cada borda do BCK (~1 us)
    const heard = (await this.client.getSimulationTime()).simulatedNs; // 20 ms simulados: o ritmo varia com as placas
    while (playing && (await this.client.getSimulationTime()).simulatedNs < heard + 20e6) await sleep(5);
    const i2sState = playing ? await whenFree(() => this.client.getComponentState(this.analyzer)) : undefined;
    if (playing) await interval(50000);
    const ready = await this.waitFor("[PRONTO]");
    check(this.name, "chegou ao fim", ready, ready ? "sim" : `ultimas linhas: ${this.text.slice(-400)}`);
    for (const test of [...TESTS, ...(this.pins.tests ?? [])]) {
      const line = this.text.split(/\r?\n/).find((text) => text.startsWith(`[T] ${test} `));
      check(this.name, test, !!line?.includes(" OK "), line?.slice(5 + test.length) ?? "sem resposta");
    }
    const adc = this.text.match(/\[ADC\] raw=(\d+) mv=(\d+)/);
    check(this.name, "adc", !!adc && Math.abs(Number(adc[2]) - 1100) < 40, adc ? `1100 mV lidos como ${adc[2]} mV (${adc[1]})` : "sem leitura");
    if (!ready) return;
    const i2s = decodeI2s(i2sState);
    const alternating = i2s.words.every((word, i) => i === 0 || word[0] !== i2s.words[i - 1][0]);
    check(this.name, "i2s no pino", Math.abs(i2s.bckNs - 1953.125) < 3 && i2s.words.length >= 8 && alternating &&
            i2s.words.every((word) => word === "L:8001" || word === "R:00ff"),
          `BCK ${i2s.bckNs.toFixed(1)} ns (esperado 1953,1), palavras ${i2s.words.join(" ")}`);
    const levels = new Set();
    for (let i = 0; i < 400 && levels.size < 2; i++) { // vira a cada 50 ms da placa; duas juntas andam a ~0,1x
      const volts = await this.voltage(this.pins.led);
      if (volts < 0.3 || volts > 3.0) levels.add(volts > 1);
      await sleep(15);
    }
    check(this.name, "led no circuito", levels.size === 2, `niveis vistos: ${[...levels]}`);
    await this.echo("abc xyz");
    if (this.pins.usbCdc !== undefined) await this.usbEcho("usb abc 123");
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
  // O USB CDC: o que o firmware manda pelo USB nativo chega a' porta do monitor, e o que se injeta nela volta em maiusculas.
  async usbEcho(message) {
    const port = this.pins.usbCdc;
    let text = "";
    const pull = async () => {
      const hex = await whenFree(() => this.client.getProperty(this.mcu, `uart${port}_tx_monitor_hex`));
      if (hex) text += Buffer.from(String(hex), "hex").toString("latin1");
    };
    for (let i = 0; i < 100 && !text.includes("[USB] ola pelo USB"); i++) { await pull(); await sleep(20); }
    check(this.name, "usb_cdc saida", text.includes("[USB] ola pelo USB"), JSON.stringify(text.slice(-80)));
    const from = text.length;
    await whenFree(() => this.client.setProperty(this.mcu, `uart${port}_rx_inject_hex`, Buffer.from(message).toString("hex")));
    for (let i = 0; i < 100 && !text.slice(from).includes(message.toUpperCase()); i++) { await sleep(20); await pull(); }
    check(this.name, "usb_cdc eco", text.slice(from).includes(message.toUpperCase()), JSON.stringify(text.slice(from)));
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

try {
  const client = new CoreClient(pipe, { requestTimeoutMs: 60000 });
  await client.start();
  await client.loadDeviceLibrary(path.join(root, "devices/library.json"));
  await client.loadDeviceLibrary(path.join(root, "mcu-adapters/library.json"));
  for (const board of new Set(boards.map((chip) => CHIPS[chip].board))) {
    await client.registerAdhocSubcircuitDefinition(path.join(root, "subcircuits", `${board}.lssubcircuit`));
  }
  const placed = boards.map((chip, index) => new Board(client, chip, index));
  for (const board of placed) await board.build();
  await client.setSimulationConfig({
    targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false, integrationMethod: "automatic",
    adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000, relativeTolerance: 1e-4, absoluteTolerance: 1e-9,
  });
  await client.run();
  const started = Date.now();
  await Promise.all(placed.map((board) => board.start()));
  await Promise.all(placed.map((board) => board.verify()));

  // Pausar congela o programa; seguir continua de onde parou.
  const before = (await client.getSimulationTime()).simulatedNs;
  await client.pause();
  await sleep(100);
  const paused = (await client.getSimulationTime()).simulatedNs;
  await sleep(300);
  const later = (await client.getSimulationTime()).simulatedNs;
  check("sessao", "pausa", paused === later, `${paused} ns e depois ${later} ns`);
  await client.run();
  for (const board of placed) await board.echo("segue");

  // Recarregar uma placa nao mexe nas outras.
  if (placed.length) {
    await placed[0].start();
    const again = await placed[0].waitFor("[PRONTO]");
    check(placed[0].name, "recarga do firmware", again, again ? "rodou de novo" : placed[0].text.slice(-300));
    for (const board of placed.slice(1)) await board.echo("sigo aqui");
  }
  const time = await client.getSimulationTime();
  console.log(`${boards.join(" + ")}: ${((time.simulatedNs) / 1e9).toFixed(2)} s simulados em ${((Date.now() - started) / 1000).toFixed(2)} s`);
  if (verbose && failures) for (const board of placed) console.log(`---- ${board.name}\n${board.text}\n${(await client.getMcuLogs(board.mcu)).slice(-3000)}`);
  await client.stopSimulation(20000);
} catch (error) {
  failures++;
  console.log("ERRO", error, coreLog.slice(-3000));
} finally {
  core.kill();
  if (option("log")) writeFileSync(option("log"), coreLog);
}
console.log(failures ? `${failures} verificacao(oes) falharam` : "tudo certo");
process.exitCode = failures ? 1 : 0;
