#!/usr/bin/env node
"use strict";

const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const { spawnSync } = require("child_process");
const { stagePlcToolchain } = require("./stage-plc-toolchain");
const { stageCom0comPayload } = require("./com0com-payload");
const { verifyPair: verifyFpgaRuntimePair, receiptPath: fpgaReceiptPath } = require("./fpga-runtime-pair");

const repoRoot = path.resolve(__dirname, "..");
const extensionDir = path.join(repoRoot, "extension");
const extensionPackageJsonPath = path.join(extensionDir, "package.json");
const extensionPackage = JSON.parse(fs.readFileSync(extensionPackageJsonPath, "utf8"));

const packageName = "lasecsimul-vscode-extension";
const packageDescription = extensionPackage.description || "LasecSimul VS Code extension";
const packageVersion = extensionPackage.version || "0.0.0";

const targets = {
  win32: {
    vsceTarget: "win32-x64",
    coreBinaryName: "lasecsimul-core.exe",
    nativeInstallerExtension: ".exe",
    nativeInstallerName: `${extensionPackage.name}-${packageVersion}-win32-x64-setup.exe`,
  },
  linux: {
    vsceTarget: "linux-x64",
    coreBinaryName: "lasecsimul-core",
    nativeInstallerExtension: ".deb",
    nativeInstallerName: `${packageName}_${packageVersion}_amd64.deb`,
  },
};

const target = targets[process.platform];
if (!target) {
  console.error(`[package-release] plataforma nao suportada para empacotamento: ${process.platform}`);
  process.exit(1);
}

const releaseRoot = path.join(repoRoot, "dist", "release", target.vsceTarget);
const stagingRoot = path.join(repoRoot, "dist", "staging", target.vsceTarget);
const stagingExtensionDir = path.join(stagingRoot, "extension");
const bundledRoot = path.join(stagingExtensionDir, "bundled");
const qemuRuntimeManifestPath = path.join(repoRoot, "orchestrator", ".ai", "QEMU_RUNTIME.json");
const windowsSystemDllNames = new Set([
  "advapi32.dll", "bcrypt.dll", "cfgmgr32.dll", "comdlg32.dll", "crypt32.dll",
  "dbghelp.dll", "dnsapi.dll", "gdi32.dll", "imm32.dll", "iphlpapi.dll",
  "kernel32.dll", "msvcrt.dll", "netapi32.dll", "nsi.dll", "ole32.dll",
  "oleaut32.dll", "powrprof.dll", "psapi.dll", "rpcrt4.dll", "secur32.dll",
  "setupapi.dll", "shell32.dll", "shlwapi.dll", "user32.dll", "userenv.dll",
  "uxtheme.dll", "version.dll", "winmm.dll", "winspool.drv", "ws2_32.dll",
  "wtsapi32.dll", "ucrtbase.dll",
]);
const tapWindowsVersion = "9.27.0";
const tapWindowsBinarySha256 = "36e2609b7ceefedcb978ce5c48caf9e0e5af83423717c4e2e3c1d7ebca8f62a5";
const tapWindowsSourceSha256 = "9348c6142e9a676e8dc0408062957fe4d80baf224d080b8e2b9e519b7ad7f3e8";

function run(command, args, cwd) {
  console.log(`[package-release] ${command} ${args.join(" ")} (cwd=${cwd})`);
  const result = spawnSync(command, args, {
    cwd,
    stdio: "inherit",
    shell: process.platform === "win32",
  });
  if (result.error) {
    console.error(`[package-release] falha ao executar ${command}: ${result.error.message}`);
    process.exit(1);
  }
  if (result.status !== 0) {
    process.exit(result.status === null ? 1 : result.status);
  }
}

function ensureFile(filePath, description) {
  if (!fs.existsSync(filePath)) {
    console.error(`[package-release] ${description} nao encontrado: ${filePath}`);
    process.exit(1);
  }
}

function ensureDir(dirPath, description) {
  if (!fs.existsSync(dirPath)) {
    console.error(`[package-release] ${description} nao encontrado: ${dirPath}`);
    process.exit(1);
  }
}

function resetDir(dirPath) {
  // Antivírus/indexadores do Windows podem manter arquivos recém-gerados pelo dotnet por alguns
  // milissegundos. O retry nativo torna o empacotamento idempotente sem mascarar erro persistente.
  fs.rmSync(dirPath, { recursive: true, force: true, maxRetries: 8, retryDelay: 250 });
  fs.mkdirSync(dirPath, { recursive: true });
}

function copyFileTo(src, dest) {
  fs.mkdirSync(path.dirname(dest), { recursive: true });
  fs.copyFileSync(src, dest);
}

function findFileCaseInsensitive(dirPath, fileName) {
  if (!dirPath || !fs.existsSync(dirPath) || !fs.statSync(dirPath).isDirectory()) return null;
  const wanted = fileName.toLowerCase();
  const match = fs.readdirSync(dirPath, { withFileTypes: true })
    .find((entry) => entry.isFile() && entry.name.toLowerCase() === wanted);
  return match ? path.join(dirPath, match.name) : null;
}

function findExecutableOnPath(fileNames) {
  const pathEntries = String(process.env.PATH || "").split(path.delimiter).filter(Boolean);
  for (const dirPath of pathEntries) {
    for (const fileName of fileNames) {
      const match = findFileCaseInsensitive(dirPath, fileName);
      if (match) return match;
    }
  }
  return null;
}

function isWindowsSystemDll(fileName) {
  const lower = fileName.toLowerCase();
  if (lower.startsWith("api-ms-win-") || lower.startsWith("ext-ms-win-")) return true;
  if (windowsSystemDllNames.has(lower)) return true;
  const windowsRoot = process.env.SystemRoot || process.env.WINDIR || "C:\\Windows";
  return Boolean(
    findFileCaseInsensitive(path.join(windowsRoot, "System32"), fileName) ||
    findFileCaseInsensitive(path.join(windowsRoot, "SysWOW64"), fileName)
  );
}

function readPeImports(objdumpPath, filePath) {
  const result = spawnSync(objdumpPath, ["-p", filePath], {
    encoding: "utf8",
    windowsHide: true,
    shell: false,
    maxBuffer: 64 * 1024 * 1024,
  });
  if (result.error || result.status !== 0) {
    const detail = result.error ? result.error.message : String(result.stderr || result.stdout || "").trim();
    throw new Error(`nao foi possivel inspecionar imports PE de ${filePath}: ${detail}`);
  }
  return [...String(result.stdout || "").matchAll(/DLL Name:\s*([^\s]+)/gi)].map((match) => match[1]);
}

/** Materializa o fechamento transitivo das DLLs importadas pelo QEMU. */
function stageWindowsQemuDependencyClosure(sourceQemuBin, stagedQemuBin) {
  const objdumpPath = findExecutableOnPath(["objdump.exe", "llvm-objdump.exe"]);
  if (!objdumpPath) {
    throw new Error("objdump.exe nao encontrado no PATH; impossivel certificar dependencias do QEMU Windows");
  }

  const pathEntries = String(process.env.PATH || "").split(path.delimiter).filter(Boolean);
  const searchDirs = [sourceQemuBin, stagedQemuBin, ...pathEntries];
  const stagedNames = new Map(
    fs.readdirSync(stagedQemuBin, { withFileTypes: true })
      .filter((entry) => entry.isFile())
      .map((entry) => [entry.name.toLowerCase(), entry.name])
  );
  // O executavel do ESP e os das compilacoes extras (o qemu-system-arm do STM32): os mesmos DLLs, uma vez so'.
  const executables = ["qemu-system-xtensa.exe", ...extraQemuExecutables()];
  const runtimeNames = new Map(executables.map((name) => [name.toLowerCase(), name]));
  const inspected = new Set();
  const queue = executables.map((name) => path.join(stagedQemuBin, name));

  while (queue.length > 0) {
    const current = queue.shift();
    const currentKey = path.basename(current).toLowerCase();
    if (inspected.has(currentKey)) continue;
    inspected.add(currentKey);
    for (const importedName of readPeImports(objdumpPath, current)) {
      const importedKey = importedName.toLowerCase();
      if (isWindowsSystemDll(importedName) || runtimeNames.has(importedKey)) continue;
      let source = null;
      for (const dirPath of searchDirs) {
        source = findFileCaseInsensitive(dirPath, importedName);
        if (source) break;
      }
      if (!source) {
        throw new Error(`dependencia QEMU nao resolvida: ${importedName} (importada por ${path.basename(current)})`);
      }
      let stagedName = stagedNames.get(importedKey);
      if (!stagedName) {
        stagedName = path.basename(source);
        copyFileTo(source, path.join(stagedQemuBin, stagedName));
        stagedNames.set(importedKey, stagedName);
      }
      runtimeNames.set(importedKey, stagedName);
      queue.push(path.join(stagedQemuBin, stagedName));
    }
  }
  return [...runtimeNames.values()].sort((a, b) => a.localeCompare(b));
}

