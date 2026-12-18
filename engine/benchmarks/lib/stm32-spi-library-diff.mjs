// SPI-specific firmware gate for infrastructure replacements, no firmware rebuild.
import { spawnSync } from "node:child_process";
import { readFileSync, writeFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { dirname, join, resolve } from "node:path";
const args = process.argv.slice(2);
const option = (name) => args[args.indexOf(`--${name}`) + 1];
const sha = (path) => createHash("sha256").update(readFileSync(path)).digest("hex");
const binaries = Object.fromEntries(["a", "b"].map((version) => {
  const exe = resolve(option(`qemu-${version}`)), dll = join(dirname(exe), "lqemu-arm.dll");
  return [version, { exe, exeSha256: sha(exe), dllSha256: sha(dll) }];
}));
const runs = [], firmware = {};
let passed = true;
for (const file of ["spi-m3-b3-t1.elf", "spi-m4-b3-t1.elf", "hal-spi-b3.elf"]) {
  const image = resolve("engine/benchmarks/firmware/stm32/build", file);
  firmware[file] = { image, sha256: sha(image) };
  let reference;
  for (const version of ["a", "b"]) {
    const result = spawnSync(process.execPath, ["engine/benchmarks/lib/stm32-exato.mjs", "--qemu-arm", binaries[version].exe,
      "--stm32-image", image, "--linhas", "3", "--rate", "0"], { encoding: "utf8", timeout: 180000, windowsHide: true,
      env: { ...process.env, LASECSIMUL_QEMU_INPROC: "fiber", LASECSIMUL_LQEMU_TRACE: "1", LASECSIMUL_LQEMU_CLOCK: "legacy", LASECSIMUL_UART_LINK: "0" } });
    const line = result.stdout?.split(/\r?\n/).find((s) => s.startsWith("EXATO "));
    const measurement = line ? JSON.parse(line.slice(6)) : { error: result.error?.message ?? result.stderr };
    const complete = !result.error && result.status === 0 && !measurement.error && measurement.lines?.length === 3
      && measurement.startupNs === 0 && measurement.fiberConfirmed === true;
    if (version === "a" && complete) reference = measurement.lines;
    const same = complete && JSON.stringify(measurement.lines) === JSON.stringify(reference);
    passed &&= same;
    runs.push({ firmware: file, version, same, ...measurement });
    console.log(`${file} ${version}: ${same ? "OK" : "FAILED"}`);
  }
}
writeFileSync(option("saida"), JSON.stringify({ scope: "SPI bytewise, DMA-WFI and HAL firmware; three complete lines per binary; no display instrument", passed, binaries, firmware, runs }, null, 2) + "\n");
process.exitCode = passed ? 0 : 1;
