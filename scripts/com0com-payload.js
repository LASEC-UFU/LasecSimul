#!/usr/bin/env node
"use strict";

/**
 * com0com 3.0.0.0 embutido no LasecSimul: o usuário cria uma porta serial virtual (ex.: COM3)
 * pelo próprio LasecSimul, sem instalar o com0com à parte nem buscar o driver no Windows Update.
 *
 * O pacote junta duas fontes oficiais e só o que é preciso:
 *  - o DRIVER com assinatura WHQL da Microsoft, o mesmo que o Windows Update instala
 *    ("Vyacheslav Frolov - CNCPorts - 3.0.0.0", arquivo VyacheslavFrolov_CNCPorts_3000.cab, x64):
 *    com0com.sys e os três .inf com os seus .cat. É esse driver que carrega com Secure Boot ligado;
 *    o com0com.sys re-assinado pela CyberCircuits (certificado de 2016) pode falhar (código 52).
 *    Os .inf são os originais do com0com 3.0.0.0 com os ajustes de empacotamento da certificação
 *    (data 10/10/2015, um .cat por .inf); os IDs de hardware não mudam. O .cab também traz um driver
 *    USB da Newland (NLudp), que não tem nada a ver com o com0com e fica de fora;
 *  - `setupc.exe` + `setup.dll` do pacote assinado do SourceForge, que instalam o driver e
 *    criam/removem os pares. Ficam de fora `setupg.exe` (GUI), o desinstalador e o instalador NSIS.
 * Nenhum byte dos arquivos assinados muda (as assinaturas deixariam de valer). Vão junto a licença
 * (GPL-2.0) e o fonte oficial do com0com 3.0.0.0.
 *
 * Uso direto (desenvolvimento): `node scripts/com0com-payload.js` deixa o pacote em
 * dist/cache/com0com/3.0.0.0/payload, onde a extensão rodando do repositório o encontra.
 * O empacotamento (`scripts/package-release.js`) copia o mesmo pacote para `bundled/com0com`.
 */

const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const { spawnSync } = require("child_process");

const repoRoot = path.resolve(__dirname, "..");
const version = "3.0.0.0";
const sourceForgeBase = `https://sourceforge.net/projects/com0com/files/com0com/${version}`;
const downloads = {
  /** Microsoft Update Catalog: "Vyacheslav Frolov - CNCPorts - 10/10/2015 - 3.0.0.0", x64
   * (update IDs 8b7ac115-c76c-40be-8e5b-126f2a24c282 e 9f9019f1-7499-427c-ace4-7d9a026b0fd2). */
  whqlCab: {
    name: "VyacheslavFrolov_CNCPorts_3000_x64.cab",
    url: "https://catalog.s.download.windowsupdate.com/d/msdownload/update/driver/drvs/2017/03/3a6be190-78d5-4d50-8a7d-b957789491d3_1e751599f18446e50375e85c981a9cb7215ba282.cab",
    sha256: "c14225d86e4ad4a8414f7fb44f0014d7a8a1fd1993ec76cf79e5b2e7fe47db51",
  },
  signedZip: {
    name: `com0com-${version}-i386-and-x64-signed.zip`,
    url: `${sourceForgeBase}/com0com-${version}-i386-and-x64-signed.zip/download`,
    sha256: "6e5d4359865277430d4ae88c73fb7e648a0ed8e81aea5002478179cfcb0bb0e1",
  },
  sourceZip: {
    name: `com0com-${version}.zip`,
    url: `${sourceForgeBase}/com0com-${version}.zip/download`,
    sha256: "6751e911f73980b23cc878a456eb99d1dc6d0603c11c1d3ced109abe1c556380",
  },
};
const x64Installer = `Setup_com0com_v${version}_W7_x64_signed.exe`;
/** Arquivos que vão para `x64/`, com o SHA-256 de cada um e de onde saem. */
const whqlFiles = {
  "com0com.sys": "ad88ac144ea83aad589a89c9b24a13ec541997e0fa2270bf5d86b6c85e21e4f4",
  "com0com.inf": "0b67398da48325030d66d41cd24f4e61b3b7e75ca60a58b99fb620c41b0ccc4e",
  "com0com.cat": "faac35d4e5f28eda2a4863743ebcc603243505af71e8b259061c3ddbb4cd0d06",
  "cncport.inf": "2bd7278d5a36d4f4b9e48655acde0a4ccf531e608616d201dd6a66eb4d043839",
  "cncport.cat": "a67243b9b4f06396360b5a43d846db2b39689b42d243cb9b0fb9f51c549c5de7",
  "comport.inf": "7664cedd0796262dec039b6676ff4a9e589ec53207e2b5c55f5748e8eb4e233b",
  "comport.cat": "eb4c1a86b082dd3076e5f5bd2ce8d668624b97ec280d31a944f2c3df345d9b32",
};
const setupFiles = {
  "setupc.exe": "cf007dd1154b1b0e1190dad7840b448d1cfae2abbdd2a80cb8ee3c700cfd42d3",
  "setup.dll": "eaf2da64a93bb65bf27f8c1bcf4d5dd7f0aaaea4e64373dac248146e2912ac02",
};
const payloadFiles = { ...whqlFiles, ...setupFiles };
const cacheDir = path.join(repoRoot, "dist", "cache", "com0com", version);
const defaultPayloadDir = path.join(cacheDir, "payload");