function verifyWindowsQemuWithCleanPath(stagedQemuBin) {
  const windowsRoot = process.env.SystemRoot || process.env.WINDIR || "C:\\Windows";
  const qemuPath = path.join(stagedQemuBin, "qemu-system-xtensa.exe");
  const result = spawnSync(qemuPath, ["--version"], {
    cwd: stagedQemuBin,
    encoding: "utf8",
    windowsHide: true,
    shell: false,
    env: {
      SystemRoot: windowsRoot,
      WINDIR: windowsRoot,
      ComSpec: process.env.ComSpec || path.join(windowsRoot, "System32", "cmd.exe"),
      PATH: [path.join(windowsRoot, "System32"), windowsRoot].join(path.delimiter),
    },
  });
  if (result.error || result.status !== 0) {
    const status = result.status === null ? "unavailable" : `0x${(result.status >>> 0).toString(16)}`;
    const detail = result.error ? result.error.message : String(result.stderr || result.stdout || "").trim();
    throw new Error(`QEMU empacotado nao inicia com PATH limpo: exit=${status} ${detail}`);
  }
  console.log("[package-release] QEMU Windows autocontido: --version PASS com PATH limpo");
}

function copyDirFiltered(src, dest, excludedNames = new Set()) {
  fs.cpSync(src, dest, {
    recursive: true,
    filter: (source) => {
      const base = path.basename(source);
      return !excludedNames.has(base);
    },
  });
}

function writeFile(filePath, content, mode) {
  fs.mkdirSync(path.dirname(filePath), { recursive: true });
  fs.writeFileSync(filePath, content, "utf8");
  if (mode !== undefined) fs.chmodSync(filePath, mode);
}

function resolveLicenseSource() {
  const candidates = ["LICENSE", "LICENSE.md", "LICENSE.txt", "license", "license.md", "license.txt", "COPYING", "COPYING.txt"];
  for (const candidate of candidates) {
    const candidatePath = path.join(repoRoot, candidate);
    if (fs.existsSync(candidatePath) && fs.statSync(candidatePath).isFile()) {
      return candidatePath;
    }
  }
  return null;
}

function createFallbackLicenseText() {
  const year = new Date().getFullYear();
  return [
    "LasecSimul",
    "",
    `Copyright (c) ${year} LasecSimul contributors.`,
    "",
    "All rights reserved.",
    "",
    "No license file was present in the repository at packaging time.",
    "Until the project maintainers publish a specific license grant, use, copying,",
    "modification, and redistribution of this software are not permitted except",
    "as allowed by applicable law or by prior written permission from the authors.",
    "",
  ].join("\n");
}

function stageLicenseFile() {
  const resolvedLicensePath = resolveLicenseSource();
  const stagedLicensePath = path.join(stagingExtensionDir, "LICENSE.txt");
  if (resolvedLicensePath) {
    copyFileTo(resolvedLicensePath, stagedLicensePath);
  } else {
    writeFile(stagedLicensePath, createFallbackLicenseText());
  }

  const runtimeExceptionPath = path.join(repoRoot, "LICENSE-RUNTIME-EXCEPTION.txt");
  if (fs.existsSync(runtimeExceptionPath)) {
    copyFileTo(runtimeExceptionPath, path.join(stagingExtensionDir, "LICENSE-RUNTIME-EXCEPTION.txt"));
  }
}

function sha256(filePath) {
  const hash = crypto.createHash("sha256");
  hash.update(fs.readFileSync(filePath));
  return hash.digest("hex");
}

function validateWindowsAdapterDependencies(adapterPath) {
  if (process.platform !== "win32") return;
  ensureFile(adapterPath, "adapter ESP32 Windows");
  const binaryText = fs.readFileSync(adapterPath).toString("latin1").toLowerCase();
  const forbiddenDependencies = [
    "libwinpthread-1.dll",
    "libstdc++-6.dll",
    "libgcc_s_seh-1.dll",
    "msvcp140d.dll",
    "vcruntime140d.dll",
    "vcruntime140_1d.dll",
    "ucrtbased.dll",
  ].filter((dependency) => binaryText.includes(dependency));
  if (forbiddenDependencies.length > 0) {
    console.error(
      `[package-release] adapter.dll nao pode ser publicado: dependencias ausentes/debug: ` +
      forbiddenDependencies.join(", ")
    );
    console.error("[package-release] rode 'node scripts/build-mcu-adapters.js --clean --config Release' com MSVC.");
    process.exit(1);
  }
}

const verifyAdapterIndex = process.argv.indexOf("--verify-windows-adapter");
if (verifyAdapterIndex >= 0) {
  const adapterPath = process.argv[verifyAdapterIndex + 1];
  if (!adapterPath) {
    console.error("[package-release] informe o caminho depois de --verify-windows-adapter");
    process.exit(2);
  }
  validateWindowsAdapterDependencies(path.resolve(adapterPath));
  console.log(`[package-release] dependencias do adapter Windows aprovadas: ${path.resolve(adapterPath)}`);
  process.exit(0);
}

function downloadVerified(url, destination, expectedSha256) {
  fs.mkdirSync(path.dirname(destination), { recursive: true });
  if (!fs.existsSync(destination) || sha256(destination) !== expectedSha256) {
    if (fs.existsSync(destination)) fs.rmSync(destination, { force: true });
    run("curl.exe", ["--fail", "--location", "--output", destination, url], repoRoot);
  }
  const actual = sha256(destination);
  if (actual !== expectedSha256) {
    console.error(`[package-release] SHA-256 invalido para ${path.basename(destination)}: ${actual}`);
    process.exit(1);
  }
}

