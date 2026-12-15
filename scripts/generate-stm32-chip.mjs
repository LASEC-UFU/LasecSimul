// Gera o manifesto (mcu.lsdevice) de um STM32 a partir de mcu-adapters/<adaptador>/board.json: os lados do encapsulamento,
// as portas seriais e o emulador. As tabelas do adaptador (funcoes alternativas, bases) ficam no chip.hpp da mesma pasta.
//
// Uso: node scripts/generate-stm32-chip.mjs <adaptador> [--check]
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { chipIcon, chipPackage, nativeEntry, writeGenerated } from "./lib/mcu-manifest.mjs";

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const [adapter, flag] = process.argv.slice(2);
const adapterDir = path.join(repo, "mcu-adapters", adapter ?? "");
if (!adapter || !fs.existsSync(path.join(adapterDir, "board.json"))) {
  console.error("uso: node scripts/generate-stm32-chip.mjs <pasta em mcu-adapters com board.json> [--check]");
  process.exit(2);
}
const spec = JSON.parse(fs.readFileSync(path.join(adapterDir, "board.json"), "utf8"));

// PA0 = linha 0, PB0 = 16, PC13 = 45: a mesma conta do adaptador (Stm32Chip.hpp).
const line = (id) => (id.charCodeAt(1) - 65) * 16 + Number(id.slice(2));
const pinMap = {};
for (const id of [spec.chip.left, spec.chip.bottom, spec.chip.right, spec.chip.top].flat()) {
  if (pinMap[id]) throw new Error(`${id} aparece duas vezes no encapsulamento`);
  pinMap[id] = id === "NRST" ? { moduleKind: "Reset", moduleIndex: 0 } : { moduleKind: "GPIO", moduleIndex: 0, bit: line(id) };
}

const manifest = {
  schemaVersion: 1,
  chipId: spec.chipId,
  name: spec.name,
  abiVersion: { major: 3, minor: 9 },
  nativeEntry,
  qemuBinary: "qemu-system-arm",
  runtimeDirectory: "devices/qemu-esp32/bin", // uma pasta para todos os emuladores: as DLLs sao as mesmas
  machine: spec.machine,
  debug: { gdbTarget: "arm-none-eabi" },
  network: { modes: ["disabled"], defaultMode: "disabled" },
  firmware: {
    expectedFormats: [".elf", ".bin", ".hex"],
    flashSizeKB: spec.flashSizeKB,
    pathPolicy: "Fornecido pelo usuario/projeto em runtime; o manifesto nao deve conter path local hardcoded.",
  },
  serialPorts: spec.serialPorts.map((label, usartIndex) => ({ label, usartIndex })),
  pinMap,
  package: chipPackage(spec.name, spec.chip, (id) => ({ id, label: id })),
  folderPath: ["Microcontroladores", "STMicroelectronics"],
  icon: chipIcon(spec.iconLabel),
  help: { description: `${spec.name} (${spec.package}, ${spec.core}) emulado via QEMU. ${spec.help}` },
};

process.exit(writeGenerated(repo, [[path.join(adapterDir, "mcu.lsdevice"), manifest]], flag === "--check") ? 1 : 0);
