// O STM32 sob o GDB: o QEMU do ARM com -gdb, o firmware do autoteste e o gdb-multiarch do MSYS2. Cada caso e' uma issue
// do QEMU que ja' tirou o depurador do ar (docs/stm32-qemu-issues-audit.md).
//   node scripts/test-stm32-gdb.mjs [--qemu-arm <exe>] [--gdb <gdb-multiarch>]
import { spawn, spawnSync } from "node:child_process";
import { existsSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import net from "node:net";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const argv = process.argv.slice(2);
const option = (name, fallback) => (argv.includes(`--${name}`) ? argv[argv.indexOf(`--${name}`) + 1] : fallback);
const exe = process.platform === "win32" ? ".exe" : "";
const qemu = path.resolve(root, option("qemu-arm", process.env.LASECSIMUL_TEST_QEMU_ARM || `devices/qemu-esp32/bin/qemu-system-arm${exe}`));
const gdb = option("gdb", [path.join(root, "..", "tools/msys64/ucrt64/bin/gdb-multiarch.exe"), "C:/SourceCode/tools/msys64/ucrt64/bin/gdb-multiarch.exe"]
  .find(existsSync) ?? "gdb-multiarch");
const elf = path.join(root, "vnext_prototype/guest_stm32_selftest/build/selftest.elf");
for (const file of [qemu, elf]) if (!existsSync(file)) { console.error(`falta ${file}`); process.exit(2); }
// As DLLs do QEMU: as do pacote ao lado dele, ou as do MSYS2 do gdb para um QEMU compilado ali.
const env = { ...process.env, PATH: [path.dirname(qemu), path.dirname(gdb), process.env.PATH].join(path.delimiter) };
const listening = () => new Promise((resolve) => {
  const socket = net.connect(port, "127.0.0.1", () => { socket.destroy(); resolve(true); });
  socket.on("error", () => resolve(false));
});

let failures = 0;
const port = 20000 + (process.pid % 20000);
const work = mkdtempSync(path.join(os.tmpdir(), "stm32-gdb-"));

// Um QEMU parado no reset, o GDB com os comandos, e o que ele escreveu.
async function underGdb(commands) {
  const machine = spawn(qemu, ["-M", "stm32f405-simul", "-kernel", elf, "-display", "none", "-serial", "null", "-monitor", "none",
    "-gdb", `tcp:127.0.0.1:${port}`, "-S"], { stdio: "ignore", windowsHide: true, env });
  for (let i = 0; i < 100 && !(await listening()); i++) await new Promise((resolve) => setTimeout(resolve, 50));
  const script = path.join(work, "cases.gdb");
  writeFileSync(script, ["set pagination off", "set confirm off", `target remote 127.0.0.1:${port}`, ...commands, "kill", "quit", ""].join("\n"));
  const run = spawnSync(gdb, ["-q", "-batch", "-x", script, elf], { encoding: "utf8", timeout: 30000, windowsHide: true, env });
  machine.kill();
  return `${run.stdout}${run.stderr}${run.error ? `\n${run.error.message}` : ""}`;
}
function check(name, ok, detail) {
  if (!ok) failures++;
  console.log(`  ${ok ? "ok    " : "FALHOU"} ${name}: ${detail}`);
}
const value = (text, label) => text.match(new RegExp(`${label}=(0x[0-9a-f]+|\\d+)`))?.[1];

// Escreve `word` no registrador `address`, executando o poke do firmware num passo.
const poke = (address, word) => [`set $r0 = ${address}`, `set $r1 = ${word}`, "set $pc = poke", "stepi"];

// Issue 2697: uma regiao de 32 bytes sem acesso no comeco da pagina de 1 KB escondia do GDB a pagina inteira.
{
  const read = (label) => [`printf "${label}_flash=0x%x\\n", *(unsigned *)0x08000040`, `printf "${label}_sram=0x%x\\n", *(unsigned *)0x20000100`];
  const text = await underGdb([
    ...read("antes"),
    ...poke("0xE000ED98", 0), ...poke("0xE000ED9C", "0x08000000"), ...poke("0xE000EDA0", 9),
    ...poke("0xE000ED98", 1), ...poke("0xE000ED9C", "0x20000000"), ...poke("0xE000EDA0", 9),
    ...poke("0xE000ED94", 5),
    `printf "mpu=0x%x\\n", *(unsigned *)0xE000ED94`,
    ...read("depois"),
  ]);
  const same = ["flash", "sram"].every((where) => value(text, `antes_${where}`) && value(text, `antes_${where}`) === value(text, `depois_${where}`));
  check("leitura com o MPU de 32 bytes (issue 2697)", value(text, "mpu") === "0x5" && same,
        `MPU_CTRL=${value(text, "mpu")}, flash ${value(text, "antes_flash")} -> ${value(text, "depois_flash")}, ` +
        `SRAM ${value(text, "antes_sram")} -> ${value(text, "depois_sram")}${same ? "" : `\n${text.slice(-600)}`}`);
}

// Issue 105: um passo numa instrucao indefinida tem de devolver o controle, ja' no tratador da falha.
{
  const text = await underGdb([
    `printf "tratador=0x%x\\n", *(unsigned *)0x0800000C & ~1`,
    "set $pc = undefined",
    "stepi",
    `printf "pc=0x%x\\n", $pc`,
    `printf "ipsr=%d\\n", $xpsr & 0x1ff`,
  ]);
  check("passo numa instrucao indefinida (issue 105)", value(text, "pc") && value(text, "pc") === value(text, "tratador") && value(text, "ipsr") === "3",
        `pc=${value(text, "pc")} (tratador ${value(text, "tratador")}), excecao ${value(text, "ipsr")}`);
}

rmSync(work, { recursive: true, force: true });
console.log(failures ? `${failures} caso(s) falharam` : "tudo certo");
process.exit(failures ? 1 : 0);
