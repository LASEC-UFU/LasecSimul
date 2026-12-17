#!/usr/bin/env node
// Benchmarks do LQEMU: a mesma suíte para a referência (o QEMU promovido) e para uma candidata, em rodadas intercaladas.
//
//   node engine/benchmarks/run.mjs [--suite stm32,esp32,idle|all] [--only caso,caso] [--rounds 5] [--seconds 4]
//                                  [--a <pasta dos QEMUs>] [--b <pasta dos QEMUs>] [--env-b VAR=valor] [--label nome]
//                                  [--out arquivo.json]
//
// --a: padrão devices/qemu-esp32/bin. --b: opcional; sem ela, só mede a. --env-b: variável de ambiente só nas rodadas de b
// (para comparar uma chave do mesmo executável: --b igual a --a). Os firmwares: engine/benchmarks/README.md.
// Saída: uma tabela no terminal e um JSON em engine/benchmarks/results/ (ou --out) com os valores de cada rodada.
import { spawnSync, execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, "../..");
const args = Object.fromEntries(process.argv.slice(2).reduce((list, arg, i, all) => {
  if (arg.startsWith("--")) list.push([arg.slice(2), all[i + 1] && !all[i + 1].startsWith("--") ? all[i + 1] : "1"]);
  return list;
}, []));
const rounds = Number(args.rounds ?? 5), seconds = Number(args.seconds ?? 4);
const dirA = path.resolve(root, args.a ?? "devices/qemu-esp32/bin");
const dirB = args.b ? path.resolve(root, args.b) : null;
const envB = args["env-b"] ? Object.fromEntries([args["env-b"].split("=")]) : {};

const fw = (p) => path.join(root, "engine/benchmarks/firmware", p);
const guest = (name, env = "esp32dev") => path.join(root, "vnext_prototype", name, ".pio/build", env, "merged.bin");
const stm32Bench = (name) => path.join(root, "vnext_prototype/guest_stm32_selftest/build", name);

// Cada caso: id, suíte, o que mede, e como rodar. Unidades: "ns" = ns de parede por unidade do firmware (menor é melhor);
// "x" = tempo do chip por segundo de parede (maior é melhor); "%" = processador de um núcleo em tempo real (menor é melhor).
const cases = [
  ...[["spi-m2-b0-t1", "STM32 SPI 42 MHz, laço só de envio"], ["spi-m3-b0-t1", "STM32 SPI 42 MHz, transfer()"],
    ["spi-m4-b0-t1", "STM32 SPI 42 MHz, DMA"], ["spi-m2-b3-t1", "STM32 SPI 5,25 MHz, laço só de envio"],
    ["hal-spi-b0", "STM32 SPI 42 MHz, HAL_SPI_Transmit()"]].map(([id, name]) =>
    ({ id, name, suite: "stm32", unit: "ns", file: fw(`stm32/build/${id}.elf`), run: (q) => stm32Load(q, fw(`stm32/build/${id}.elf`), ["--tela"]) })),
  { id: "acesso-a1", name: "STM32 uma leitura de periférico (TIM2->CNT)", suite: "stm32", unit: "ns", file: fw("stm32/build/acesso-a1.elf"),
    run: (q) => stm32Load(q, fw("stm32/build/acesso-a1.elf")) },
  { id: "fp", name: "STM32 ponto flutuante (biquad + raiz + divisão)", suite: "stm32", unit: "x", file: fw("stm32/build/fp.elf"),
    run: (q) => stm32Load(q, fw("stm32/build/fp.elf")) },
  ...["10k", "50k", "100k"].map((k) => ({ id: `irq-${k}`, name: `STM32 interrupção periódica a ${k}Hz`, suite: "stm32", unit: "x",
    file: fw(`stm32/build/irq-${k}.elf`), run: (q) => stm32Load(q, fw(`stm32/build/irq-${k}.elf`)) })),
  ...["uart", "i2c", "gpio", "pwm", "adc"].map((b) => ({ id: `bench-${b}`, name: `STM32 ${b.toUpperCase()} contínuo`, suite: "stm32",
    unit: "x", file: stm32Bench(`bench-${b}.elf`), run: (q) => boardLoad(q, `bench-${b}.elf`, 0) })),
  { id: "ocioso-stm32", name: "STM32 ocioso (WFI, SysTick 1 kHz), tempo real", suite: "idle", unit: "%", file: fw("stm32/build/ocioso.elf"),
    run: (q) => boardLoad(q, fw("stm32/build/ocioso.elf"), 1) },
  ...[["byte-40m", "ESP32 SPI 40 MHz, SPI.transfer()"], ["bloco-40m", "ESP32 SPI 40 MHz, SPI.writeBytes()"],
    ["bloco-5m", "ESP32 SPI 5 MHz, SPI.writeBytes()"]].map(([id, name]) => ({ id: `esp-${id}`, name, suite: "esp32", unit: "ns",
    file: fw(`esp32-spi/.pio/build/${id}/merged.bin`), run: (q) => espSpiLoad(q, fw(`esp32-spi/.pio/build/${id}/merged.bin`)) })),
  ...[["guest_lasecplot_burst", "ESP32 cálculo e Serial.printf()"], ["guest_i2c_workload", "ESP32 I2C contínuo", "esp32"],
    ["guest_adc", "ESP32 ADC"], ["guest_ledc_fade", "ESP32 LEDC (PWM)"], ["guest_i2s", "ESP32 I2S"],
    ["guest_dual_core", "ESP32 dois núcleos"]].map(([g, name, env]) => ({ id: `esp-${g.replace("guest_", "")}`, name, suite: "esp32",
    unit: "x", file: guest(g, env), run: (q) => espProject(q, guest(g, env), 0) })),
  { id: "ocioso-esp32", name: "ESP32 piscando um LED, tempo real", suite: "idle", unit: "%", file: guest("guest_blink_gpio13"),
    run: (q) => espProject(q, guest("guest_blink_gpio13"), 1) },
  // O custo de cada placa em tempo real (o que pesa num thin client): processador do QEMU + do Core a 1,00x
  ...["uart", "i2c", "gpio", "pwm", "adc"].map((b) => ({ id: `rt-bench-${b}`, name: `STM32 ${b.toUpperCase()} contínuo, tempo real`,
    suite: "realtime", unit: "%", file: stm32Bench(`bench-${b}.elf`), run: (q) => boardLoad(q, `bench-${b}.elf`, 1) })),
  ...[["guest_lasecplot_burst", "ESP32 cálculo e Serial.printf()"], ["guest_i2c_workload", "ESP32 I2C contínuo", "esp32"],
    ["guest_adc", "ESP32 ADC"], ["guest_ledc_fade", "ESP32 LEDC (PWM)"], ["guest_i2s", "ESP32 I2S"]].map(([g, name, env]) =>
    ({ id: `rt-esp-${g.replace("guest_", "")}`, name: `${name}, tempo real`, suite: "realtime", unit: "%", file: guest(g, env),
       run: (q) => espProject(q, guest(g, env), 1) })),
];

