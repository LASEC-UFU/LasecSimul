// Differential acceptance for infrastructure replacements in the in-process DLL.
// --qemu-a <reference exe with DLL> --qemu-b <candidate exe with DLL>
// [--rodadas 7] [--casos 1,2,3,duas] [--saida <json>]
import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
const root = fileURLToPath(new URL("../../../", import.meta.url));
const args = process.argv.slice(2);
const option = (name, fallback) => { const at = args.indexOf(`--${name}`); return at < 0 ? fallback : args[at + 1]; };
const rounds = Number(option("rodadas", "7")), output = option("saida");
if (!Number.isInteger(rounds) || rounds < 2) throw new Error("At least two rounds per version are required");
const cases = option("casos", "1,2,3,duas").split(",");
if (cases.some((x) => !["1", "2", "3", "duas"].includes(x))) throw new Error("Invalid case");
function binary(path) {
  const exe = resolve(path), dll = join(dirname(exe), "lqemu-arm.dll");
  const sha = (p) => createHash("sha256").update(readFileSync(p)).digest("hex");
  return { exe, dll, exeSha256: sha(exe), dllSha256: sha(dll) };
}
const binaries = { a: binary(option("qemu-a")), b: binary(option("qemu-b")) };
const clocks = { a: option("clock-a", "legacy"), b: option("clock-b", "legacy") };
const uartModes = { a: option("uart-a", "legacy"), b: option("uart-b", "legacy") };
const observers = { a: option("observer-a", ""), b: option("observer-b", "") };
const traceDir = option("trace-dir");
if (traceDir) mkdirSync(traceDir, { recursive: true });
if (Object.values(clocks).some((x) => !["legacy", "rational"].includes(x))) throw new Error("Invalid clock mode");
if (Object.values(uartModes).some((x) => !["legacy", "rational"].includes(x))) throw new Error("Invalid UART mode");
const runs = [], references = {}, unstableReference = new Set();
let passed = true;
for (const test of cases) {
  for (let round = 0; round < rounds; ++round) {
    for (const version of ["a", "b"]) {
      const firmware = "engine/benchmarks/firmware/stm32/build/uart-exato-m";
      const command = test === "duas"
        ? ["engine/benchmarks/lib/stm32-exato2.mjs", "--imagem-a", `${firmware}4.elf`, "--imagem-b", `${firmware}6.elf`]
        : ["engine/benchmarks/lib/stm32-exato.mjs", "--stm32-image", `${firmware}${test}.elf`];
      const result = spawnSync(process.execPath, [...command, "--qemu-arm", binaries[version].exe, "--linhas", "5", "--rate", "0", "--analisador", observers[version]],
        { cwd: root, env: { ...process.env, LASECSIMUL_QEMU_INPROC: "fiber", LASECSIMUL_LQEMU_TRACE: "1", LASECSIMUL_UART_LINK: "0", LASECSIMUL_LQEMU_CLOCK: clocks[version], LASECSIMUL_LQEMU_UART: uartModes[version],
          ...(traceDir ? { LASECSIMUL_RX_TRACE: resolve(traceDir, `${test}-${version}-${round}.txt`) } : {}) },
          encoding: "utf8", timeout: 240000, windowsHide: true });
      const line = result.stdout?.split(/\r?\n/).find((s) => s.startsWith("EXATO "));
      const measurement = line ? JSON.parse(line.slice(6)) : { error: result.error?.message ?? result.stderr ?? "no result" };
      const complete = !result.error && result.status === 0 && !measurement.error && measurement.lines?.length === 5 && measurement.fiberConfirmed === true
        && (clocks[version] !== "rational" || measurement.rationalClockConfirmed === true);
      if (version === "a" && complete && !references[test]) references[test] = measurement.lines;
      const same = complete && JSON.stringify(measurement.lines) === JSON.stringify(references[test]);
      if (version === "a" && complete && !same) unstableReference.add(test);
      passed &&= same;
      runs.push({ test, round, version, same, ...measurement });
      console.log(`${test} ${version} ${round + 1}: ${same ? "OK" : "FAILED"}`);
    }
  }
}
const report = { binaries, clocks, uartModes, observers, rounds, passed, unstableReference: [...unstableReference], references, runs };
if (output) writeFileSync(output, JSON.stringify(report, null, 2) + "\n");
process.exitCode = passed ? 0 : 1;