function fail(message) {
  throw new Error(`[com0com-payload] ${message}`);
}

function sha256(filePath) {
  return crypto.createHash("sha256").update(fs.readFileSync(filePath)).digest("hex");
}

function run(command, args) {
  const result = spawnSync(command, args, { cwd: repoRoot, stdio: ["ignore", "pipe", "pipe"], encoding: "utf8" });
  if (result.error) fail(`${command} não executou: ${result.error.message}`);
  if (result.status !== 0) fail(`${command} ${args.join(" ")} falhou (${result.status}): ${result.stderr || result.stdout}`);
  return result.stdout;
}

function downloadVerified(file) {
  const destination = path.join(cacheDir, file.name);
  fs.mkdirSync(cacheDir, { recursive: true });
  if (!fs.existsSync(destination) || sha256(destination) !== file.sha256) {
    fs.rmSync(destination, { force: true });
    run(process.platform === "win32" ? "curl.exe" : "curl",
      ["--fail", "--location", "--silent", "--show-error", "--output", destination, file.url]);
  }
  const actual = sha256(destination);
  if (actual !== file.sha256) fail(`SHA-256 inválido para ${file.name}: ${actual}`);
  return destination;
}

/** O instalador do com0com é NSIS: só o 7-Zip o abre (o tar do Windows não). */
function resolveSevenZip() {
  const configured = String(process.env.LASECSIMUL_7Z || "").trim();
  const candidates = [
    configured,
    ...String(process.env.PATH || "").split(path.delimiter).filter(Boolean).flatMap((dir) => [path.join(dir, "7z.exe"), path.join(dir, "7z")]),
    "C:\\Program Files\\7-Zip\\7z.exe",
  ].filter(Boolean);
  const found = candidates.find((candidate) => fs.existsSync(candidate) && fs.statSync(candidate).isFile());
  if (!found) fail("7-Zip não encontrado (instale o 7-Zip ou defina LASECSIMUL_7Z)");
  return found;
}

function resetDir(dir) {
  fs.rmSync(dir, { recursive: true, force: true });
  fs.mkdirSync(dir, { recursive: true });
}

function copyVerified(fromDir, files, toDir, origin) {
  for (const [name, expected] of Object.entries(files)) {
    const from = path.join(fromDir, name);
    if (!fs.existsSync(from)) fail(`${name} ausente em ${origin}`);
    const actual = sha256(from);
    if (actual !== expected) fail(`SHA-256 inválido para ${name} (${origin}): ${actual}`);
    fs.copyFileSync(from, path.join(toDir, name));
  }
}