function node(script, argv, env) {
  const r = spawnSync(process.execPath, [script, ...argv], { cwd: root, encoding: "utf8", timeout: 240000,
    env: { ...process.env, ...env, PATH: `C:\\SourceCode\\tools\\msys64\\ucrt64\\bin;${process.env.PATH}` } });
  return `${r.stdout ?? ""}\n${r.stderr ?? ""}`;
}
function stm32Load(q, elf, extra = []) {
  const out = node(path.join(here, "lib/stm32-load.mjs"), ["--stm32-image", elf, "--qemu-arm", path.join(q.dir, "qemu-system-arm.exe"),
    "--rate", "0", "--seconds", String(seconds), ...extra], q.env);
  return parseResult(out);
}
function espSpiLoad(q, bin) {
  return parseResult(node(path.join(here, "lib/esp32-spi-load.mjs"), ["--fw", bin, "--qemu", path.join(q.dir, "qemu-system-xtensa.exe"),
    "--rate", "0", "--seconds", String(seconds)], q.env));
}
function parseResult(out) {
  const line = out.split(/\r?\n/).find((l) => l.startsWith("BENCH_RESULT "));
  const r = line ? JSON.parse(line.slice(13)) : { error: out.split(/\r?\n/).filter(Boolean).slice(-2).join(" | ") };
  return r.error ? r : { ...r, ns: r.wallNs };
}
// scripts/measure-mcu-board.mjs: "... 1.000x em media, pior segundo 0.998x; Core 4%, QEMU 11% (11% cada), 22 MB; ..."
function boardLoad(q, image, rate) {
  const out = node(path.join(root, "scripts/measure-mcu-board.mjs"), ["--boards", "stm32f405", "--stm32-image", image, "--rate",
    String(rate), "--seconds", String(rate ? Math.max(seconds, 6) : seconds), "--qemu-arm", path.join(q.dir, "qemu-system-arm.exe")], q.env);
  const m = /([0-9.]+)x em media.*?Core (\d+)%, QEMU (\d+)%.*?(\d+) MB/.exec(out);
  return m ? { x: Number(m[1]), core: Number(m[2]), qemu: Number(m[3]), mb: Number(m[4]), "%": Number(m[3]) + Number(m[2]) }
           : { error: out.split(/\r?\n/).filter(Boolean).slice(-1)[0] };
}
// scripts/benchmark-esp32-projects.mjs: "... média 1.000x  pior segundo 0.999x  Core 1%  QEMU 5%"
function espProject(q, bin, rate) {
  const out = node(path.join(root, "scripts/benchmark-esp32-projects.mjs"), [`--rate=${rate}`, `--seconds=${rate ? Math.max(seconds, 6) : seconds}`,
    `--qemu=${path.join(q.dir, "qemu-system-xtensa.exe")}`, `-=${bin}`], q.env);
  const m = /média ([0-9.]+)x.*?Core (\d+)%\s+QEMU (\d+)%/.exec(out);
  return m ? { x: Number(m[1]), core: Number(m[2]), qemu: Number(m[3]), "%": Number(m[3]) + Number(m[2]) }
           : { error: out.split(/\r?\n/).filter(Boolean).slice(-1)[0] };
}

