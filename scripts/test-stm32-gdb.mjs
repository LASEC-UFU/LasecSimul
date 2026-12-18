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

if (argv.includes("--no-hmp")) {
  const text = await underGdb([
    "python",
    "try:",
    "  gdb.execute('monitor info registers')",
    "except gdb.error as error:",
    "  print('hmp_rejected=' + str(error))",
    "end",
    "printf \"after_hmp_pc=0x%x\\n\", $pc",
    ...poke("0x20000100", "0x12345678"),
    "printf \"after_hmp_store=0x%x\\n\", *(unsigned *)0x20000100",
  ]);
  const rejected = /hmp_rejected=.*does not support/.test(text);
  const continued = !!value(text, "after_hmp_pc") && value(text, "after_hmp_store") === "0x12345678";
  check("GDB without HMP terminal", rejected && continued &&
    !!value(text, "after_hmp_pc") && value(text, "after_hmp_store") === "0x12345678",
    `unsupported monitor command leaves memory/step available${rejected && continued ? "" : `\n${text.slice(-1000)}`}`);
}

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

// Owned MMIO must share one register bank between executed stores and GDB.
if (argv.includes("--owned-mmio")) {
  const text = await underGdb([
    `printf "debug_id=0x%x\\n", *(unsigned *)0xE0042000`,
    ...poke("0xE0042008", "0xffffffff"),
    `printf "debug_word=0x%x\\n", *(unsigned *)0xE0042008`,
    "set {unsigned char}0xE0042009 = 0",
    `printf "debug_byte=0x%x\\n", *(unsigned *)0xE0042008`,
    "set {unsigned short}0xE0042008 = 0",
    `printf "debug_half=0x%x\\n", *(unsigned *)0xE0042008`,
    "set {unsigned}0xE0042000 = 0",
    `printf "debug_ro=0x%x\\n", *(unsigned *)0xE0042000`,
  ]);
  const ok = value(text, "debug_id") === "0x10076413" && value(text, "debug_ro") === "0x10076413"
    && value(text, "debug_word") === "0x6e01dff" && value(text, "debug_byte") === "0x6e000ff"
    && value(text, "debug_half") === "0x6e00000";
  check("owned DBGMCU: CPU/GDB share masks and byte lanes", ok,
    ok ? "ID read-only; executed word store and GDB byte/halfword writes agree" : text);
}

if (argv.includes("--owned-storage")) {
  const text = await underGdb([
    `printf "storage_flash=0x%x\\n", *(unsigned *)0x08000000`,
    `printf "storage_boot=0x%x\\n", *(unsigned *)0`,
    ...poke("0x20000100", "0x12345678"),
    `printf "storage_sram=0x%x\\n", *(unsigned *)0x20000100`,
    ...poke("0x10000000", "0x76543210"),
    `printf "storage_ccm=0x%x\\n", *(unsigned *)0x10000000`,
    ...poke("0x08000000", 0),
    `printf "storage_ro=0x%x\\n", *(unsigned *)0x08000000`,
    `printf "storage_identity=0x%x\\n", *(unsigned *)0x1fff7a18`,
  ]);
  const flash = value(text, "storage_flash");
  const ok = !!flash && flash !== "0x0" && flash === value(text, "storage_boot") && flash === value(text, "storage_ro")
    && value(text, "storage_sram") === "0x12345678" && value(text, "storage_ccm") === "0x76543210"
    && value(text, "storage_identity") === "0x4c534543";
  check("owned storage: boot alias, RAM, CCM, read-only flash and system ROM", ok,
    ok ? "CPU stores and debugger reads agree; flash alias and identity preserved" : text);
}

if (argv.includes("--owned-bitband")) {
  const text = await underGdb([
    ...poke("0x20000100", "0xa5a5a5a5"),
    ...poke("0x22002000", 2),
    `printf "band_clear=0x%x\\n", *(unsigned *)0x20000100`,
    ...poke("0x22002004", 3),
    `printf "band_set=0x%x\\n", *(unsigned *)0x20000100`,
    `printf "band_zero=%u\\n", *(unsigned *)0x22002000`,
    `printf "band_one=%u\\n", *(unsigned *)0x22002004`,
    "set {unsigned short}0x20000200 = 0x7001", // strb r1, [r0]
    "set $r0 = 0x22002008", "set $r1 = 0", "set $pc = 0x20000200", "stepi",
    `printf "band_byte_fallback=0x%x\\n", *(unsigned *)0x20000100`,
  ]);
  const ok = value(text, "band_clear") === "0xa5a5a5a4" && value(text, "band_set") === "0xa5a5a5a6"
    && value(text, "band_zero") === "0" && value(text, "band_one") === "1"
    && value(text, "band_byte_fallback") === "0xa5a5a5a2";
  check("SRAM bitband: CPU word accesses, debugger reads and byte fallback", ok,
    ok ? "bit 0 selected; neighboring bits and legacy byte store preserved" : text);
}

rmSync(work, { recursive: true, force: true });
console.log(failures ? `${failures} caso(s) falharam` : "tudo certo");
process.exit(failures ? 1 : 0);
