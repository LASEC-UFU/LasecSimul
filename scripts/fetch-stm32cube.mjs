#!/usr/bin/env node
// Baixa o STM32Cube do F4 nas versoes que os firmwares do LasecSimul usam, as do pacote STM32CubeF4 v1.29.0: o HAL e o
// CMSIS do dispositivo por git, com o commit conferido, e os cabecalhos do nucleo do CMSIS pelo hash git de cada arquivo.
// Uso: node scripts/fetch-stm32cube.mjs <pasta> (o vendor/ de quem compila: vnext_prototype/guest_stm32_hal,
// examples/stm32f405-primeiros-passos/firmware). Nada disto vai para o repositorio.
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import path from "node:path";

const vendor = path.resolve(process.argv[2] ?? fail("falta a pasta de destino: node scripts/fetch-stm32cube.mjs <pasta>"));
function fail(text) { console.error(text); process.exit(2); }
const REPOS = [
  { dir: "stm32f4xx-hal-driver", url: "https://github.com/STMicroelectronics/stm32f4xx-hal-driver.git", tag: "v1.8.6",
    commit: "6ef30cf0ef6cc29ad518f37b9e6de89b6b815f90" },
  { dir: "cmsis-device-f4", url: "https://github.com/STMicroelectronics/cmsis-device-f4.git", tag: "v2.6.12",
    commit: "8c79dcf2f1d866d139a5d66240083ae6194b6dd1" },
];
// Drivers/CMSIS/Include do STM32CubeF4 v1.29.0 (CMSIS 5): o hash do objeto git de cada um
const CORE_TAG = "v1.29.0";
const CORE = {
  "core_cm4.h": "e21cd149256038244e709070864c347136d5af2a",
  "cmsis_gcc.h": "67bda4ef3c38dadc4471129d39eb4e870dc08fc7",
  "cmsis_compiler.h": "adbf296f15a47a93e5058abddad6742bb4b9854d",
  "cmsis_version.h": "8b4765f186efe577be5245b59c610056d3c54cbc",
  "mpu_armv7.h": "d9eedf81a64c381157c7cfff6f9acfb2309ddff5",
};
const blobSha = (data) => createHash("sha1").update(`blob ${data.length}\0`).update(data).digest("hex");
const git = (cwd, ...args) => execFileSync("git", args, { cwd, encoding: "utf8", stdio: ["ignore", "pipe", "pipe"] }).trim();

mkdirSync(vendor, { recursive: true });
for (const repo of REPOS) {
  const dir = path.join(vendor, repo.dir);
  if (!existsSync(dir)) git(vendor, "-c", "advice.detachedHead=false", "clone", "--quiet", "--depth", "1", "--branch", repo.tag, repo.url, repo.dir);
  const head = git(dir, "rev-parse", "HEAD");
  if (head !== repo.commit) throw new Error(`${repo.dir} ${repo.tag}: commit ${head}, esperado ${repo.commit}`);
  console.log(`${repo.dir} ${repo.tag} ${head.slice(0, 12)} conferido`);
}
const include = path.join(vendor, "cmsis-core");
mkdirSync(include, { recursive: true });
for (const [name, sha] of Object.entries(CORE)) {
  const file = path.join(include, name);
  if (!existsSync(file) || blobSha(readFileSync(file)) !== sha) {
    const response = await fetch(`https://raw.githubusercontent.com/STMicroelectronics/STM32CubeF4/${CORE_TAG}/Drivers/CMSIS/Include/${name}`);
    if (!response.ok) throw new Error(`${name}: HTTP ${response.status}`);
    writeFileSync(file, Buffer.from(await response.arrayBuffer()));
  }
  const got = blobSha(readFileSync(file));
  if (got !== sha) throw new Error(`${name}: hash ${got}, esperado ${sha}`);
}
console.log(`CMSIS ${Object.keys(CORE).length} cabecalhos de STM32CubeF4 ${CORE_TAG} conferidos`);
