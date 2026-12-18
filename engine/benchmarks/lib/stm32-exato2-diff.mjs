// Aceite diferencial da entrega UART marcada. Todas as rodadas devem repetir as linhas da primeira referencia.
// node engine/benchmarks/lib/stm32-exato2-diff.mjs --qemu-arm <exe> [--rodadas 3] [--saida <json>]
import { spawnSync } from "node:child_process";
import { mkdirSync, writeFileSync } from "node:fs";
import { resolve } from "node:path";
import { fileURLToPath } from "node:url";
const root = fileURLToPath(new URL("../../../", import.meta.url));
const args = process.argv.slice(2);
function take(name, fallback) {
  const at = args.indexOf(`--${name}`);
  return at < 0 ? fallback : args.splice(at, 2)[1];
}
const rounds = Number(take("rodadas", "3")), output = take("saida");
const traceDir = take("trace-dir");
if (traceDir) mkdirSync(traceDir, { recursive: true });
if (!Number.isInteger(rounds) || rounds < 2) throw new Error("Use pelo menos duas rodadas por modo");
const runs = [];
let reference, failed = false;
for (let round = 0; round < rounds; ++round) {
  for (const link of ["0", "1"]) {
    const result = spawnSync(process.execPath, ["engine/benchmarks/lib/stm32-exato2.mjs",
      "--imagem-a", "engine/benchmarks/firmware/stm32/build/uart-exato-m4.elf",
      "--imagem-b", "engine/benchmarks/firmware/stm32/build/uart-exato-m6.elf", "--linhas", "5", "--rate", "0", ...args],
      { cwd: root, env: { ...process.env, LASECSIMUL_UART_LINK: link,
        ...(traceDir ? { LASECSIMUL_RX_TRACE: resolve(traceDir, `rx-${round}-${link}.txt`) } : {}) },
        encoding: "utf8", windowsHide: true, timeout: 240000 });
    const line = result.stdout?.split(/\r?\n/).find((s) => s.startsWith("EXATO "));
    const measurement = line ? JSON.parse(line.slice(6)) : { error: result.error?.message ?? result.stderr ?? "sem resultado" };
    const complete = !result.error && result.status === 0 && !measurement.error && measurement.lines?.length === 5;
    if (complete && reference === undefined && link === "0") reference = measurement.lines;
    const same = complete && JSON.stringify(measurement.lines) === JSON.stringify(reference);
    failed ||= !same;
    runs.push({ round, link, same, ...measurement });
    console.log(`${link === "0" ? "referencia" : "candidato"} ${round + 1}: ${same ? "OK" : "FALHOU"}`);
  }
}
if (output) writeFileSync(output, JSON.stringify({ reference, passed: !failed, runs }, null, 2) + "\n");
process.exitCode = failed ? 1 : 0;
