import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { assert, createTestRunner } from "../ipc/testSupport/MockCoreServer";
import { ARM_CORTEX_M, elfEntryAddress, elfMachine, entryFunction, espChipOfFirmware, findGdb as findGdbOf, findSymbolFiles, GdbSearchEnvironment, gdbChipOf, hasSourceLine, isKnownGdbName } from "./gdbTools";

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
  const esp32 = espChipOfFirmware("nenhum.bin");
  const findGdb = (configured: string, where: GdbSearchEnvironment): string | undefined => findGdbOf(configured, esp32, where);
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

    await test("o chip sai do cabeçalho do firmware, e o GDB é o dele", () => {
      const image = (name: string, offset: number, chip: number): string => {
        const bytes = Buffer.alloc(0x9000, 0xff);
        bytes[offset] = 0xe9;
        bytes.writeUInt16LE(chip, offset + 12);
        const file = create("imagens", name);
        fs.writeFileSync(file, bytes);
        return file;
      };
      const s3 = espChipOfFirmware(image("s3.bin", 0, 9));
      equal([s3.name, espChipOfFirmware(image("classico.bin", 0x1000, 0)).name, espChipOfFirmware(image("c3.bin", 0, 5)).gdb],
        ["ESP32-S3", "ESP32", "riscv32-esp-elf-gdb"]);
      equal(espChipOfFirmware(create("imagens", "vazio.bin")).name, "ESP32");
      const s3Gdb = create("casa1", ".platformio", "packages", "toolchain-xtensa-esp32s3", "bin", `xtensa-esp32s3-elf-gdb${exe}`);
      equal(findGdbOf("", s3, where("casa1")), s3Gdb);
      equal(findGdbOf("xtensa-esp32-elf-gdb", s3, where("casa1")), s3Gdb); // o nome padrão antigo do ajuste
      // O ajuste aponta o GDB do outro chip: o da mesma pasta, se houver; senão, a procura.
      const esp32Gdb = create("idf-novo", gdbName);
      equal(findGdbOf(esp32Gdb, s3, where("casa1")), s3Gdb);
      const sibling = create("idf-novo", `xtensa-esp32s3-elf-gdb${exe}`);
      equal(findGdbOf(esp32Gdb, s3, where("casa1")), sibling);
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

    await test("primeira parada no ARM: setup() no núcleo STM32 da Arduino, senão main()", () => {
      equal(entryFunction(Buffer.from("\0main\0_Z5setupv\0"), ARM_CORTEX_M), "setup");
      equal(entryFunction(Buffer.from("\0Reset_Handler\0main\0"), ARM_CORTEX_M), "main");
      equal(entryFunction(Buffer.from("\0my_main\0"), ARM_CORTEX_M), undefined);
    });

    // Cabeçalho de ELF de 32 bits little-endian com o e_machine pedido.
    const elf = (name: string, machine: number): string => {
      const bytes = Buffer.alloc(64);
      bytes.writeUInt32BE(0x7f454c46, 0);
      bytes[4] = 1; // ELFCLASS32
      bytes[5] = 1; // ELFDATA2LSB
      bytes.writeUInt16LE(machine, 18);
      const file = create("elfs", name);
      fs.writeFileSync(file, bytes);
      return file;
    };

    await test("o ELF dos símbolos diz a arquitetura: ARM é o STM32, Xtensa fica com o cabeçalho da imagem", () => {
      const stm32 = elf("stm32.elf", 40), xtensa = elf("esp32.elf", 94);
      equal([elfMachine(stm32), elfMachine(xtensa), elfMachine(create("elfs", "nada.bin"))], [40, 94, undefined]);
      equal(gdbChipOf(stm32).gdb, "arm-none-eabi-gdb");
      equal(gdbChipOf(create("elfs", "firmware.bin"), stm32).gdb, "arm-none-eabi-gdb");
      const s3 = Buffer.alloc(0x100, 0xff);
      s3[0] = 0xe9;
      s3.writeUInt16LE(9, 12);
      const s3Image = create("elfs", "merged.bin");
      fs.writeFileSync(s3Image, s3);
      equal(gdbChipOf(s3Image, xtensa).name, "ESP32-S3");
      equal([isKnownGdbName("arm-none-eabi-gdb"), isKnownGdbName("/x/xtensa-esp32-elf-gdb.exe"), isKnownGdbName("gdb-multiarch")], [true, true, false]);
    });

    await test("onde o chip sai do reset, e se ali há fonte", () => {
      const elf = Buffer.alloc(52);
      elf.writeUInt32BE(0x7f454c46, 0);
      elf[4] = 1; // 32 bits
      elf[5] = 1; // little-endian
      elf.writeUInt32LE(0x080002ad, 24);
      equal(elfEntryAddress(elf), 0x080002ad);
      elf[4] = 2; // 64 bits: nenhum chip daqui
      equal(elfEntryAddress(elf), undefined);
      equal(elfEntryAddress(Buffer.from("não é um ELF, é um texto qualquer")), undefined);
      equal(hasSourceLine('Line 37 of "../src/startup.c" starts at address 0x80002ac <Reset_Handler> and ends at 0x80002b0.\n'), true);
      equal(hasSourceLine("No line number information available for address 0x40000400\n"), false);
      equal(hasSourceLine(""), false);
    });
    await test("arm-none-eabi-gdb: PlatformIO, STM32CubeIDE, Arm GNU Toolchain, xPack e Arduino IDE", () => {
      const armGdb = `arm-none-eabi-gdb${exe}`;
      // Sem SystemDrive o Windows procuraria no C:\ST desta máquina
      const findArm = (configured: string, w: GdbSearchEnvironment): string | undefined =>
        findGdbOf(configured, ARM_CORTEX_M, { ...w, env: { SystemDrive: path.join(root, "sem-drive"), ...w.env } });
      const pio = create("arm1", ".platformio", "packages", "toolchain-gccarmnoneeabi", "bin", armGdb);
      equal(findArm("", where("arm1")), pio);
      const xpack = process.platform === "win32" ? path.join("arm2", "AppData", "Roaming", "xPacks")
        : process.platform === "darwin" ? path.join("arm2", "Library", "xPacks") : path.join("arm2", ".local", "xPacks");
      create(xpack, "@xpack-dev-tools", "arm-none-eabi-gcc", "12.3.1-1.1", ".content", "bin", armGdb);
      const newestXpack = create(xpack, "@xpack-dev-tools", "arm-none-eabi-gcc", "13.2.1-1.1", ".content", "bin", armGdb);
      equal(findArm("", where("arm2")), newestXpack);
      const arduinoHome = process.platform === "win32" ? path.join("arm3", "AppData", "Local", "Arduino15")
        : process.platform === "darwin" ? path.join("arm3", "Library", "Arduino15") : path.join("arm3", ".arduino15");
      const arduino = create(arduinoHome, "packages", "STMicroelectronics", "tools", "xpack-arm-none-eabi-gcc", "13.3.1-2.1", "bin", armGdb);
      equal(findArm("", where("arm3")), arduino);
      if (process.platform === "win32") {
        const programFiles = path.join(root, "pf86");
        const installer = create("pf86", "Arm GNU Toolchain arm-none-eabi", "13.3 rel1", "bin", armGdb);
        equal(findArm("", where("sem-nada", { "ProgramFiles(x86)": programFiles })), installer);
        const cube = create("drive", "ST", "STM32CubeIDE_1.16.0", "STM32CubeIDE", "plugins",
          "com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.12.3.rel1.win32_1.0.200.202406191623", "tools", "bin", armGdb);
        equal(findArm("", where("sem-nada", { SystemDrive: path.join(root, "drive") })), cube);
      }
      equal(findArm("", where("sem-nada")), undefined);
      // gdb-multiarch no PATH (Linux): serve quando o próprio não existe em lugar nenhum
      const multiarch = create("multi", `gdb-multiarch${exe}`);
      equal(findArm("", where("sem-nada", { PATH: path.dirname(multiarch) })), multiarch);
      equal(findArm("", where("arm1", { PATH: path.dirname(multiarch) })), pio);
      // O ajuste com o GDB do ARM não atrapalha o ESP32, e vice-versa
      equal(findGdbOf(pio, esp32, where("casa1")), path.join(root, "casa1", ".platformio", "packages", "toolchain-xtensa-esp32", "bin", gdbName));
      equal(findArm(path.join(root, "casa1", ".platformio", "packages", "toolchain-xtensa-esp32", "bin", gdbName), where("arm1")), pio);
    });
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }

  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})();