function stageTapWindowsPayload(bootstrapperStageDir) {
  const cacheDir = path.join(repoRoot, "dist", "cache", "tap-windows6", tapWindowsVersion);
  const binaryZip = path.join(cacheDir, "dist.win10.zip");
  const sourceZip = path.join(cacheDir, `tap-windows6-${tapWindowsVersion}-source.zip`);
  downloadVerified(
    `https://github.com/OpenVPN/tap-windows6/releases/download/${tapWindowsVersion}/dist.win10.zip`,
    binaryZip,
    tapWindowsBinarySha256
  );
  downloadVerified(
    `https://github.com/OpenVPN/tap-windows6/archive/refs/tags/${tapWindowsVersion}.zip`,
    sourceZip,
    tapWindowsSourceSha256
  );

  const extractDir = path.join(cacheDir, "extracted");
  const sourceExtractDir = path.join(cacheDir, "source");
  resetDir(extractDir);
  resetDir(sourceExtractDir);
  run("tar.exe", ["-xf", binaryZip, "-C", extractDir], repoRoot);
  run("tar.exe", ["-xf", sourceZip, "-C", sourceExtractDir], repoRoot);

  const payloadDir = path.join(bootstrapperStageDir, "tap-windows6");
  fs.mkdirSync(path.join(payloadDir, "amd64"), { recursive: true });
  const binaryRoot = path.join(extractDir, "dist.win10", "amd64");
  for (const fileName of ["devcon.exe", "OemVista.inf", "tap0901.cat", "tap0901.sys"]) {
    copyFileTo(path.join(binaryRoot, fileName), path.join(payloadDir, "amd64", fileName));
  }
  const sourceRoot = path.join(sourceExtractDir, `tap-windows6-${tapWindowsVersion}`);
  copyFileTo(path.join(sourceRoot, "COPYING"), path.join(payloadDir, "COPYING"));
  copyFileTo(path.join(sourceRoot, "COPYRIGHT.GPL"), path.join(payloadDir, "COPYRIGHT.GPL"));
  copyFileTo(sourceZip, path.join(payloadDir, path.basename(sourceZip)));
  writeFile(path.join(payloadDir, "VERSION.txt"), [
    `TAP-Windows6 ${tapWindowsVersion}`,
    `Binary source: https://github.com/OpenVPN/tap-windows6/releases/tag/${tapWindowsVersion}`,
    `dist.win10.zip SHA-256: ${tapWindowsBinarySha256}`,
    `source.zip SHA-256: ${tapWindowsSourceSha256}`,
    "License: GPL-2.0; see COPYING and COPYRIGHT.GPL.",
    "",
  ].join("\n"));
}

function resolveCoreExecutable() {
  const coreBuildDir = path.join(repoRoot, "core", "build");
  const releaseCandidate = process.platform === "win32"
    ? path.join(coreBuildDir, "Release", target.coreBinaryName)
    : path.join(coreBuildDir, target.coreBinaryName);
  if (!fs.existsSync(releaseCandidate)) {
    console.error(
      `[package-release] Core Release nao encontrado: ${releaseCandidate}. ` +
      "Rode 'node scripts/build-core.js --clean --config Release'; Debug/artefatos antigos nunca sao aceitos."
    );
    process.exit(1);
  }
  console.log(
    `[package-release] Core Release selecionado: ${releaseCandidate} ` +
    `(sha256=${sha256(releaseCandidate)})`
  );
  return releaseCandidate;
}

function stageExtensionFiles() {
  const filesToCopy = [
    "package.json",
    "package-lock.json",
    // `SchematicPanel.ts`/`ComponentPaletteViewProvider.ts` referenciam esses 2 CSS direto de
    // `src/ui/...` em tempo de execucao (vscode.Uri.joinPath(this.extensionUri, "src", "ui", ...)) --
    // nunca copiados/compilados pra `out`/`out-webview`/`media` por nenhum passo do `tsc` (que so
    // processa .ts). Sem isto aqui, o VSIX empacotado nunca tinha esses arquivos: o webview carregava
    // sem NENHUM CSS custom, caindo no layout padrao do navegador (ex: <button> vira inline-block e
    // "empilha" em grade, em vez da lista de 1 coluna esperada) -- bug real reportado pelo usuario
    // comparando a extensao instalada via workflow com o compile local (paleta em grade vs. lista).
    path.join("src", "ui", "webview", "styles.css"),
    path.join("src", "ui", "palette", "styles.css"),
  ];

  for (const relativePath of filesToCopy) {
    const sourcePath = path.join(extensionDir, relativePath);
    ensureFile(sourcePath, "arquivo da extension");
    copyFileTo(sourcePath, path.join(stagingExtensionDir, relativePath));
  }

  // Editor OpenPLC (scripts/build-openplc-workspace.js): sem ele os projetos PLC novos abririam
  // num aviso de "editor indisponível". Falha aqui em vez de publicar um pacote sem o editor.
  for (const relativePath of [
    path.join("media", "openplc-workspace", "webview", "openplc.js"),
    path.join("media", "openplc-workspace", "webview", "openplc.css"),
    path.join("media", "openplc-workspace", "host", "host.js"),
  ]) {
    ensureFile(path.join(extensionDir, relativePath), "editor OpenPLC (rode node scripts/build-openplc-workspace.js)");
  }

  for (const dirName of ["out", "out-webview", "media"]) {
    const sourceDir = path.join(extensionDir, dirName);
    if (fs.existsSync(sourceDir)) {
      copyDirFiltered(sourceDir, path.join(stagingExtensionDir, dirName));
    }
  }

  writeFile(path.join(stagingExtensionDir, "README.md"), createReleaseReadme());
  stageLicenseFile();
}

function createReleaseReadme() {
  return [
    `# ${extensionPackage.displayName || extensionPackage.name}`,
    "",
    packageDescription,
    "",
    "## Conteudo do pacote",
    "",
    "- Extensao VS Code empacotada por plataforma",
    "- Core nativo embutido",
    "- Bibliotecas ABI/QEMU/subcircuitos embutidas",
    "- No Windows: TAP-Windows6 9.27.0, bridge física e gateway Ethernet central",
    "",
    "## Instalacao",
    "",
    "Use o instalador nativo fornecido com esta release ou instale o `.vsix` manualmente via CLI do editor:",
    "",
    "```bash",
    "code --install-extension <arquivo.vsix> --force",
    "```",
    "",
  ].join("\n");
}

// Caminhos de `component-catalog.json` (dev) sao relativos a `extensionPath` (mesma convencao de
// `deviceLibraries`, ver `UnifiedCatalog.ts`/`catalogCommands.ts`) -- em dev isso e "../devices/...",
// em pacote instalado vira "./bundled/devices/...". So reescreve o prefixo "../", nunca inventa um
// caminho novo.
function rewriteToBundledPath(relativePath) {
  return relativePath.startsWith("../") ? `./bundled/${relativePath.slice(3)}` : relativePath;
}

function stageBundledCatalog() {
  const sourceCatalogPath = path.join(repoRoot, "project", "schema", "component-catalog.json");
  const catalog = JSON.parse(fs.readFileSync(sourceCatalogPath, "utf8"));
  catalog.deviceLibraries = [
    "./bundled/devices/library.json",
    "./bundled/mcu-adapters/library.json",
    "./bundled/subcircuits/library.json",
  ];
  // Bug real corrigido aqui: isto ZERAVA os ~68 dispositivos embutidos (portas logicas, sensores,
  // displays, adaptador ESP32/QEMU -- tudo que nao esta em `items[]` estatico) toda vez que um
  // pacote era gerado -- eles so aparecem na paleta via `registeredSources[]`
  // (`catalogCommands.ts::refreshUnifiedCatalogState` le DAI, nunca de `deviceLibraries[]`, que so
  // manda o Core CARREGAR o plugin pra fins de simulacao). Reescreve os caminhos pro layout
  // empacotado em vez de descartar as entradas.
  catalog.registeredSources = Array.isArray(catalog.registeredSources)
    ? catalog.registeredSources.map((source) => ({
        ...source,
        ...(typeof source.filePath === "string" ? { filePath: rewriteToBundledPath(source.filePath) } : {}),
        ...(typeof source.libraryPath === "string" ? { libraryPath: rewriteToBundledPath(source.libraryPath) } : {}),
      }))
    : [];
  const destPath = path.join(bundledRoot, "project", "schema", "component-catalog.json");
  writeFile(destPath, `${JSON.stringify(catalog, null, 2)}\n`);
}

/** Os chips que o QEMU emula, cada um com a sua maquina, o seu adaptador e as suas ROMs (devices/qemu-esp32/qemu.json). */
function emulatedChips() {
  // Sem qemu.json e' a base anterior a ele (depois de um qemu.py rollback): so' o ESP32 classico.
  const definition = path.join(repoRoot, "devices", "qemu-esp32", "qemu.json");
  if (!fs.existsSync(definition)) {
    return [{ machine: "esp32-simul", adapter: "mcu-adapters/espressif-esp32", roms: ["esp32/rom/bin/esp32-v3-rom.bin", "esp32/rom/bin/esp32-v3-rom-app.bin"] }];
  }
  return Object.values(JSON.parse(fs.readFileSync(definition, "utf8")).chips);
}

