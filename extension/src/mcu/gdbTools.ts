import * as fs from "fs";
import * as os from "os";
import * as path from "path";

/** Onde estão o GDB de cada chip e os símbolos do firmware. Sem `vscode`: testável fora do editor. */

/** Cada chip tem o seu GDB: os registradores não são os mesmos. `imageId`: bytes 12-13 de uma imagem da Espressif
 * (esp_image_header_t); o ARM não tem. `alternatives`: outro GDB que também serve, procurado só no PATH depois do
 * próprio (o gdb-multiarch das distribuições Linux). */
export interface GdbChip { imageId?: number; name: string; gdb: string; toolchain: string; alternatives?: readonly string[] }

const ESP32: GdbChip = { imageId: 0, name: "ESP32", gdb: "xtensa-esp32-elf-gdb", toolchain: "xtensa-esp32" };
const ESP_CHIPS: readonly GdbChip[] = [
  ESP32,
  { imageId: 2, name: "ESP32-S2", gdb: "xtensa-esp32s2-elf-gdb", toolchain: "xtensa-esp32s2" },
  { imageId: 9, name: "ESP32-S3", gdb: "xtensa-esp32s3-elf-gdb", toolchain: "xtensa-esp32s3" },
  ...([[5, "ESP32-C3"], [12, "ESP32-C2"], [13, "ESP32-C6"], [16, "ESP32-H2"], [18, "ESP32-P4"]] as const)
    .map(([imageId, name]) => ({ imageId, name, gdb: "riscv32-esp-elf-gdb", toolchain: "riscv32-esp" })),
];
/** STM32 e qualquer outro Cortex-M: um GDB só para todos. */
export const ARM_CORTEX_M: GdbChip = { name: "ARM (STM32)", gdb: "arm-none-eabi-gdb", toolchain: "arm-none-eabi", alternatives: ["gdb-multiarch"] };
const ALL_CHIPS: readonly GdbChip[] = [...ESP_CHIPS, ARM_CORTEX_M];

/** O nome de um GDB que é de um chip conhecido (o padrão de algum chip, sem pasta nem .exe). */
export function isKnownGdbName(command: string): boolean {
  const name = path.basename(command.trim()).replace(/\.exe$/i, "");
  return ALL_CHIPS.some((chip) => chip.gdb === name);
}

const EM_ARM = 40;

/** e_machine do cabeçalho de um ELF (deslocamento 18, na ordem de bytes que EI_DATA diz), ou undefined se não for ELF. */
export function elfMachine(file: string): number | undefined {
  let handle: number | undefined;
  try {
    handle = fs.openSync(file, "r");
    const header = Buffer.alloc(20);
    if (fs.readSync(handle, header, 0, header.length, 0) < header.length || header.readUInt32BE(0) !== 0x7f454c46) return undefined;
    return header[5] === 2 ? header.readUInt16BE(18) : header.readUInt16LE(18);
  } catch {
    return undefined;
  } finally {
    if (handle !== undefined) fs.closeSync(handle);
  }
}

/** e_entry de um ELF de 32 bits (a primeira instrução, o Reset_Handler de um Cortex-M), ou undefined. */
export function elfEntryAddress(elf: Buffer): number | undefined {
  if (elf.length < 28 || elf.readUInt32BE(0) !== 0x7f454c46 || elf[4] !== 1) return undefined;
  return elf[5] === 2 ? elf.readUInt32BE(24) : elf.readUInt32LE(24);
}

/** Um programa que começa em código com linha no fonte: a resposta do GDB a `info line *<endereço>`. */
export function hasSourceLine(infoLine: string): boolean {
  return /^Line \d+ of "/m.test(infoLine);
}

/** O chip de um firmware: o ELF dos símbolos diz a arquitetura; num Xtensa ou RISC-V da Espressif, qual chip sai do
 * cabeçalho da imagem de flash. */
export function gdbChipOf(firmwarePath: string, symbolFile?: string): GdbChip {
  if (elfMachine(symbolFile ?? firmwarePath) === EM_ARM || elfMachine(firmwarePath) === EM_ARM) return ARM_CORTEX_M;
  return espChipOfFirmware(firmwarePath);
}

/** De que chip é a imagem de flash: o bootloader dele começa no endereço de onde a ROM o lê. Sem cabeçalho que se
 * reconheça, o ESP32. */
export function espChipOfFirmware(firmwarePath: string): GdbChip {
  let file: number | undefined;
  try {
    file = fs.openSync(firmwarePath, "r");
    for (const offset of [0x1000, 0, 0x2000]) {
      const header = Buffer.alloc(24);
      if (fs.readSync(file, header, 0, header.length, offset) < header.length || header[0] !== 0xe9) continue;
      const chip = ESP_CHIPS.find((candidate) => candidate.imageId === header.readUInt16LE(12));
      if (chip) return chip;
    }
  } catch { /* sem o arquivo quem avisa é a partida da simulação */ } finally {
    if (file !== undefined) fs.closeSync(file);
  }
  return ESP32;
}

