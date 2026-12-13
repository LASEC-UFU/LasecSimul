import * as fs from "fs";
import * as os from "os";
import * as path from "path";

/** Onde estão o GDB de cada chip ESP e os símbolos do firmware. Sem `vscode`: testável fora do editor. */

/** Cada chip tem o seu GDB: os registradores não são os mesmos. `imageId`: bytes 12-13 de uma imagem da Espressif
 * (esp_image_header_t). */
export interface EspChip { imageId: number; name: string; gdb: string; toolchain: string }

const ESP32: EspChip = { imageId: 0, name: "ESP32", gdb: "xtensa-esp32-elf-gdb", toolchain: "xtensa-esp32" };
const ESP_CHIPS: readonly EspChip[] = [
  ESP32,
  { imageId: 2, name: "ESP32-S2", gdb: "xtensa-esp32s2-elf-gdb", toolchain: "xtensa-esp32s2" },
  { imageId: 9, name: "ESP32-S3", gdb: "xtensa-esp32s3-elf-gdb", toolchain: "xtensa-esp32s3" },
  ...([[5, "ESP32-C3"], [12, "ESP32-C2"], [13, "ESP32-C6"], [16, "ESP32-H2"], [18, "ESP32-P4"]] as const)
    .map(([imageId, name]) => ({ imageId, name, gdb: "riscv32-esp-elf-gdb", toolchain: "riscv32-esp" })),
];

/** De que chip é a imagem de flash: o bootloader dele começa no endereço de onde a ROM o lê. Sem cabeçalho que se
 * reconheça, o ESP32. */
export function espChipOfFirmware(firmwarePath: string): EspChip {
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

/** Os lugares em que PlatformIO, ESP-IDF e Arduino IDE instalam o GDB do chip. */
function toolchainDirectories({ toolchain }: EspChip, where: GdbSearchEnvironment): string[] {
  const { env, home, platform } = where;
  const platformio = path.join(env.PLATFORMIO_CORE_DIR || path.join(home, ".platformio"), "packages");
  const espressif = path.join(env.IDF_TOOLS_PATH || path.join(home, ".espressif"), "tools");
  const arduino = platform === "win32" ? path.join(env.LOCALAPPDATA || path.join(home, "AppData", "Local"), "Arduino15")
    : platform === "darwin" ? path.join(home, "Library", "Arduino15") : path.join(home, ".arduino15");
  const arduinoTools = path.join(arduino, "packages", "esp32", "tools");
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

/** `configured`: `lasecsimul.debug.gdbPath` (caminho ou nome de comando; vazio = procurar). Se for o GDB de outro
 * chip, vale o do chip pedido, de preferência o da mesma pasta. */
export function findGdb(configured: string, chip: EspChip = ESP32, where: GdbSearchEnvironment = currentEnvironment()): string | undefined {
  const wanted = configured.trim();
  const isPath = path.isAbsolute(wanted) || /[\\/]/.test(wanted);
  const command = path.basename(wanted).replace(/\.exe$/i, "");
  const otherChip = command !== chip.gdb && ESP_CHIPS.some((candidate) => candidate.gdb === command);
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

/** Onde parar primeiro: `setup()` num sketch Arduino, `app_main()` no ESP-IDF. */
export function entryFunction(elf: Buffer): "setup" | "app_main" | undefined {
  if (elf.includes("\0_Z5setupv\0")) return "setup";
  return elf.includes("\0app_main\0") ? "app_main" : undefined;
}