/** Os executaveis das compilacoes extras de qemu.json (build.extra), com a extensao do Windows. */
function extraQemuExecutables() {
  const definition = path.join(repoRoot, "devices", "qemu-esp32", "qemu.json");
  if (!fs.existsSync(definition)) return [];
  return Object.keys(JSON.parse(fs.readFileSync(definition, "utf8")).runtime["win32-x64"].extra || {});
}

/** O executavel de cada chip (o do ESP, ou chips[].executable) abre a maquina dele, e as ROMs estao ao lado. */
function verifyEmulatedChips(executable, env) {
  const suffix = path.extname(executable);
  const machinesOf = new Map();
  for (const chip of emulatedChips()) {
    const own = path.join(path.dirname(executable), (chip.executable || "qemu-system-xtensa") + suffix);
    if (!machinesOf.has(own)) {
      ensureFile(own, `QEMU de ${chip.machine}`);
      const result = spawnSync(own, ["-machine", "help"], { cwd: path.dirname(own), encoding: "utf8", env, windowsHide: true });
      machinesOf.set(own, { result, machines: new Set(String(result.stdout || "").split(/\r?\n/).map((line) => line.split(/\s/)[0])) });
    }
    const { result, machines } = machinesOf.get(own);
    if (result.error || result.status !== 0 || !machines.has(chip.machine)) {
      throw new Error(`QEMU empacotado nao abre a maquina ${chip.machine}: ${result.error ? result.error.message : result.stderr}`);
    }
    for (const rom of chip.roms) ensureFile(path.join(path.dirname(executable), ...rom.split("/")), `ROM de ${chip.machine}`);
  }
  // Um adaptador de um chip que o QEMU empacotado nao emula daria uma placa que nao liga.
  const emulated = new Set(emulatedChips().map((chip) => chip.adapter));
  const library = JSON.parse(fs.readFileSync(path.join(repoRoot, "mcu-adapters", "library.json"), "utf8"));
  for (const { manifest } of library.mcus) {
    const adapter = `mcu-adapters/${path.dirname(manifest)}`;
    const qemuBinary = JSON.parse(fs.readFileSync(path.join(repoRoot, "mcu-adapters", manifest), "utf8")).qemuBinary;
    if (qemuBinary && !emulated.has(adapter)) {
      throw new Error(`${adapter} precisa de um chip que o QEMU empacotado nao emula (devices/qemu-esp32/qemu.json): ` +
        "depois de um qemu.py rollback, tire-o de mcu-adapters/library.json");
    }
    if (qemuBinary) ensureFile(path.join(path.dirname(executable), qemuBinary + suffix), `${qemuBinary} de ${adapter}`);
  }
  console.log(`[package-release] QEMU: ${emulatedChips().map((chip) => chip.machine).join(", ")} e as ROMs OK`);
}

/** Os executaveis extras (o do STM32) sao os certificados (extra_executables_sha256 de QEMU_RUNTIME.json). */
function verifyCertifiedExtraQemu(binDir, manifest, location) {
  const certified = manifest.extra_executables_sha256 || {};
  for (const name of extraQemuExecutables()) {
    const expected = String(certified[name] || "").toUpperCase();
    const actual = sha256(path.join(binDir, name)).toUpperCase();
    if (!/^[0-9A-F]{64}$/.test(expected) || actual !== expected) {
      throw new Error(`QEMU ${name} ${location} nao e o runtime certificado: esperado=${expected || "nada"} atual=${actual}`);
    }
  }
}

function verifyCertifiedQemuRuntime(filePath, location) {
  ensureFile(qemuRuntimeManifestPath, "manifesto do runtime QEMU certificado");
  let manifest;
  try {
    manifest = JSON.parse(fs.readFileSync(qemuRuntimeManifestPath, "utf8"));
  } catch (error) {
    throw new Error(`QEMU_RUNTIME.json invalido: ${error instanceof Error ? error.message : String(error)}`);
  }
  const expected = String(manifest.canonical_executable_sha256 || "").trim().toUpperCase();
  if (!/^[0-9A-F]{64}$/.test(expected)) {
    throw new Error("QEMU_RUNTIME.json nao contem canonical_executable_sha256 valido");
  }
  ensureFile(filePath, `QEMU ${location}`);
  const actual = sha256(filePath).toUpperCase();
  if (actual !== expected) {
    throw new Error(
      `QEMU ${location} nao e o runtime certificado: esperado=${expected} atual=${actual} arquivo=${filePath}`
    );
  }
  return { expected, manifest };
}

/** Fotos vetorizadas (LD301, FY301, TT301, CLP, P&ID...) vão com o PNG já pronto ao lado do SVG: a
 * extensão usa esse PNG no esquemático em vez de pedir ao Chromium que redesenhe milhares de curvas a
 * cada passo de zoom (docs/70). Usa o mesmo módulo compilado que a extensão (`out/catalog`). */
function prebuildPhotoRasters(directories) {
  const modulePath = path.join(extensionDir, "out", "catalog", "rasterizedImages.js");
  ensureFile(modulePath, "módulo de rasterização das fotos (rode npm run compile)");
  const { prebuildHeavySvgRasters, prebuildPaletteIcons } = require(modulePath);
  const written = prebuildHeavySvgRasters(directories);
  console.log(`[package-release] fotos vetorizadas pré-rasterizadas: ${written.length}`);
  // Miniaturas da paleta: também para os ícones de media/components.
  const icons = prebuildPaletteIcons([...directories, path.join(stagingExtensionDir, "media", "components")]);
  console.log(`[package-release] miniaturas da paleta: ${icons.length}`);
  if (icons.length === 0) throw new Error("nenhuma miniatura da paleta foi gerada");
  for (const file of written) console.log(`  ${path.relative(bundledRoot, file)}`);
}

function stageWindowsQemu(stagedQemuBin) {
  const sourceQemuBin = path.join(repoRoot, "devices", "qemu-esp32", "bin");
  const certified = verifyCertifiedQemuRuntime(path.join(sourceQemuBin, "qemu-system-xtensa.exe"), "vendorizado de origem");
  verifyCertifiedExtraQemu(sourceQemuBin, certified.manifest, "vendorizado de origem");
  const runtimeFiles = stageWindowsQemuDependencyClosure(sourceQemuBin, stagedQemuBin);
  const runtimeFileKeys = new Set(runtimeFiles.map((name) => name.toLowerCase()));
  // Remove debris only after computing the recursive import closure.
  for (const entry of fs.readdirSync(stagedQemuBin, { withFileTypes: true })) {
    if (!entry.isFile()) continue;
    if (runtimeFileKeys.has(entry.name.toLowerCase()) || entry.name.startsWith("BUILD-PROVENANCE")) continue;
    fs.rmSync(path.join(stagedQemuBin, entry.name), { force: true });
  }

  for (const runtimeFile of runtimeFiles) {
    ensureFile(path.join(stagedQemuBin, runtimeFile), `arquivo do runtime QEMU certificado (${runtimeFile})`);
  }
  const stagedQemu = path.join(stagedQemuBin, "qemu-system-xtensa.exe");
  verifyCertifiedQemuRuntime(stagedQemu, "incluido no VSIX");
  verifyCertifiedExtraQemu(stagedQemuBin, certified.manifest, "incluido no VSIX");
  verifyWindowsQemuWithCleanPath(stagedQemuBin);
  verifyEmulatedChips(stagedQemu, process.env);
  writeFile(
    path.join(stagedQemuBin, "LASECSIMUL-QEMU-RUNTIME.json"),
    `${JSON.stringify({
      sha256: certified.expected,
      extra_sha256: certified.manifest.extra_executables_sha256 || {},
      production_topology: certified.manifest.production_topology,
      certified_release_session_limit: certified.manifest.certified_release_session_limit,
      runtime_files: runtimeFiles.map((name) => ({ name, sha256: sha256(path.join(stagedQemuBin, name)) })),
    }, null, 2)}\n`
  );
}