/** Baixa, confere e monta o pacote do com0com em `destDir` (substituindo o que houver lá). */
function stageCom0comPayload(destDir = defaultPayloadDir) {
  const cab = downloadVerified(downloads.whqlCab);
  const signedZip = downloadVerified(downloads.signedZip);
  const sourceZip = downloadVerified(downloads.sourceZip);
  const sevenZip = resolveSevenZip();

  const whqlDir = path.join(cacheDir, "whql");
  const zipDir = path.join(cacheDir, "signed");
  const installerDir = path.join(cacheDir, "x64");
  const licenseDir = path.join(cacheDir, "license");
  for (const dir of [whqlDir, zipDir, installerDir, licenseDir]) resetDir(dir);
  run(sevenZip, ["e", "-y", `-o${whqlDir}`, cab, ...Object.keys(whqlFiles)]);
  run(sevenZip, ["e", "-y", `-o${zipDir}`, signedZip, x64Installer]);
  run(sevenZip, ["x", "-y", `-o${installerDir}`, path.join(zipDir, x64Installer), ...Object.keys(setupFiles)]);
  run(sevenZip, ["e", "-y", `-o${licenseDir}`, sourceZip, `com0com-${version}/license.txt`]);

  resetDir(destDir);
  const x64Dir = path.join(destDir, "x64");
  fs.mkdirSync(x64Dir, { recursive: true });
  copyVerified(whqlDir, whqlFiles, x64Dir, downloads.whqlCab.name);
  copyVerified(installerDir, setupFiles, x64Dir, x64Installer);
  fs.copyFileSync(path.join(licenseDir, "license.txt"), path.join(destDir, "license.txt"));
  fs.copyFileSync(sourceZip, path.join(destDir, downloads.sourceZip.name));
  fs.writeFileSync(path.join(destDir, "COM0COM-NOTICE.txt"), [
    `Null-modem emulator (com0com) ${version}, by Vyacheslav Frolov -- https://com0com.sourceforge.net/`,
    "License: GNU General Public License version 2 (license.txt). Source code: com0com-3.0.0.0.zip,",
    "the official source package of this version.",
    "",
    "x64/ holds unmodified copies of signed files from two official packages:",
    "- the driver (com0com.sys, com0com/cncport/comport .inf and .cat) from the WHQL-signed package",
    "  \"Vyacheslav Frolov - CNCPorts - 3.0.0.0\" (DriverVer 10/10/2015) that Windows Update installs:",
    `  ${downloads.whqlCab.url}`,
    `  (SHA-256 ${downloads.whqlCab.sha256}). That build was submitted by FuJian Newland`,
    "  Auto-ID Tech Co.; its INF files differ from the 3.0.0.0 source only in packaging (date, one",
    "  catalog per INF). The unrelated NLudp USB driver in that package is not included;",
    "- setupc.exe and setup.dll from",
    `  ${downloads.signedZip.url.replace(/\/download$/, "")}`,
    `  (SHA-256 ${downloads.signedZip.sha256}), installer ${x64Installer}.`,
    "LasecSimul runs setupc.exe only to install the driver and to create or remove the virtual",
    "serial port pairs the user asks for.",
    "",
    ...Object.entries(payloadFiles).map(([name, hash]) => `${hash}  x64/${name}`),
    "",
  ].join("\n"));
  return destDir;
}

module.exports = { stageCom0comPayload, defaultPayloadDir, payloadFiles, version };

if (require.main === module) {
  try {
    const dir = stageCom0comPayload(process.argv[2] ? path.resolve(process.argv[2]) : defaultPayloadDir);
    console.log(`[com0com-payload] pacote pronto em ${dir}`);
  } catch (error) {
    console.error(error instanceof Error ? error.message : String(error));
    process.exit(1);
  }
}
