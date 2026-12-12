import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { assert, createTestRunner } from "../ipc/testSupport/MockCoreServer";
import { entryFunction, findGdb, findSymbolFiles, GdbSearchEnvironment } from "./gdbTools";

(async () => {
  const { test, finish } = createTestRunner("GDB e símbolos do firmware");
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-gdb-"));
  const exe = process.platform === "win32" ? ".exe" : "";
  const gdbName = `xtensa-esp32-elf-gdb${exe}`;
  const create = (...parts: string[]): string => {
    const file = path.join(root, ...parts);
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, "");
    return file;
  };
  const where = (home: string, env: NodeJS.ProcessEnv = {}): GdbSearchEnvironment =>
    ({ home: path.join(root, home), env, platform: process.platform });
  const equal = (actual: unknown, expected: unknown): void =>
    assert(JSON.stringify(actual) === JSON.stringify(expected), `${JSON.stringify(actual)} em vez de ${JSON.stringify(expected)}`);

  try {
    await test("caminho configurado vale sozinho; inexistente não cai em outro GDB", () => {
      const configured = create("meu gdb", gdbName);
      create("casa1", ".platformio", "packages", "toolchain-xtensa-esp32", "bin", gdbName);
      equal(findGdb(configured, where("casa1")), configured);
      if (exe) equal(findGdb(configured.slice(0, -exe.length), where("casa1")), configured);
      equal(findGdb(path.join(root, "nao-existe", gdbName), where("casa1")), undefined);
    });

    await test("vazio (ou o nome padrão antigo): PATH, depois PlatformIO", () => {
      const platformio = path.join(root, "casa1", ".platformio", "packages", "toolchain-xtensa-esp32", "bin", gdbName);
      equal(findGdb("", where("casa1")), platformio);
      equal(findGdb("xtensa-esp32-elf-gdb", where("casa1")), platformio);
      const inPath = create("no-path", gdbName);
      equal(findGdb("", where("casa1", { PATH: [path.join(root, "vazio"), path.dirname(inPath)].join(path.delimiter) })), inPath);
      const moved = create("pio", "packages", "tool-xtensa-esp-elf-gdb", "bin", gdbName);
      equal(findGdb("", where("casa1", { PLATFORMIO_CORE_DIR: path.join(root, "pio") })), moved);
    });

    await test("ESP-IDF e Arduino IDE: a versão mais nova", () => {
      create("casa2", ".espressif", "tools", "xtensa-esp-elf-gdb", "12.1_20221002", "xtensa-esp-elf-gdb", "bin", gdbName);
      const newest = create("casa2", ".espressif", "tools", "xtensa-esp-elf-gdb", "14.2_20240403", "xtensa-esp-elf-gdb", "bin", gdbName);
      equal(findGdb("", where("casa2")), newest);
      const arduinoHome = process.platform === "win32" ? path.join("casa3", "AppData", "Local", "Arduino15")
        : process.platform === "darwin" ? path.join("casa3", "Library", "Arduino15") : path.join("casa3", ".arduino15");
      const arduino = create(arduinoHome, "packages", "esp32", "tools", "xtensa-esp-elf-gdb", "14.2_20240403", "bin", gdbName);
      equal(findGdb("", where("casa3")), arduino);
      equal(findGdb("", where("sem-nada")), undefined);
    });

    await test("símbolos ao lado do firmware: PlatformIO, Arduino IDE e nome próprio", () => {
      const pio = create("build", "merged.bin"), pioElf = create("build", "firmware.elf");
      create("build", "bootloader.elf");
      equal(findSymbolFiles(pio), [pioElf]);
      const ino = create("arduino", "Blink.ino.merged.bin"), inoElf = create("arduino", "Blink.ino.elf");
      create("arduino", "Outro.ino.elf");
      equal(findSymbolFiles(ino), [inoElf]);
      const own = create("idf", "flash_image.bin"), ownElf = create("idf", "hello_world.elf");
      equal(findSymbolFiles(own), [ownElf]);
      equal(findSymbolFiles(ownElf), [ownElf]);
      equal(findSymbolFiles(create("sem-elf", "a.bin")), []);
      equal(findSymbolFiles(path.join(root, "pasta-ausente", "a.bin")), []);
    });

    await test("vários .elf sem pista: devolve todos, para o usuário escolher", () => {
      const firmware = create("varios", "imagem.bin");
      create("varios", "a.elf");
      create("varios", "b.elf");
      equal(findSymbolFiles(firmware).length, 2);
    });

    await test("primeira parada: setup() no Arduino, app_main() no ESP-IDF", () => {
      equal(entryFunction(Buffer.from("\0app_main\0_Z5setupv\0loop\0")), "setup");
      equal(entryFunction(Buffer.from("\0app_main\0x\0")), "app_main");
      equal(entryFunction(Buffer.from("\0main\0my_app_main\0")), undefined);
    });
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }

  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})();
