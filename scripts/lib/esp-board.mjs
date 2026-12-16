// As placas da familia ESP32 no teste de placas: o circuito em volta do firmware vnext_prototype/guest_board_selftest. O mesmo
// firmware e o mesmo circuito servem a qualquer chip da familia; um chip novo so' acrescenta a sua linha em CHIPS (os mesmos
// pinos que estao no firmware).
import { existsSync } from "node:fs";
import path from "node:path";
import { assets, Board, check, exe, option, root, sleep, whenFree } from "./board-session.mjs";

export const CHIPS = {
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


const firmwareDir = path.resolve(option("firmware-dir", path.join(root, "vnext_prototype/guest_board_selftest/.pio/build")));
// Como na bateria (test-esp32-firmware.mjs): o versionado, que no Linux a CI compila e poe no mesmo lugar.
const qemu = path.resolve(assets, option("qemu", process.env.LASECSIMUL_TEST_QEMU_BINARY || `devices/qemu-esp32/bin/qemu-system-xtensa${exe}`));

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

export class EspBoard extends Board {
  pins = CHIPS[this.chip];
  static definition(chip) { return path.join(assets, "subcircuits", `${CHIPS[chip].board}.lssubcircuit`); }
  static missing(chip) {
    const image = path.join(firmwareDir, chip, "merged.bin");
    return existsSync(image) ? undefined : `Falta ${image}. Compile com: pio run -d vnext_prototype/guest_board_selftest -e ${chip}`;
  }
  firmware() { return path.join(firmwareDir, this.chip, "merged.bin"); }
  qemu() { return qemu; }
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
    this.checkTests([...TESTS, ...(this.pins.tests ?? [])]);
    const adc = this.text.match(/\[ADC\] raw=(\d+) mv=(\d+)/);
    check(this.name, "adc", !!adc && Math.abs(Number(adc[2]) - 1100) < 40, adc ? `1100 mV lidos como ${adc[2]} mV (${adc[1]})` : "sem leitura");
    if (!ready) return;
    const i2s = decodeI2s(i2sState);
    const alternating = i2s.words.every((word, i) => i === 0 || word[0] !== i2s.words[i - 1][0]);
    check(this.name, "i2s no pino", Math.abs(i2s.bckNs - 1953.125) < 3 && i2s.words.length >= 8 && alternating &&
            i2s.words.every((word) => word === "L:8001" || word === "R:00ff"),
          `BCK ${i2s.bckNs.toFixed(1)} ns (esperado 1953,1), palavras ${i2s.words.join(" ")}`);
    await this.ledTest(this.pins.led);
    await this.echo("abc xyz");
    if (this.pins.usbCdc !== undefined) await this.usbEcho("usb abc 123");
    await this.buttonTest();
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
}