const sha = (file) => existsSync(file) ? createHash("sha256").update(readFileSync(file)).digest("hex").slice(0, 16) : null;
const identity = (dir) => ({ dir: path.relative(root, dir) || dir, xtensa: sha(path.join(dir, "qemu-system-xtensa.exe")),
  arm: sha(path.join(dir, "qemu-system-arm.exe")) });
const git = (...a) => { try { return execFileSync("git", a, { cwd: root, encoding: "utf8" }).trim(); } catch { return null; } };
const sessions = () => { try { return execFileSync("quser", { encoding: "utf8" }).split(/\r?\n/).filter((l) => /\sActive\s/.test(l)).length; } catch { return null; } };

const suites = (args.suite ?? "all").split(",");
const only = args.only ? args.only.split(",") : null;
const chosen = cases.filter((c) => (suites.includes("all") || suites.includes(c.suite)) && (!only || only.includes(c.id)));
const variants = [{ name: "a", dir: dirA, env: {} }, ...(dirB ? [{ name: "b", dir: dirB, env: envB }] : [])];
const median = (v) => { const s = v.filter((x) => typeof x === "number").sort((x, y) => x - y); return s.length ? s[(s.length - 1) >> 1] : null; };
const report = { date: new Date().toISOString(), label: args.label ?? null, git: git("rev-parse", "--short", "HEAD"),
  branch: git("rev-parse", "--abbrev-ref", "HEAD"), machine: { cpus: os.cpus().length, model: os.cpus()[0]?.model, activeSessions: sessions() },
  rounds, seconds, variants: variants.map((v) => ({ name: v.name, ...identity(v.dir), env: v.env })), cases: [] };

for (const c of chosen) {
  if (!existsSync(c.file)) {
    console.log(`-- ${c.id}: sem o firmware ${path.relative(root, c.file)} (engine/benchmarks/README.md diz como compilar)`);
    report.cases.push({ id: c.id, name: c.name, unit: c.unit, missing: path.relative(root, c.file) });
    continue;
  }
  const values = Object.fromEntries(variants.map((v) => [v.name, []]));
  for (let i = 0; i < rounds; i++) {
    for (const v of variants) values[v.name].push(c.run(v));
  }
  const entry = { id: c.id, name: c.name, unit: c.unit, results: {} };
  for (const v of variants) {
    const runs = values[v.name], metric = runs.map((r) => r[c.unit] ?? null);
    entry.results[v.name] = { median: median(metric), runs, errors: runs.filter((r) => r.error).length };
  }
  report.cases.push(entry);
  const cell = (v) => { const r = entry.results[v.name]; return `${r.median === null ? "?" : r.median.toFixed(c.unit === "x" ? 3 : 0)}${c.unit === "x" ? "x" : ` ${c.unit}`}${r.errors ? ` (${r.errors} falhas)` : ""}`; };
  console.log(`${c.id.padEnd(22)} ${variants.map((v) => `${v.name}: ${cell(v)}`).join("   ")}   ${c.name}`);
}

const out = args.out ? path.resolve(root, args.out)
  : path.join(here, "results", `${report.date.slice(0, 16).replace(/[:T]/g, "-")}${args.label ? `-${args.label}` : ""}.json`);
mkdirSync(path.dirname(out), { recursive: true });
writeFileSync(out, `${JSON.stringify(report, null, 2)}\n`);
console.log(`resultado: ${path.relative(root, out)}`);
