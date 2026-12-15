#!/usr/bin/env node
// Mede a partida de um QEMU: do spawn até o laço principal responder pelo QMP, com a máquina já montada.
// A saudação do QMP não serve de marca: sai da thread do monitor antes de a máquina existir; o `query-status` só é
// respondido pelo laço principal. Serve a qualquer QEMU do LasecSimul (ESP32 hoje, STM32 e AVR depois).
//
// Uso: node scripts/measure-qemu-start.mjs --qemu <executavel> [--machine esp32-simul] [--runs 20] [--rom <pasta -L>]
// Sem --rom, usa <pasta do executavel>/esp32/rom/bin quando existe. Para a primeira partida depois de instalar
// (o antivírus examinando os arquivos), copie o QEMU e as DLLs para uma pasta nova e meça com --runs 3.
import { spawn } from "node:child_process";
import { existsSync } from "node:fs";
import net from "node:net";
import path from "node:path";

const argv = process.argv.slice(2);
const option = (name, fallback) => (argv.includes(`--${name}`) ? argv[argv.indexOf(`--${name}`) + 1] : fallback);
const qemu = option("qemu");
if (!qemu) {
  console.error("uso: node scripts/measure-qemu-start.mjs --qemu <executavel> [--machine esp32-simul] [--runs 20] [--rom <pasta>]");
  process.exit(2);
}
const machine = option("machine", "esp32-simul");
const runs = Number(option("runs", "20"));
const defaultRom = path.join(path.dirname(qemu), "esp32", "rom", "bin");
const rom = option("rom", existsSync(defaultRom) ? defaultRom : undefined);
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

function freePort() {
  return new Promise((resolve, reject) => {
    const server = net.createServer();
    server.once("error", reject);
    server.listen(0, "127.0.0.1", () => {
      const { port } = server.address();
      server.close(() => resolve(port));
    });
  });
}

/** Uma tentativa de falar com o QMP: o tempo da resposta do `query-status`, ou undefined se ainda não aceita conexão. */
function askStatus(port, started) {
  return new Promise((resolve) => {
    const socket = net.connect(port, "127.0.0.1");
    let received = "";
    socket.on("connect", () => socket.write('{"execute":"qmp_capabilities"}\n{"execute":"query-status"}\n'));
    socket.on("data", (data) => {
      received += data;
      if (!received.includes('"status"')) return;
      const milliseconds = Number(process.hrtime.bigint() - started) / 1e6;
      socket.write('{"execute":"quit"}\n');
      setTimeout(() => socket.destroy(), 300);
      resolve(milliseconds);
    });
    socket.on("error", () => {
      socket.destroy();
      resolve(undefined);
    });
  });
}

async function measureOnce() {
  const port = await freePort();
  const started = process.hrtime.bigint();
  const child = spawn(qemu, ["-M", machine, "-display", "none", "-S", "-nodefaults", "-serial", "none",
    ...(rom ? ["-L", rom] : []), "-qmp", `tcp:127.0.0.1:${port},server=on,wait=off`], { stdio: ["ignore", "ignore", "pipe"] });
  let errors = "";
  let exitCode = null;
  child.stderr.on("data", (data) => { errors += data; });
  child.on("exit", (code) => { exitCode = code; });
  let milliseconds;
  while (milliseconds === undefined && exitCode === null && Number(process.hrtime.bigint() - started) / 1e6 < 60000) {
    milliseconds = await askStatus(port, started);
    if (milliseconds === undefined) await sleep(5);
  }
  for (let i = 0; i < 100 && exitCode === null; i++) await sleep(20);
  if (exitCode === null) child.kill();
  if (milliseconds === undefined) throw new Error(`o QEMU não respondeu (saída ${exitCode}): ${errors.slice(0, 400)}`);
  return milliseconds;
}

const times = [];
for (let run = 1; run <= runs; run++) {
  const milliseconds = await measureOnce();
  times.push(milliseconds);
  console.log(`partida ${run}: ${milliseconds.toFixed(0)} ms`);
  await sleep(100);
}
times.sort((a, b) => a - b);
const at = (fraction) => times[Math.min(times.length - 1, Math.floor(fraction * times.length))].toFixed(0);
console.log(`${times.length} partidas: mínimo ${at(0)} ms, mediana ${at(0.5)} ms, p90 ${at(0.9)} ms, máximo ${at(1)} ms`);
