// Confere se os atalhos do QEMU (laços e esperas que ele pula, docs/72) mudam o que o firmware faz: roda cada projeto
// duas vezes, com e sem eles, e compara toda escrita de registrador que chegou ao Core, com o instante de cada uma.
// As escritas têm de ser as mesmas, na mesma ordem em cada registrador; o instante pode variar um pouco (um laço que lê
// a hora retoma o passo até uma volta depois), e o desvio não pode crescer. Um firmware que imprime millis() e decide
// por ele pode amplificar esse pouco em uma volta inteira do loop(): o número impresso muda e o script só avisa.
//
// Uso: node scripts/test-loop-skip.mjs [--seconds=4] [--qemu=exe] [--max-drift=200] <projeto.lsproj>=<merged.bin> [...]
//   --max-drift: partes por milhão do tempo simulado, entre o fim e o meio da medição (padrão 200)
// Projeto "-": só a placa (--board=esp32s3: a do S3). Um firmware que imprime a hora (millis()) pode escrever outro número: aparece, sem reprovar.
import { execFileSync } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const options = { seconds: "4", "max-drift": "200" };
const cases = [];
for (const arg of process.argv.slice(2)) {
  const option = /^--([\w-]+)=(.*)$/.exec(arg);
  if (option) options[option[1]] = option[2];
  else cases.push(arg);
}
if (!cases.length) {
  console.error("Uso: node scripts/test-loop-skip.mjs [--seconds=4] [--qemu=exe] <projeto.lsproj>=<merged.bin> [...]");
  process.exit(2);
}

function record(item, skip, file) {
  const output = execFileSync(process.execPath, [path.join(root, "scripts", "benchmark-esp32-projects.mjs"), "--rate=0",
    `--seconds=${options.seconds}`, ...["qemu", "board"].filter((o) => options[o]).map((o) => `--${o}=${options[o]}`), item],
  { cwd: root, encoding: "utf8", stdio: ["ignore", "pipe", "ignore"], env: { ...process.env, LASECSIMUL_LOOP_SKIP: skip, LASECSIMUL_EVENT_LOG: file } });
  if (!fs.existsSync(file)) {
    console.error(output);
    return [];
  }
  // A última linha pode estar pela metade: o QEMU é encerrado.
  return fs.readFileSync(file, "utf8").split("\n").slice(0, -2)
    .map((line) => line.trim().split(" ")).filter((f) => f.length === 3)
    .map(([ns, address, value]) => ({ ns: Number(ns), address, value: timeless(address, value) }));
}

// Os pedacos de SPI que ninguem olha vao ao Core juntos (hw/ssi/esp32_spi.c, ESP32_SPI_QUIET, a 0xF90 e 0xF94 do bloco do
// SPI), uma escrita por pedaco: [7:0] o byte, [15:8] quantos ainda vem no mesmo lote e [31:16] quanto falta para o ultimo
// acabar. Os dois campos de cima sao tempo -- onde um lote acaba depende do instante em que o prazo dele vence, que varia
// como os instantes das escritas, e esses ja' sao comparados a parte. Do valor fica o byte: todos, na ordem.
function timeless(address, value) {
  const offset = Number.parseInt(address, 16) & 0xfff;
  if (offset !== 0xf90 && offset !== 0xf94) return value;
  return (BigInt(`0x${value}`) & 0xffn).toString(16).padStart(2, "0");
}

const temporary = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-loop-skip-"));
let failed = false;
for (const item of cases) {
  const at = item.lastIndexOf("="), project = item.slice(0, at);
  const name = project === "-" ? path.basename(item.slice(at + 1).split(/[\\/]\.pio[\\/]/)[0]) : path.basename(project);
  const full = record(item, "0", path.join(temporary, "full.txt"));
  const quick = record(item, "1", path.join(temporary, "quick.txt"));
  if (!full.length || !quick.length) {
    console.log(`${name}: nenhuma escrita registrada (o QEMU tem LASECSIMUL_EVENT_LOG?)`);
    failed = true;
    continue;
  }
  const end = Math.min(full.at(-1).ns, quick.at(-1).ns) - 5e7;
  const group = (events) => {
    const registers = new Map();
    for (const e of events) {
      if (e.ns >= end) break;
      if (!registers.has(e.address)) registers.set(e.address, []);
      registers.get(e.address).push(e);
    }
    return registers;
  };
  const a = group(full), b = group(quick), pairs = [], different = [], printed = [];
  for (const [address, events] of a) {
    const others = b.get(address) ?? [];
    const count = Math.min(events.length, others.length);
    let i = 0;
    for (; i < count && events[i].value === others[i].value; ++i) pairs.push({ ns: events[i].ns, dt: others[i].ns - events[i].ns });
    // A hora impressa (um dígito ASCII): um microssegundo a mais e millis() é outro. Um firmware que decide por ela
    // (if (millis() - t > 200)) pode então imprimir uma volta do loop() antes ou depois, e escrever outro tanto.
    const digit = (v) => /^3[0-9]$/.test(v);
    const printedOther = i < count && digit(events[i].value) && digit(others[i].value);
    if (i < count) (printedOther ? printed : different)
      .push(`0x${address}: a escrita ${i + 1} foi ${events[i].value}, e com os atalhos ${others[i].value}`);
    if (!printedOther && Math.abs(events.length - others.length) > Math.max(3, events.length * 0.005))
      different.push(`0x${address}: ${events.length} escritas, e com os atalhos ${others.length}`);
  }
  pairs.sort((x, y) => x.ns - y.ns);
  const middle = pairs.filter((p) => p.ns > end * 0.45 && p.ns < end * 0.55), last = pairs.filter((p) => p.ns > end * 0.9);
  const mean = (list) => (list.length ? list.reduce((s, p) => s + p.dt, 0) / list.length : NaN);
  const drift = 1e6 * Math.abs(mean(last) - mean(middle)) / (end * 0.45);
  const largest = pairs.reduce((m, p) => Math.max(m, Math.abs(p.dt)), 0);
  const bad = different.length > 0 || drift > Number(options["max-drift"]);
  failed ||= bad;
  console.log(`${bad ? "DIFERE" : "ok    "} ${name}: ${pairs.length} escritas em ${(end / 1e9).toFixed(1)} s simulados, ` +
    `${pairs.filter((p) => p.dt === 0).length} no mesmo nanossegundo, maior diferença ${(largest / 1000).toFixed(1)} us, ` +
    `desvio ${Number.isNaN(drift) ? "?" : drift.toFixed(0)} ppm`);
  for (const line of different.slice(0, 8)) console.log(`         ${line}`);
  if (printed.length) console.log("         um número impresso é outro (a hora?); daí em diante esse registrador só foi contado");
}
fs.rmSync(temporary, { recursive: true, force: true });
process.exit(failed ? 1 : 0);