export interface GdbSearchEnvironment {
  env: NodeJS.ProcessEnv;
  home: string;
  platform: NodeJS.Platform;
}

function currentEnvironment(): GdbSearchEnvironment {
  return { env: process.env, home: os.homedir(), platform: process.platform };
}

function isFile(file: string): boolean {
  try { return fs.statSync(file).isFile(); } catch { return false; }
}

/** Subpastas de `directory`, a versão mais nova primeiro. */
function versions(directory: string): string[] {
  try {
    return fs.readdirSync(directory, { withFileTypes: true })
      .filter((entry) => entry.isDirectory())
      .map((entry) => path.join(directory, entry.name))
      .sort((a, b) => b.localeCompare(a, undefined, { numeric: true }));
  } catch { return []; }
}

function executableNames(command: string, platform: NodeJS.Platform): string[] {
  return platform === "win32" && !/\.exe$/i.test(command) ? [`${command}.exe`, command] : [command];
}

function onPath(command: string, where: GdbSearchEnvironment): string | undefined {
  const searchPath = where.env.PATH ?? where.env.Path ?? "";
  for (const directory of searchPath.split(where.platform === "win32" ? ";" : ":").filter(Boolean)) {
    for (const name of executableNames(command, where.platform)) {
      const candidate = path.join(directory, name);
      if (isFile(candidate)) return candidate;
    }
  }
  return undefined;
}

/** Subpastas de `directory` cujo nome passa em `accept`, a versão mais nova primeiro. */
function subdirectories(directory: string, accept: (name: string) => boolean): string[] {
  return versions(directory).filter((entry) => accept(path.basename(entry)));
}

function arduinoDirectory({ env, home, platform }: GdbSearchEnvironment): string {
  return platform === "win32" ? path.join(env.LOCALAPPDATA || path.join(home, "AppData", "Local"), "Arduino15")
    : platform === "darwin" ? path.join(home, "Library", "Arduino15") : path.join(home, ".arduino15");
}

/** Os lugares em que PlatformIO, ESP-IDF e Arduino IDE instalam o GDB de um chip da Espressif. */
function espToolchainDirectories(toolchain: string, where: GdbSearchEnvironment): string[] {
  const { env, home } = where;
  const platformio = path.join(env.PLATFORMIO_CORE_DIR || path.join(home, ".platformio"), "packages");
  const espressif = path.join(env.IDF_TOOLS_PATH || path.join(home, ".espressif"), "tools");
  const arduinoTools = path.join(arduinoDirectory(where), "packages", "esp32", "tools");
  // As versões novas trazem todos os Xtensa num pacote só (xtensa-esp-elf-gdb); as antigas, um por chip.
  const family = toolchain.startsWith("riscv32") ? "riscv32-esp" : "xtensa-esp";
  return [
    path.join(platformio, `tool-${family}-elf-gdb`, "bin"),
    path.join(platformio, `toolchain-${family}-elf`, "bin"),
    path.join(platformio, `toolchain-${toolchain}`, "bin"),
    ...[...new Set([family, toolchain])].flatMap((name) => [`${name}-elf-gdb`, `${name}-elf`, `${name}-elf-gcc`]).flatMap((tool) => [
      ...versions(path.join(espressif, tool)).map((version) => path.join(version, tool, "bin")),
      ...versions(path.join(arduinoTools, tool)).map((version) => path.join(version, "bin")),
    ]),
  ];
}

/** Os lugares em que PlatformIO (plataforma ststm32), STM32CubeIDE, STM32CubeCLT, o Arm GNU Toolchain, o xPack e a
 * Arduino IDE (núcleo STM32) instalam o arm-none-eabi-gdb. */