/** O QEMU do Linux nao e' versionado: `scripts/build-qemu-linux.sh` o compila antes, da mesma fonte do
 * QEMU do Windows, e deixa em `bin/` o executavel e, em `bin/lib/`, as bibliotecas que ele acha por
 * `$ORIGIN`. Aqui so' saem os arquivos do Windows e fica provado que ele abre sem nada do ambiente. */
function stageLinuxQemu(stagedQemuBin) {
  const executable = path.join(stagedQemuBin, "qemu-system-xtensa");
  const executables = ["qemu-system-xtensa", ...extraQemuExecutables().map((name) => name.replace(/\.exe$/, ""))];
  for (const name of executables) ensureFile(path.join(stagedQemuBin, name), `${name} do Linux (rode 'bash scripts/build-qemu-linux.sh' antes de empacotar)`);
  for (const entry of fs.readdirSync(stagedQemuBin, { withFileTypes: true })) {
    if (!entry.isFile() || executables.includes(entry.name) || entry.name === "BUILD-PROVENANCE-LINUX.txt") continue;
    fs.rmSync(path.join(stagedQemuBin, entry.name), { force: true });
  }
  for (const name of executables) fs.chmodSync(path.join(stagedQemuBin, name), 0o755);
  verifyEmulatedChips(executable, {});
  const libraries = fs.readdirSync(path.join(stagedQemuBin, "lib")).map((name) => `lib/${name}`);
  writeFile(
    path.join(stagedQemuBin, "LASECSIMUL-QEMU-RUNTIME.json"),
    `${JSON.stringify({
      sha256: sha256(executable).toUpperCase(),
      runtime_files: [...executables, ...libraries].map((name) => ({ name, sha256: sha256(path.join(stagedQemuBin, name)) })),
    }, null, 2)}\n`
  );
  console.log(`[package-release] QEMU Linux: ${libraries.length} bibliotecas ao lado`);
}

function stageBundledAssets() {
  const excluded = new Set(["build_cmake", "node_modules"]);
  copyDirFiltered(path.join(repoRoot, "devices"), path.join(bundledRoot, "devices"), excluded);
  copyDirFiltered(path.join(repoRoot, "mcu-adapters"), path.join(bundledRoot, "mcu-adapters"), excluded);
  copyDirFiltered(path.join(repoRoot, "subcircuits"), path.join(bundledRoot, "subcircuits"), excluded);
  copyDirFiltered(path.join(repoRoot, "Externos"), path.join(bundledRoot, "Externos"), excluded);
  // Runtime UI loads Simulink-compatible block schemas from this directory.
  // Without staging it, sl.* blocks render as unknown on clean installations.
  const blockLibrarySource = path.join(repoRoot, "project", "schema", "block-library");
  if (!fs.existsSync(blockLibrarySource) || !fs.readdirSync(blockLibrarySource).some((name) => name.endsWith(".json"))) {
    throw new Error(`Block library is missing or empty: ${blockLibrarySource}`);
  }
  const stagedBlockLibrary = path.join(bundledRoot, "project", "schema", "block-library");
  copyDirFiltered(blockLibrarySource, stagedBlockLibrary, excluded);
  if (!fs.readdirSync(stagedBlockLibrary).some((name) => name.endsWith(".json"))) {
    throw new Error(`Block library was not staged: ${stagedBlockLibrary}`);
  }
  // Arte final dos componentes gráficos HMI, referenciado pelo catálogo relativo a project/schema.
  copyDirFiltered(path.join(repoRoot, "Icones"), path.join(bundledRoot, "Icones"), excluded);
  prebuildPhotoRasters([path.join(bundledRoot, "subcircuits"), path.join(bundledRoot, "Icones")]);
  // Porta serial virtual (Serial Port / Modem HART): o driver com0com assinado vai no VSIX para o
  // LasecSimul criar a porta (ex.: COM3) sem o usuário instalar o com0com à parte.
  if (process.platform === "win32") {
    const com0comDir = stageCom0comPayload(path.join(bundledRoot, "com0com"));
    ensureFile(path.join(com0comDir, "x64", "setupc.exe"), "setupc do com0com");
  }

  const stagedQemuBin = path.join(bundledRoot, "devices", "qemu-esp32", "bin");
  if (process.platform === "win32") stageWindowsQemu(stagedQemuBin);
  else {
    stageLinuxQemu(stagedQemuBin);
    // Instalador da rede do LasecSimul no Linux (no Windows ela vai no setup.exe).
    copyFileTo(
      path.join(repoRoot, "packaging", "linux-network", "lab-network.sh"),
      path.join(bundledRoot, "network", "lab-network.sh")
    );
  }

  for (const chip of emulatedChips()) {
    validateWindowsAdapterDependencies(path.join(repoRoot, ...chip.adapter.split("/"), "build", "win-x64", "adapter.dll"));
  }
  const coreExecutable = resolveCoreExecutable();
  verifyFpgaRuntimePair(repoRoot, coreExecutable, resolveBundledFpgaVpiModule().modulePath);
  const coreRelative = path.relative(path.join(repoRoot, "core", "build"), coreExecutable);
  const stagedCore = path.join(bundledRoot, "core", "build", coreRelative);
  copyFileTo(coreExecutable, stagedCore);
  copyFileTo(fpgaReceiptPath(coreExecutable), fpgaReceiptPath(stagedCore));

  // CLP IEC 61131-3: STruCpp, runtime, driver e (Windows) g++ mínimo; verificado com o Core
  // empacotado compilando um programa de teste (PATH limpo no Windows).
  stagePlcToolchain({
    destRoot: path.join(bundledRoot, "plc"),
    coreExecutable: path.join(bundledRoot, "core", "build", coreRelative),
  });

  const stagedVpi = stageBundledFpgaVpiModule();
  verifyFpgaRuntimePair(repoRoot, stagedCore, stagedVpi);
  stageBundledGhdlRuntime();
}

/** Módulo VPI do GHDL (`npm run build:fpga-vpi`). Suporte FPGA/VHDL faz parte do produto, logo a
 * ausência do artefato nativo é erro de empacotamento, não uma degradação opcional silenciosa. */
function resolveBundledFpgaVpiModule() {
  const sourceDir = path.join(repoRoot, "fpga", "ghdl-vpi", "build");
  if (!fs.existsSync(sourceDir)) {
    throw new Error(
      "fpga/ghdl-vpi/build/ não encontrado; rode 'npm run build:fpga-vpi' antes de empacotar"
    );
  }
  const platformDir = process.platform === "win32" ? "win-x64" : process.platform === "darwin" ? "macos-universal" : "linux-x64";
  const moduleName = process.platform === "win32" ? "lasecsimul_vpi.dll" : process.platform === "darwin" ? "liblasecsimul_vpi.dylib" : "liblasecsimul_vpi.so";
  const modulePath = path.join(sourceDir, platformDir, moduleName);
  if (!fs.existsSync(modulePath)) {
    throw new Error(`módulo VPI obrigatório ausente para ${platformDir}: ${modulePath}`);
  }
  return { sourceDir, platformDir, modulePath, moduleName };
}

function stageBundledFpgaVpiModule() {
  const { sourceDir, platformDir, moduleName } = resolveBundledFpgaVpiModule();
  const destination = path.join(bundledRoot, "fpga", "ghdl-vpi", "build", platformDir);
  copyDirFiltered(path.join(sourceDir, platformDir), destination, new Set());
  return path.join(destination, moduleName);
}

/** Empacota o runtime GHDL usado no próprio gate da release. Assim como o QEMU, a ferramenta de
 * simulação faz parte do produto instalado: o usuário final não precisa conhecer PATH, winget ou
 * localizar executáveis. O layout oficial é relocável (`bin/ghdl` encontra `lib/ghdl` pelo prefixo
 * derivado do próprio executável), portanto preservamos exatamente `bin/` + `lib/`. */
