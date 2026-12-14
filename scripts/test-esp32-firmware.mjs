#!/usr/bin/env node
// Bateria do ESP32 com firmware de verdade: cada teste do Core sobe o QEMU pelo transporte de producao
// (VNEXT_B) com o firmware do seu projeto em vnext_prototype/guest_*. Serve igual no Windows e no Linux.
//
// Antes: compilar os firmwares (`pio run -d <pasta>`; `--guests` lista as pastas) e os testes do Core
// (`--targets` lista os alvos do CMake).
//
// Uso: node scripts/test-esp32-firmware.mjs [--only adc,rmt] [--jobs 2] [--qemu <executavel>]
//      [--build-dir core/build] [--config Release] [--guests] [--targets]
import { spawn } from "node:child_process";
import { createSocket } from "node:dgram";
import { existsSync, readdirSync } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");

// [teste, variavel do firmware, projeto do firmware, limite em segundos, nome mDNS que o QEMU deve avisar, chip (sem ele, o ESP32)]
const CASES = [
  ["mcu_uart_rx_vnext_b", "UART_ECHO", "guest_uart_echo", 120],
  ["mcu_debugger", "UART_ECHO", "guest_uart_echo", 120],
  ["mcu_uart_format", "UART_FORMAT", "guest_uart_format", 120],
  ["mcu_ledc_fade", "LEDC_FADE", "guest_ledc_fade", 120],
  ["mcu_dual_core_timing", "DUAL_CORE", "guest_dual_core", 120],
  ["mcu_cpu_freq", "CPU_FREQ", "guest_cpu_freq", 120],
  ["mcu_spi_byte", "SPI_DISPLAY", "guest_spi_display", 120],
  ["mcu_spi_miso", "SPI_MISO", "guest_spi_miso", 120],
  ["mcu_spi_modes", "SPI_MODES", "guest_spi_modes", 120],
  ["mcu_i2c_slave", "I2C_SLAVE", "guest_i2c_slave", 300],
  ["mcu_i2c_slave", "I2C_SLAVE", "guest_i2c_slave", 300, undefined, "esp32s3"],
  ["mcu_i2s", "I2S", "guest_i2s", 120],
  ["mcu_i2s_dac", "I2S_DAC", "guest_i2s_dac", 120],
  ["mcu_i2s_adc", "I2S_ADC", "guest_i2s_adc", 120],
  ["mcu_adc", "ADC", "guest_adc", 120],
  ["mcu_dac", "DAC", "guest_dac", 120],
  ["mcu_dac_cw", "DAC_CW", "guest_dac_cw", 120],
  ["mcu_rmt", "RMT", "guest_rmt", 120],
  ["mcu_rmt_rx", "RMT_RX", "guest_rmt_rx", 120],
  ["mcu_pcnt", "PCNT", "guest_pcnt", 120],
  ["mcu_mcpwm", "MCPWM", "guest_mcpwm", 120],
  ["mcu_twai", "TWAI", "guest_twai", 120],
  ["mcu_twai_bus", "TWAI_NODE", "guest_twai_node", 120],
  ["mcu_touch", "TOUCH", "guest_touch", 120],
  ["mcu_soc_reset", "SOC_RESET", "guest_soc_reset", 120],
  ["mcu_deep_sleep", "DEEP_SLEEP", "guest_deep_sleep", 120],
  ["mcu_light_sleep", "LIGHT_SLEEP", "guest_light_sleep", 120],
  ["mcu_light_sleep_periph", "LIGHT_SLEEP_PERIPH", "guest_light_sleep_periph", 120],
  ["mcu_firmware_openeth_network", "WIFI", "guest_wifi", 110, "esp32-bateria.local"],
  ["mcu_firmware_openeth_network", "WIFI", "guest_wifi", 110, "esp32-bateria.local", "esp32s3"],
];

const argv = process.argv.slice(2);
const option = (name, fallback) => {
  const index = argv.indexOf(`--${name}`);
  return index >= 0 ? argv[index + 1] : fallback;
};
const only = option("only", "").split(",").filter(Boolean);
const cases = CASES.filter(([test]) => !only.length || only.includes(test) || only.includes(test.replace(/^mcu_/, "")));
if (!cases.length) {
  console.error(`Nenhum teste com o nome ${only.join(", ")}. Nomes: ${CASES.map(([test]) => test).join(", ")}`);
  process.exit(1);
}

if (argv.includes("--guests")) {
  console.log([...new Set(cases.map(([, , guest]) => `vnext_prototype/${guest}`))].join("\n"));
  process.exit(0);
}
if (argv.includes("--targets")) {
  console.log([...new Set(cases.map(([test]) => `${test}_test`))].join("\n"));
  process.exit(0);
}

