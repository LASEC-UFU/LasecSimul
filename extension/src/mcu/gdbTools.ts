import * as fs from "fs";
import * as os from "os";
import * as path from "path";

/** Onde estão o GDB do ESP32 e os símbolos do firmware. Sem `vscode`: testável fora do editor. */

const GDB_NAME = "xtensa-esp32-elf-gdb";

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

/** Os lugares em que PlatformIO, ESP-IDF e Arduino IDE instalam o GDB do ESP32. */
function toolchainDirectories(where: GdbSearchEnvironment): string[] {
  const { env, home, platform } = where;
  const platformio = path.join(env.PLATFORMIO_CORE_DIR || path.join(home, ".platformio"), "packages");
  const espressif = path.join(env.IDF_TOOLS_PATH || path.join(home, ".espressif"), "tools");
  const arduino = platform === "win32" ? path.join(env.LOCALAPPDATA || path.join(home, "AppData", "Local"), "Arduino15")
    : platform === "darwin" ? path.join(home, "Library", "Arduino15") : path.join(home, ".arduino15");
  const arduinoTools = path.join(arduino, "packages", "esp32", "tools");
  return [
    path.join(platformio, "tool-xtensa-esp-elf-gdb", "bin"),
    path.join(platformio, "toolchain-xtensa-esp-elf", "bin"),
    path.join(platformio, "toolchain-xtensa-esp32", "bin"),
    ...["xtensa-esp-elf-gdb", "xtensa-esp32-elf-gdb", "xtensa-esp-elf", "xtensa-esp32-elf"].flatMap((tool) => [
      ...versions(path.join(espressif, tool)).map((version) => path.join(version, tool, "bin")),
      ...versions(path.join(arduinoTools, tool)).map((version) => path.join(version, "bin")),
    ]),
  ];
}

/** `configured`: `lasecsimul.debug.gdbPath` (caminho ou nome de comando; vazio = procurar). */
export function findGdb(configured: string, where: GdbSearchEnvironment = currentEnvironment()): string | undefined {
  const wanted = configured.trim();
  if (wanted) {
    if (path.isAbsolute(wanted) || /[\\/]/.test(wanted)) {
      return executableNames(wanted, where.platform).find(isFile);
    }
    const found = onPath(wanted, where);
    if (found || wanted !== GDB_NAME) return found; // o nome padrão antigo do ajuste: procura nos outros lugares
  }
  const found = onPath(GDB_NAME, where);
  if (found) return found;
  for (const directory of toolchainDirectories(where)) {
    for (const name of executableNames(GDB_NAME, where.platform)) {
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