function stageBundledGhdlRuntime() {
  const executableName = process.platform === "win32" ? "ghdl.exe" : "ghdl";
  const pathEntries = String(process.env.PATH || "").split(path.delimiter).filter(Boolean);
  const configured = String(process.env.LASECSIMUL_GHDL_BINARY || "").trim();
  const executableCandidates = [configured, ...pathEntries.map((entry) => path.join(entry, executableName))].filter(Boolean);
  const executable = executableCandidates.find((candidate) => fs.existsSync(candidate) && fs.statSync(candidate).isFile());
  if (!executable) {
    throw new Error("runtime GHDL obrigatório não encontrado no PATH da release");
  }

  const runtimeRoot = path.dirname(path.dirname(fs.realpathSync(executable)));
  const binDir = path.join(runtimeRoot, "bin");
  const libDir = path.join(runtimeRoot, "lib");
  ensureDir(binDir, "diretório bin/ do runtime GHDL");
  ensureDir(path.join(libDir, "ghdl"), "bibliotecas padrão do runtime GHDL");

  const destination = path.join(bundledRoot, "fpga", "ghdl");
  copyDirFiltered(binDir, path.join(destination, "bin"), new Set());
  const destinationLib = path.join(destination, "lib");
  copyDirFiltered(path.join(libDir, "ghdl"), path.join(destinationLib, "ghdl"), new Set());
  // Não copie `lib/` inteiro: numa instalação de distro o prefixo pode ser `/usr`, e isso arrastaria
  // bibliotecas alheias ao produto. O mcode precisa apenas das shared libraries da própria família;
  // `libghdl.a` é SDK estático (dezenas de MB), não runtime.
  const runtimeLibraryPrefixes = ["libghdl", "libghw", "libgnat", "libgcc", "libwinpthread", "zlib"];
  for (const entry of fs.readdirSync(libDir, { withFileTypes: true })) {
    if (!entry.isFile() || entry.name === "libghdl.a") continue;
    if (!runtimeLibraryPrefixes.some((prefix) => entry.name.startsWith(prefix))) continue;
    copyFileTo(path.join(libDir, entry.name), path.join(destinationLib, entry.name));
  }
  ensureFile(path.join(destination, "bin", executableName), "GHDL integrado");
  writeFile(
    path.join(destination, "GHDL-NOTICE.txt"),
    "GHDL is distributed under the GNU General Public License.\n" +
      "Version/source/license: https://github.com/ghdl/ghdl\n" +
      "This unmodified runtime is bundled so LasecSimul FPGA simulation works without system setup.\n"
  );
}

/** Extrai só `{typeId ou chipId, arquivo}` de cada dispositivo declarado num `library.json` --
 * versão MÍNIMA de `registeredSources.ts::expandLibraryJsonToSources` pra uso FORA do host da
 * Extension (este script roda em Node puro; o módulo real importa `currentLanguage.ts`, que exige
 * `vscode`, indisponível aqui). Não resolve ícone/folderPath/label -- só o suficiente pra checar
 * unicidade de ID, que é tudo que este gate precisa. */
function readDeviceIdsFromLibrary(absoluteLibraryPath) {
  const library = JSON.parse(fs.readFileSync(absoluteLibraryPath, "utf8"));
  const libraryDir = path.dirname(absoluteLibraryPath);
  const owners = [];
  const collect = (entries, idKey) => {
    for (const entry of entries || []) {
      if (!entry || typeof entry.manifest !== "string" || !entry.manifest.trim()) continue;
      const manifestPath = path.resolve(libraryDir, entry.manifest);
      if (!fs.existsSync(manifestPath)) continue;
      const manifest = JSON.parse(fs.readFileSync(manifestPath, "utf8"));
      const typeId = typeof manifest[idKey] === "string" ? manifest[idKey] : entry[idKey];
      if (typeId) owners.push({ typeId, sourceFile: manifestPath });
    }
  };
  collect(library.devices, "typeId");
  collect(library.mcus, "chipId");
  collect(library.subcircuits, "typeId");
  return owners;
}

/** Unicidade global de device ID (ver `.spec/archive/legacy-v2/lasecsimul-native-devices.spec` seção 14, `lasecsimul.spec`
 * seção 13.1.1 regra 16) -- gate de EMPACOTAMENTO: nenhum pacote deve sair com o mesmo typeId/chipId
 * declarado por dois arquivos canonicos diferentes (`items[]` estatico, `deviceLibraries[]` expandido,
 * `registeredSources[]` avulso). A checagem em si (`checkDeviceIdUniqueness`) é a MESMA função pura
 * que a Extension usa em runtime (`out/catalog/deviceUniqueness.js`, sem dependência de `vscode`) --
 * só a extração dos `owners` é uma versão mínima local (ver `readDeviceIdsFromLibrary`). Aborta o
 * empacotamento (não só avisa) quando encontra conflito -- "deve interromper... o empacotamento". */
function validateDeviceIdUniqueness() {
  const { checkDeviceIdUniqueness, formatDeviceIdConflict } = require(
    path.join(stagingExtensionDir, "out", "catalog", "deviceUniqueness.js")
  );

  const catalogPath = path.join(bundledRoot, "project", "schema", "component-catalog.json");
  const catalog = JSON.parse(fs.readFileSync(catalogPath, "utf8"));
  const owners = catalog.items.map((item) => ({ typeId: item.typeId, sourceFile: catalogPath }));

  for (const relativeLibraryPath of catalog.deviceLibraries || []) {
    const absoluteLibraryPath = path.join(stagingExtensionDir, relativeLibraryPath);
    if (!fs.existsSync(absoluteLibraryPath)) continue;
    owners.push(...readDeviceIdsFromLibrary(absoluteLibraryPath));
  }
  for (const source of catalog.registeredSources || []) {
    const absoluteFilePath = path.join(stagingExtensionDir, source.filePath);
    if (!fs.existsSync(absoluteFilePath)) continue;
    const manifest = JSON.parse(fs.readFileSync(absoluteFilePath, "utf8"));
    const typeId = source.kind === "mcu-adapter" ? manifest.chipId : manifest.typeId;
    if (typeId) owners.push({ typeId, sourceFile: absoluteFilePath });
  }

  const conflicts = checkDeviceIdUniqueness(owners);
  if (conflicts.length === 0) return;
  console.error(`[package-release] ${conflicts.length} conflito(s) de device ID -- empacotamento abortado:\n`);
  for (const conflict of conflicts) console.error(`${formatDeviceIdConflict(conflict)}\n`);
  process.exit(1);
}

function rewriteStagedPackageJson() {
  const stagedPackageJsonPath = path.join(stagingExtensionDir, "package.json");
  const pkg = JSON.parse(fs.readFileSync(stagedPackageJsonPath, "utf8"));
  if (pkg.contributes && Array.isArray(pkg.contributes["lasecsimul.deviceLibraries"])) {
    pkg.contributes["lasecsimul.deviceLibraries"] = [
      { libraryManifest: "./bundled/devices/library.json" },
      { libraryManifest: "./bundled/mcu-adapters/library.json" },
      { libraryManifest: "./bundled/subcircuits/library.json" },
    ];
  }
  pkg.license = "GPL-3.0-or-later";
  // `files` is an allowlist for vsce: without node_modules it drops every runtime dependency, and
  // v0.0.118-v0.0.122 shipped without @resvg/resvg-js and yazl -- the activation failed and the
  // component palette stayed empty. The staged node_modules holds only production packages
  // (`npm ci --omit=dev` in packageVsix); verifyVsixDependencies checks the final VSIX.
  pkg.files = ["out/**/*", "out-webview/**/*", "media/**/*", "bundled/**/*", "node_modules/**/*", "README.md", "LICENSE.txt", "LICENSE-RUNTIME-EXCEPTION.txt", "src/ui/webview/styles.css", "src/ui/palette/styles.css"];
  pkg.main = `./out/${EXTENSION_BUNDLE_NAME}`;
  writeFile(stagedPackageJsonPath, `${JSON.stringify(pkg, null, 2)}\n`);
}