const exe = process.platform === "win32" ? ".exe" : "";
const buildDir = path.resolve(root, option("build-dir", "core/build"));
const config = option("config", "Release");
const qemu = path.resolve(root, option("qemu",
  process.env.LASECSIMUL_TEST_QEMU_BINARY || `devices/qemu-esp32/bin/qemu-system-xtensa${exe}`));

// Gerador do Visual Studio separa por configuracao; Make/Ninja nao.
function testBinary(test) {
  return [path.join(buildDir, config, `${test}_test${exe}`), path.join(buildDir, `${test}_test${exe}`)].find(existsSync);
}

function firmware(guest, chip) {
  const builds = path.join(root, "vnext_prototype", guest, ".pio", "build");
  if (!existsSync(builds)) return undefined;
  return (chip ? [chip] : readdirSync(builds)).map((env) => path.join(builds, env, "merged.bin")).find(existsSync);
}

/** Escuta no lugar da extensao (mdnsResponder.ts): e' por aqui que o QEMU avisa o nome do ESP32. */
function listenForMdnsName() {
  return new Promise((resolve) => {
    const socket = createSocket("udp4");
    const names = new Set();
    socket.on("message", (message) => names.add(message.toString("utf8").trim().toLowerCase()));
    socket.bind(0, "127.0.0.1", () => resolve({ port: socket.address().port, names, close: () => socket.close() }));
  });
}

async function run([name, variable, guest, limitSeconds, mdnsName, chip]) {
  const test = chip ? `${name} ${chip}` : name;
  const binary = testBinary(name);
  const image = firmware(guest, chip);
  if (!binary) return { test, status: "FALTA", detail: "teste nao compilado" };
  if (!image) return { test, status: "FALTA", detail: `firmware de ${guest} nao compilado` };
  const mdns = mdnsName ? await listenForMdnsName() : undefined;
  return new Promise((resolve) => {
    const started = Date.now();
    const child = spawn(binary, [], {
      windowsHide: true,
      env: {
        ...process.env,
        LASECSIMUL_MCU_TRANSPORT: "VNEXT_B",
        LASECSIMUL_TEST_QEMU_BINARY: qemu,
        [`LASECSIMUL_TEST_${variable}_FIRMWARE`]: image,
        ...(chip ? { LASECSIMUL_TEST_CHIP: chip } : {}),
        ...(mdns ? { LASECSIMUL_ESP32_MDNS_REFLECT: "1", LASECSIMUL_ESP32_MDNS_FEED_PORT: String(mdns.port) } : {}),
      },
    });
    let output = "";
    child.stdout.on("data", (data) => { output += data; });
    child.stderr.on("data", (data) => { output += data; });
    const timer = setTimeout(() => { output += `\n[limite de ${limitSeconds} s]`; child.kill("SIGKILL"); }, limitSeconds * 1000);
    child.on("error", (error) => { output += String(error); });
    child.on("close", (code, signal) => {
      clearTimeout(timer);
      const seconds = Math.round((Date.now() - started) / 1000);
      const skipped = /^PULADO/m.test(output);
      mdns?.close();
      const named = !mdns || mdns.names.has(mdnsName);
      if (!named) output += `\n[o QEMU nao avisou o nome ${mdnsName}; avisados: ${[...mdns.names].join(", ") || "nenhum"}]`;
      const status = skipped ? "PULADO" : code === 0 && named ? "OK" : "FALHOU";
      resolve({ test, status, seconds, output, detail: signal ? `sinal ${signal}` : code ? `saida ${code}` : mdns && named ? `nome ${mdnsName}` : "" });
    });
  });
}

if (!existsSync(qemu)) {
  console.error(`QEMU nao encontrado: ${qemu}`);
  process.exit(1);
}
console.log(`QEMU: ${qemu}\nTestes: ${cases.length}`);
const queue = [...cases];
const results = [];
await Promise.all(Array.from({ length: Math.max(1, Number(option("jobs", "1"))) }, async () => {
  for (let next = queue.shift(); next; next = queue.shift()) {
    const result = await run(next);
    results.push(result);
    console.log(`${result.status.padEnd(7)} ${result.test}${result.seconds === undefined ? "" : ` (${result.seconds} s)`} ${result.detail}`);
    if (result.status !== "OK" && result.output) console.log(result.output.split(/\r?\n/).slice(-30).map((line) => `    ${line.slice(0, 400)}`).join("\n"));
  }
}));
const bad = results.filter((result) => result.status !== "OK");
console.log(`\n${results.length - bad.length}/${results.length} passaram${bad.length ? `; problema em: ${bad.map((r) => r.test).join(", ")}` : ""}`);
process.exit(bad.length ? 1 : 0);