function armToolchainDirectories(where: GdbSearchEnvironment): string[] {
  const { env, home, platform } = where;
  const platformio = path.join(env.PLATFORMIO_CORE_DIR || path.join(home, ".platformio"), "packages");
  const armGcc = (name: string) => /arm-?none-?eabi|gccarmnoneeabi|gdb-arm/i.test(name);
  const programFiles = [env.ProgramFiles, env["ProgramFiles(x86)"], env.ProgramW6432].filter((dir): dir is string => !!dir);
  // Arm GNU Toolchain (desde 2022) e o antigo GNU Arm Embedded: <Program Files>\<produto>\<versão>\bin
  const armInstallers = platform === "win32"
    ? [...new Set(programFiles)].flatMap((dir) => subdirectories(dir, (name) => /^(Arm GNU Toolchain|GNU Arm Embedded|GNU Tools ARM Embedded)/i.test(name)))
      .flatMap((product) => [...versions(product).map((version) => path.join(version, "bin")), path.join(product, "bin")])
    : [];
  // STM32CubeIDE e STM32CubeCLT: C:\ST no Windows, /opt/st no Linux, o pacote do app no macOS
  const st = platform === "win32" ? [path.join(env.SystemDrive ? `${env.SystemDrive}${path.sep}` : "C:\\", "ST")]
    : platform === "darwin" ? ["/Applications"] : ["/opt/st"];
  const stTools = st.flatMap((dir) => subdirectories(dir, (name) => /^stm32cube(ide|clt)/i.test(name))).flatMap((install) => {
    const plugins = [path.join(install, "STM32CubeIDE", "plugins"), path.join(install, "plugins"), path.join(install, "Contents", "Eclipse", "plugins")];
    return [
      path.join(install, "GNU-tools-for-STM32", "bin"),
      ...plugins.flatMap((dir) => subdirectories(dir, (name) => name.includes("externaltools.gnu-tools-for-stm32")))
        .map((plugin) => path.join(plugin, "tools", "bin")),
    ];
  });
  const xpacks = platform === "win32" ? path.join(env.APPDATA || path.join(home, "AppData", "Roaming"), "xPacks")
    : platform === "darwin" ? path.join(home, "Library", "xPacks") : path.join(home, ".local", "xPacks");
  const arduinoPackages = path.join(arduinoDirectory(where), "packages");
  return [
    ...subdirectories(platformio, armGcc).map((dir) => path.join(dir, "bin")),
    ...armInstallers,
    ...stTools,
    ...versions(path.join(xpacks, "@xpack-dev-tools", "arm-none-eabi-gcc")).map((version) => path.join(version, ".content", "bin")),
    ...subdirectories(arduinoPackages, () => true).flatMap((vendor) => subdirectories(path.join(vendor, "tools"), armGcc))
      .flatMap((tool) => versions(tool)).map((version) => path.join(version, "bin")),
  ];
}

function toolchainDirectories(chip: GdbChip, where: GdbSearchEnvironment): string[] {
  return chip === ARM_CORTEX_M ? armToolchainDirectories(where) : espToolchainDirectories(chip.toolchain, where);
}

/** `configured`: `lasecsimul.debug.gdbPath` (caminho ou nome de comando; vazio = procurar). Se for o GDB de outro
 * chip, vale o do chip pedido, de preferência o da mesma pasta. */
export function findGdb(configured: string, chip: GdbChip = ESP32, where: GdbSearchEnvironment = currentEnvironment()): string | undefined {
  const wanted = configured.trim();
  const isPath = path.isAbsolute(wanted) || /[\\/]/.test(wanted);
  const command = path.basename(wanted).replace(/\.exe$/i, "");
  const otherChip = command !== chip.gdb && ALL_CHIPS.some((candidate) => candidate.gdb === command);
  if (wanted && !otherChip) {
    if (isPath) return executableNames(wanted, where.platform).find(isFile);
    const found = onPath(wanted, where);
    if (found || command !== chip.gdb) return found; // o nome padrão do chip: procura nos outros lugares
  }
  if (isPath) {
    const sibling = executableNames(path.join(path.dirname(wanted), chip.gdb), where.platform).find(isFile);
    if (sibling) return sibling;
  }
  const found = onPath(chip.gdb, where);
  if (found) return found;
  for (const directory of toolchainDirectories(chip, where)) {
    for (const name of executableNames(chip.gdb, where.platform)) {
      const candidate = path.join(directory, name);
      if (isFile(candidate)) return candidate;
    }
  }
  for (const alternative of chip.alternatives ?? []) {
    const other = onPath(alternative, where);
    if (other) return other;
  }
  return undefined;
}

/** Os ELF que podem ser os símbolos de `firmwarePath`, o mais provável primeiro. Um só = é ele. */
export function findSymbolFiles(firmwarePath: string): string[] {
  if (path.extname(firmwarePath).toLowerCase() === ".elf") return [firmwarePath];
  const directory = path.dirname(firmwarePath);
  let names: string[];
  try { names = fs.readdirSync(directory).filter((name) => name.toLowerCase().endsWith(".elf")); } catch { return []; }
  // sketch.ino.merged.bin -> sketch.ino.elf (Arduino); merged.bin -> firmware.elf (PlatformIO)
  const base = path.basename(firmwarePath).replace(/\.(bin|hex)$/i, "").replace(/[._-]?merged$/i, "");
  const likely = [`${base}.elf`, "firmware.elf"].map((name) => name.toLowerCase());
  const exact = names.filter((name) => likely.includes(name.toLowerCase()));
  return (exact.length > 0 ? exact : names).map((name) => path.join(directory, name));
}

/** Onde parar primeiro: `setup()` num sketch Arduino, `app_main()` no ESP-IDF, `main()` num ARM (HAL, CMSIS, sem
 * biblioteca). No ESP32 `main` não é a entrada do programa do usuário. */
export function entryFunction(elf: Buffer, chip: GdbChip = ESP32): "setup" | "app_main" | "main" | undefined {
  if (elf.includes("\0_Z5setupv\0")) return "setup";
  if (chip === ARM_CORTEX_M) return elf.includes("\0main\0") ? "main" : undefined;
  return elf.includes("\0app_main\0") ? "app_main" : undefined;
}