/** O código do host vira um arquivo só. Solto, a ativação abria 223 arquivos, e o antivírus examina
 * cada um: num notebook de 2 núcleos eram ~2 s antes de a paleta sequer começar (docs/71). Os módulos
 * de `out/` continuam no pacote: o worker do Ident e os testes do VSIX carregam alguns diretamente.
 * Sem minificar, para o rastro de erro que o usuário manda continuar legível. */
const EXTENSION_BUNDLE_NAME = "extension.bundle.js";

function bundleExtensionHost() {
  const esbuild = require(require.resolve("esbuild", { paths: [extensionDir] }));
  const dependencies = Object.keys(JSON.parse(fs.readFileSync(path.join(stagingExtensionDir, "package.json"), "utf8")).dependencies || {});
  esbuild.buildSync({
    entryPoints: [path.join(stagingExtensionDir, "out", "extension.js")],
    outfile: path.join(stagingExtensionDir, "out", EXTENSION_BUNDLE_NAME),
    bundle: true,
    platform: "node",
    format: "cjs",
    target: "node18",
    // Dependências de execução seguem em node_modules (o resvg é um binário nativo).
    external: ["vscode", ...dependencies],
    logLevel: "warning",
  });
}

/** Carrega o arquivo único como o VS Code faria, com um `vscode` de mentira: um módulo que ficou de
 * fora derrubaria a ativação e deixaria a paleta vazia (foi o que houve nas v0.0.118-v0.0.122). */
function verifyExtensionBundle() {
  const bundlePath = path.join(stagingExtensionDir, "out", EXTENSION_BUNDLE_NAME);
  const script = `
    const Module = require("module");
    const load = Module._load;
    const stub = () => new Proxy(function () {}, {
      get: (_target, key) => (key === Symbol.toPrimitive ? () => "" : key === "then" ? undefined : stub()),
      apply: () => stub(),
      construct: () => stub(),
    });
    Module._load = function (request, ...rest) { return request === "vscode" ? stub() : load.call(this, request, ...rest); };
    const extension = require(${JSON.stringify(bundlePath)});
    if (typeof extension.activate !== "function" || typeof extension.deactivate !== "function") throw new Error("activate/deactivate ausentes");
    const own = Object.keys(require.cache).filter((file) => !file.includes("node_modules"));
    if (own.length !== 1) throw new Error("o pacote ainda carrega arquivos soltos: " + own.join(", "));
    process.exit(0);
  `;
  // Sem `run`: ele passa pelo shell no Windows, que estraga as aspas do script.
  const result = spawnSync(process.execPath, ["-e", script], { cwd: stagingExtensionDir, stdio: "inherit" });
  if (result.status !== 0) {
    console.error(`[package-release] ${EXTENSION_BUNDLE_NAME} não carrega -- a extensão não ativaria`);
    process.exit(1);
  }
  console.log(`[package-release] código do host em um arquivo: out/${EXTENSION_BUNDLE_NAME} (${Math.round(fs.statSync(bundlePath).size / 1024)} KB)`);
}

function packageVsix(vsixPath) {
  // VSCE validates runtime dependencies with `npm list --production` in the staged extension.
  // The staging tree is assembled from selected files and has no node_modules yet, so install
  // production dependencies from the copied lockfile before packaging.
  run("npm", ["ci", "--omit=dev"], stagingExtensionDir);
  verifyExtensionBundle();
  run(
    process.platform === "win32" ? "npx.cmd" : "npx",
    ["--yes", "@vscode/vsce", "package", "--allow-missing-repository", "--target", target.vsceTarget, "--out", vsixPath],
    stagingExtensionDir
  );
}

/** Names of the entries of a zip (the VSIX), read from its central directory. */
function listZipEntries(zipPath) {
  const fd = fs.openSync(zipPath, "r");
  try {
    const size = fs.fstatSync(fd).size;
    const tailSize = Math.min(size, 65557);
    const tail = Buffer.alloc(tailSize);
    fs.readSync(fd, tail, 0, tailSize, size - tailSize);
    const eocd = tail.lastIndexOf(Buffer.from([0x50, 0x4b, 0x05, 0x06]));
    if (eocd < 0) throw new Error(`${zipPath} não é um zip válido (sem fim de diretório central)`);
    const entryCount = tail.readUInt16LE(eocd + 10);
    const directorySize = tail.readUInt32LE(eocd + 12);
    const directoryOffset = tail.readUInt32LE(eocd + 16);
    if (entryCount === 0xffff || directoryOffset === 0xffffffff) throw new Error(`${zipPath} usa ZIP64, não suportado aqui`);
    const directory = Buffer.alloc(directorySize);
    fs.readSync(fd, directory, 0, directorySize, directoryOffset);
    const names = [];
    for (let offset = 0; names.length < entryCount; ) {
      if (directory.readUInt32LE(offset) !== 0x02014b50) throw new Error(`${zipPath}: diretório central corrompido`);
      const nameLength = directory.readUInt16LE(offset + 28);
      const extraLength = directory.readUInt16LE(offset + 30);
      const commentLength = directory.readUInt16LE(offset + 32);
      names.push(directory.toString("utf8", offset + 46, offset + 46 + nameLength));
      offset += 46 + nameLength + extraLength + commentLength;
    }
    return names;
  } finally {
    fs.closeSync(fd);
  }
}

/** Packages installed in the staged node_modules (`name` or `@scope/name`). */
function stagedNodePackages() {
  const root = path.join(stagingExtensionDir, "node_modules");
  if (!fs.existsSync(root)) return [];
  const packages = [];
  for (const entry of fs.readdirSync(root, { withFileTypes: true })) {
    if (!entry.isDirectory() || entry.name.startsWith(".")) continue;
    if (entry.name.startsWith("@")) {
      for (const scoped of fs.readdirSync(path.join(root, entry.name), { withFileTypes: true })) {
        if (scoped.isDirectory()) packages.push(`${entry.name}/${scoped.name}`);
      }
    } else {
      packages.push(entry.name);
    }
  }
  return packages.filter((name) => fs.existsSync(path.join(root, name, "package.json")));
}

/** Release gate: every runtime dependency (and every package npm installed for them, e.g. the
 * native @resvg binary of this platform) must be inside the final VSIX. */
function verifyVsixDependencies(vsixPath) {
  const stagedPackageJson = JSON.parse(fs.readFileSync(path.join(stagingExtensionDir, "package.json"), "utf8"));
  const installed = stagedNodePackages();
  const missingInstall = Object.keys(stagedPackageJson.dependencies || {}).filter((name) => !installed.includes(name));
  const entries = new Set(listZipEntries(vsixPath));
  const missingInVsix = installed.filter((name) => !entries.has(`extension/node_modules/${name}/package.json`));
  if (missingInstall.length > 0 || missingInVsix.length > 0) {
    console.error("[package-release] VSIX sem dependências de execução -- a extensão não ativaria:");
    if (missingInstall.length > 0) console.error(`  não instaladas no staging: ${missingInstall.join(", ")}`);
    if (missingInVsix.length > 0) console.error(`  fora do VSIX: ${missingInVsix.join(", ")}`);
    process.exit(1);
  }
  console.log(`[package-release] dependências de execução no VSIX: ${installed.join(", ")}`);
}

function createWindowsNativeInstaller(vsixPath) {
  const bootstrapperTemplateDir = path.join(repoRoot, "packaging", "windows-bootstrapper");
  ensureDir(bootstrapperTemplateDir, "template do bootstrapper Windows");

  // MSBuild mantém nós reutilizáveis após `dotnet publish` e, no Windows, esses nós podem segurar o
  // diretório do projeto anterior como CWD. Um caminho único elimina a disputa sem matar processos
  // globais do SDK que também podem pertencer ao VS Code do usuário.
  const bootstrapperStageDir = path.join(stagingRoot, `windows-bootstrapper-${process.pid}-${Date.now()}`);
  fs.mkdirSync(bootstrapperStageDir, { recursive: true });
  copyDirFiltered(bootstrapperTemplateDir, bootstrapperStageDir);
  copyFileTo(vsixPath, path.join(bootstrapperStageDir, "payload.vsix"));
  stageTapWindowsPayload(bootstrapperStageDir);

  const gatewayPublishDir = path.join(bootstrapperStageDir, "gateway-publish");
  run(
    "dotnet",
    [
      "publish",
      path.join(repoRoot, "packaging", "windows-network-gateway", "LasecSimul.NetworkGateway.csproj"),
      "-c", "Release", "-r", "win-x64", "--self-contained", "true",
      "-p:PublishSingleFile=true", "-p:PublishTrimmed=false", "-o", gatewayPublishDir,
    ],
    repoRoot
  );
  copyFileTo(
    path.join(gatewayPublishDir, "LasecSimul.NetworkGateway.exe"),
    path.join(bootstrapperStageDir, "network-gateway.exe")
  );
  // O gateway que vai no setup.exe: switch, DHCP e a traducao para a internet, contra servidores deste computador.
  run(`"${path.join(gatewayPublishDir, "LasecSimul.NetworkGateway.exe")}"`, ["--self-test"], repoRoot);

  const publishDir = path.join(bootstrapperStageDir, "publish");
  run(
    "dotnet",
    [
      "publish",
      path.join(bootstrapperStageDir, "LasecSimul.Setup.csproj"),
      "-c",
      "Release",
      "-r",
      "win-x64",
      "--self-contained",
      "true",
      "-p:PublishSingleFile=true",
      "-p:PublishTrimmed=false",
      `-p:Version=${packageVersion}`,
      "-o",
      publishDir,
    ],
    repoRoot
  );

  const publishedExe = path.join(publishDir, "LasecSimul.Setup.exe");
  ensureFile(publishedExe, "instalador nativo Windows");
  const nativeInstallerPath = path.join(releaseRoot, target.nativeInstallerName);
  copyFileTo(publishedExe, nativeInstallerPath);
  return nativeInstallerPath;
}

function createLinuxInstallScript(vsixFileName) {
  return [
    "#!/usr/bin/env sh",
    "set -eu",
    'SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)',
    `VSIX_PATH="$SCRIPT_DIR/${vsixFileName}"`,
    'if [ ! -f "$VSIX_PATH" ]; then',
    '  echo "VSIX nao encontrado: $VSIX_PATH" >&2',
    "  exit 1",
    "fi",
    'CANDIDATES="${LASECSIMUL_CODE_CLI:-} code code-insiders codium code-oss"',
    'RESOLVED=""',
    "for candidate in $CANDIDATES; do",
    '  [ -n "$candidate" ] || continue',
    '  if command -v "$candidate" >/dev/null 2>&1; then',
    '    RESOLVED="$candidate"',
    "    break",
    "  fi",
    "done",
    'if [ -z "$RESOLVED" ]; then',
    "  echo \"Nao encontrei a CLI do VS Code/VS Codium no PATH. Rode /usr/bin/lasecsimul-install-vscode-extension depois de instalar o comando 'code' ou defina LASECSIMUL_CODE_CLI.\" >&2",
    "  exit 1",
    "fi",
    '"$RESOLVED" --install-extension "$VSIX_PATH" --force',
    'echo "LasecSimul instalado com sucesso via $RESOLVED"',
    "",
  ].join("\n");
}

function createLinuxWrapperScript() {
  return [
    "#!/usr/bin/env sh",
    "set -eu",
    `exec /opt/${packageName}/install-extension.sh "$@"`,
    "",
  ].join("\n");
}

function createLinuxPostinst() {
  return [
    "#!/usr/bin/env sh",
    "set -eu",
    'if [ "${1:-configure}" = "configure" ]; then',
    `  if /opt/${packageName}/install-extension.sh; then`,
    "    :",
    "  else",
    '    echo "LasecSimul: nao foi possivel instalar automaticamente a extensao no VS Code." >&2',
    '    echo "LasecSimul: rode /usr/bin/lasecsimul-install-vscode-extension depois de configurar a CLI do editor." >&2',
    "  fi",
    "fi",
    "exit 0",
    "",
  ].join("\n");
}

function createLinuxControlFile() {
  return [
    `Package: ${packageName}`,
    `Version: ${packageVersion}`,
    "Section: devel",
    "Priority: optional",
    "Architecture: amd64",
    "Maintainer: LasecSimul Team <noreply@lasecsimul.local>",
    // g++ compila o programa do CLP (IEC 61131-3); no Windows ele vai dentro do pacote.
    "Depends: bash, g++",
    // Nomes .local dos ESP32 e a rede do LasecSimul no Linux (bundled/network/lab-network.sh).
    "Recommends: avahi-daemon, libnss-mdns, iproute2, iptables",
    `Description: ${packageDescription}`,
    " Instala o payload empacotado da extensao LasecSimul para VS Code, incluindo",
    " o Core nativo e as bibliotecas ABI/QEMU/subcircuitos embutidas no VSIX.",
    "",
  ].join("\n");
}

function createLinuxNativeInstaller(vsixPath) {
  const debStageDir = path.join(stagingRoot, "deb");
  resetDir(debStageDir);

  const debianDir = path.join(debStageDir, "DEBIAN");
  const optDir = path.join(debStageDir, "opt", packageName);
  const binDir = path.join(debStageDir, "usr", "bin");
  fs.mkdirSync(debianDir, { recursive: true });
  fs.mkdirSync(optDir, { recursive: true });
  fs.mkdirSync(binDir, { recursive: true });

  const vsixFileName = path.basename(vsixPath);
  copyFileTo(vsixPath, path.join(optDir, vsixFileName));
  writeFile(path.join(optDir, "install-extension.sh"), createLinuxInstallScript(vsixFileName), 0o755);
  writeFile(path.join(binDir, "lasecsimul-install-vscode-extension"), createLinuxWrapperScript(), 0o755);
  writeFile(path.join(debianDir, "control"), createLinuxControlFile());
  writeFile(path.join(debianDir, "postinst"), createLinuxPostinst(), 0o755);

  const nativeInstallerPath = path.join(releaseRoot, target.nativeInstallerName);
  run("dpkg-deb", ["--build", "--root-owner-group", debStageDir, nativeInstallerPath], repoRoot);
  ensureFile(nativeInstallerPath, "pacote .deb");
  return nativeInstallerPath;
}

function createNativeInstaller(vsixPath) {
  if (process.platform === "win32") return createWindowsNativeInstaller(vsixPath);
  return createLinuxNativeInstaller(vsixPath);
}

resetDir(releaseRoot);
resetDir(stagingRoot);
stageExtensionFiles();
stageBundledCatalog();
stageBundledAssets();
validateDeviceIdUniqueness();
bundleExtensionHost();
rewriteStagedPackageJson();

const vsixFileName = `${extensionPackage.name}-${packageVersion}-${target.vsceTarget}.vsix`;
const vsixPath = path.join(releaseRoot, vsixFileName);
packageVsix(vsixPath);
verifyVsixDependencies(vsixPath);

const nativeInstallerPath = createNativeInstaller(vsixPath);

const checksumLines = [
  `${sha256(vsixPath)}  ${path.basename(vsixPath)}`,
  `${sha256(nativeInstallerPath)}  ${path.basename(nativeInstallerPath)}`,
];
writeFile(path.join(releaseRoot, "SHA256SUMS.txt"), `${checksumLines.join("\n")}\n`);

console.log(`[package-release] artefatos gerados em ${releaseRoot}`);
