// Gera o manifesto (mcu.lsdevice) e a placa (subcircuits/<placa>.lssubcircuit) de um chip da familia ESP32 a partir de
// mcu-adapters/<adaptador>/board.json. Um chip novo precisa do board.json e do chip.hpp (as tabelas do adaptador,
// ver mcu-adapters/espressif-common/src/EspChip.hpp); o resto e' igual para todos.
//
// Uso: node scripts/generate-esp-board.mjs <adaptador> [--check]
//   --check: nao grava; termina com erro se os arquivos estiverem diferentes do que seria gerado.
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const [adapter, flag] = process.argv.slice(2);
const adapterDir = path.join(repo, "mcu-adapters", adapter ?? "");
if (!adapter || !fs.existsSync(path.join(adapterDir, "board.json"))) {
  console.error("uso: node scripts/generate-esp-board.mjs <pasta em mcu-adapters com board.json> [--check]");
  process.exit(2);
}
const spec = JSON.parse(fs.readFileSync(path.join(adapterDir, "board.json"), "utf8"));
const gpioId = (n) => `GPIO${n}`;
const short = (n) => `G${String(n).padStart(2, "0")}`;
const exists = (n) => n >= 0 && n < spec.gpioCount && !spec.missingGpios.includes(n);
const PITCH = 8;
const round = (v) => Math.round(v * 1000) / 1000;

// ---------------------------------------------------------------- o chip
// As portas do monitor serial: as UARTs, e o USB CDC do chip com USB nativo (a USART 3 do adaptador, VirtualSerial).
function serialPorts(spec) {
  const ports = Array.from({ length: spec.uarts }, (_, i) => ({ label: `UART${i}`, usartIndex: i }));
  if (spec.usbSerial) ports.push({ label: "USB (CDC)", usartIndex: 3 });
  return ports;
}

function chipPackage() {
  const { left, bottom, right, top } = spec.chip;
  const listed = [left, bottom, right, top].flat().filter((p) => typeof p === "number");
  for (let n = 0; n < spec.gpioCount; n++)
    if (exists(n) !== listed.includes(n)) throw new Error(`GPIO${n}: o simbolo do chip e a lista de GPIOs nao combinam`);
  const size = (Math.max(left.length, bottom.length, right.length, top.length) + 2) * PITCH;
  const place = (count, i) => round((size - (count - 1) * PITCH) / 2 + i * PITCH);
  const pin = (p, x, y, angle) => {
    const label = typeof p === "number" ? short(p) : p;
    return { id: typeof p === "number" ? gpioId(p) : p, x, y, angle, length: PITCH, label, leadOrigin: "terminal", aliases: [label] };
  };
  const text = (value, y, fontSize) => ({ kind: "text", x: size / 2, y, value, fontSize, color: "#fafac8" });
  return {
    width: size, height: size, border: false, background: { kind: "none" },
    shapes: [
      { kind: "rect", x: 0, y: 0, w: size, h: size, rx: 1, ry: 1, stroke: "#111111", fill: "#323246", strokeWidth: 1.5 },
      { kind: "rect", x: size / 2 - 14, y: size / 2 - 9, w: 28, h: 18, stroke: "#94a3b8", fill: "none", strokeWidth: 0.5 },
      text(spec.name, size / 2 - 1, 5), text("QEMU", size / 2 + 5, 3),
    ],
    pinLabelColor: "#fafac8",
    pins: [
      ...left.map((p, i) => pin(p, -PITCH, place(left.length, i), 180)),
      ...bottom.map((p, i) => pin(p, place(bottom.length, i), size + PITCH, 270)),
      ...right.map((p, i) => pin(p, size + PITCH, place(right.length, i), 0)),
      ...top.map((p, i) => pin(p, place(top.length, i), -PITCH, 90)),
    ],
  };
}

function manifest(chip) {
  const pinMap = {};
  for (let n = 0; n < spec.gpioCount; n++) if (exists(n)) pinMap[gpioId(n)] = { moduleKind: "GPIO", moduleIndex: 0, bit: n };
  pinMap.RST = { moduleKind: "Reset", moduleIndex: 0 };
  const icon = [
    '<svg viewBox="0 0 20 20" xmlns="http://www.w3.org/2000/svg">',
    '<rect x="3" y="3" width="14" height="14" rx="1" fill="#323246" stroke="#aaa" stroke-width="1"/>',
    ...[5.5, 8.5, 11.5, 14.5].flatMap((v) => [`M0 ${v}h3`, `M17 ${v}h3`, `M${v} 0v3`, `M${v} 17v3`])
      .map((d) => `<path d="${d}" stroke="#bbb" stroke-width="1.1"/>`),
    `<text x="10" y="12" font-size="5" text-anchor="middle" fill="#fafac8">${spec.name.replace(/^ESP32-?/, "") || "ESP"}</text></svg>`,
  ].join("");
  return {
    schemaVersion: 1,
    chipId: spec.chipId,
    name: spec.name,
    abiVersion: { major: 3, minor: 8 },
    nativeEntry: {
      "win32-x64": "build/win-x64/adapter.dll",
      "linux-x64": "build/linux-x64/adapter.so",
      "darwin-universal": "build/macos-universal/adapter.dylib",
    },
    qemuBinary: spec.qemuBinary || "qemu-system-xtensa",
    runtimeDirectory: "devices/qemu-esp32/bin",
    machine: spec.machine,
    debug: { gdbTarget: spec.gdbTarget },
    network: spec.network || { modes: ["disabled"], defaultMode: "disabled" },
    firmware: {
      expectedFormats: [".bin", ".elf"],
      imageChipId: spec.imageChipId,
      flashSizesMB: spec.flashSizesMB,
      pathPolicy: "Fornecido pelo usuario/projeto em runtime; o manifesto nao deve conter path local hardcoded.",
    },
    serialPorts: serialPorts(spec),
    pinMap,
    package: chip,
    folderPath: ["Microcontroladores", "Espressif"],
    icon,
    help: { description: `${spec.name} emulado via QEMU; o pacote visual vem do manifesto .lsdevice.` },
  };
}

// ---------------------------------------------------------------- a placa
const PIN_LEAD = 4;
const HEADER_PITCH = 8;
const BOARD_TOP = 26;

function boardPins() {
  const used = {};
  const toPin = (entry) => {
    const item = typeof entry === "object" ? entry : typeof entry === "number" ? { gpio: entry, label: String(entry) } : { net: entry, label: entry };
    const net = item.net ?? short(item.gpio);
    const name = typeof entry === "object" ? item.label : net; // TX, RX: o nome na placa
    used[name] = (used[name] ?? 0) + 1;
    // Um pino por furo da placa: os repetidos (GND, 3V3) ganham numero e caem no mesmo no'.
    return { ...item, net, id: used[name] === 1 ? name : `${name}_${used[name]}` };
  };
  return { left: spec.board.left.map(toPin), right: spec.board.right.map(toPin) };
}

function boardSymbol(pins) {
  const rows = Math.max(pins.left.length, pins.right.length);
  const width = 96, height = BOARD_TOP + rows * HEADER_PITCH + 22;
  const rect = (x, y, w, h, fill, stroke = "#111827", rx = 1) => ({ kind: "rect", x, y, w, h, rx, ry: rx, fill, stroke, strokeWidth: 0.6 });
  const label = (x, y, value, fontSize, color = "#f8fafc") => ({ kind: "text", x, y, value, fontSize, color });
  const side = (list, right) => list.map((p, i) => {
    const y = BOARD_TOP + i * HEADER_PITCH;
    return {
      id: p.id, x: right ? width + PIN_LEAD : -PIN_LEAD, y, angle: right ? 0 : 180, length: PIN_LEAD, label: p.label,
      labelFontSize: 6, labelTextAnchor: "middle", labelDominantBaseline: "middle",
      labelX: right ? width - 9 : 9, labelY: y, labelColor: "#fafac8",
    };
  });
  const holes = [pins.left, pins.right].flatMap((list, s) => list.map((_, i) => rect(s ? width - 3 : 1, BOARD_TOP + i * HEADER_PITCH - 1, 2, 2, "#d4af37", "#7c5e10", 1)));
  return {
    width, height, border: false, background: { kind: "none" },
    shapes: [
      rect(0, 0, width, height, "#14532d", "#052e16", 3),
      // antena, modulo, conectores USB e botoes
      rect(22, 1, 52, 9, "#1f2937"), { kind: "line", x1: 26, y1: 5, x2: 70, y2: 5, stroke: "#d1d5db", strokeWidth: 0.8 },
      rect(22, 10, 52, 62, "#9ca3af", "#4b5563"),
      label(width / 2, 38, spec.board.module, 5.2, "#111827"), label(width / 2, 46, "QEMU", 4, "#374151"),
      rect(22, height - 12, 16, 12, "#cbd5e1", "#475569"), label(30, height - 16, "UART", 3.6),
      rect(58, height - 12, 16, 12, "#cbd5e1", "#475569"), label(66, height - 16, "USB", 3.6),
      label(width / 2, 84, spec.name, 5), label(width / 2, 91, "DevKitC-1", 4),
      ...holes,
    ],
    pins: [...side(pins.left, false), ...side(pins.right, true)],
  };
}

function board(chip) {
  const pins = boardPins();
  const symbol = boardSymbol(pins);
  const components = [], nodes = [], conductors = [];
  const add = (id, typeId, x, y, properties = {}, extra = {}) => {
    components.push({ id, typeId, properties, label: id, showValue: false, visual: { x: round(x), y: round(y), rotation: 0 }, ...extra });
    return id;
  };
  const port = (componentId, pinId) => ({ kind: "port", componentId, pinId });
  const node = (nodeId) => ({ kind: "node", nodeId });
  const wire = (from, to) => conductors.push({ id: `wire-${conductors.length + 1}`, from, to, points: [] });
  const junction = (id, x, y) => { nodes.push({ id, position: { x, y } }); return id; };

  const CX = 400, CY = 240; // o chip no meio
  add("mcu1", spec.chipId, CX, CY, {}, { label: spec.name });
  const interfacePins = [];
  // O nome do tunel e' o do pino da placa; um pino do chip que nao sai nela (os da flash) fica sem tunel.
  const boardPin = {};
  for (const p of [...pins.left, ...pins.right]) boardPin[p.net] ??= p.id;
  const tunnel = (pinId, x, y, rotation, flipped, id = `tunnel_${pinId}`) => {
    components.push({ id, typeId: "connectors.tunnel", properties: { name: pinId, pinId, __simulideTunnelRotated: flipped },
      label: "Tunel", showValue: false, visual: { x: round(x), y: round(y), rotation } });
    return id;
  };
  // Um tunel junto de cada pino do chip, alternando a distancia para os nomes nao se cobrirem.
  for (const [i, p] of chip.pins.entries()) {
    const net = boardPin[p.id === "RST" ? "RST" : short(Number(p.id.slice(4)))];
    if (!net) continue;
    const far = i % 2 ? 28 : 0, x = CX + p.x, y = CY + p.y;
    const id = p.angle === 0 ? tunnel(net, x + 31 + far, y + 2, 0, true)
      : p.angle === 180 ? tunnel(net, x - 30 - far, y + 2, 0, false)
      : p.angle === 90 ? tunnel(net, x + 8, y - 14 - far, 270, true)
      : tunnel(net, x - 16, y + 13 + far, 270, false);
    wire(port("mcu1", p.id), port(id, "pin"));
  }
  // Alimentacao, EN e BOOT: os 10 kohm para 3V3 e os dois botoes para GND.
  add("rail_3v3", "sources.rail", 90, 120, { voltage: 3.3 });
  add("rail_5v", "sources.rail", 90, 180, { voltage: 5 });
  add("gnd1", "other.ground", 120, 420);
  add("pullup_en", "passive.resistor", 170, 260, { resistance: 10000 });
  add("pullup_boot", "passive.resistor", 170, 320, { resistance: 10000 });
  add("button_en", "switches.push", 170, 380, { closed: false, doubleThrow: false }, { label: "RST" });
  add("button_boot", "switches.push", 170, 440, { closed: false }, { label: "BOOT" });
  const n3v3 = junction("node-3v3", 150, 128), n5v = junction("node-5v", 150, 188), ngnd = junction("node-gnd", 140, 400);
  const nen = junction("node-en", 250, 300), nboot = junction("node-boot", 250, 360);
  wire(port("rail_3v3", "pin-1"), node(n3v3)); wire(port("rail_5v", "pin-1"), node(n5v)); wire(port("gnd1", "pin"), node(ngnd));
  wire(port("pullup_en", "pin-1"), node(n3v3)); wire(port("pullup_en", "pin-2"), node(nen));
  wire(port("pullup_boot", "pin-1"), node(n3v3)); wire(port("pullup_boot", "pin-2"), node(nboot));
  wire(port("button_en", "pin-1"), node(nen)); wire(port("button_en", "pin-2"), node(ngnd));
  wire(port("button_boot", "pin-1"), node(nboot)); wire(port("button_boot", "pin-2"), node(ngnd));
  const extraTunnel = (pinId, x, y, at, id) => wire(port(tunnel(pinId, x, y, 0, false, id), "pin"), node(at));
  // Os pinos do EN e do BOOT ja' tem tunel junto do chip: estes levam o mesmo nome ate' os botoes.
  const enNet = boardPin.RST, bootNet = boardPin[short(spec.board.bootGpio)];
  extraTunnel(enNet, 300, 302, nen, `tunnel_${enNet}_btn`);
  extraTunnel(bootNet, 300, 362, nboot, `tunnel_${bootNet}_btn`);
  const supply = { "3V3": n3v3, "5V": n5v, GND: ngnd };
  const supplyY = { "3V3": 130, "5V": 190, GND: 402 };
  const count = {};
  for (const p of [...pins.left, ...pins.right]) {
    if (supply[p.net]) {
      const k = (count[p.net] = (count[p.net] ?? 0) + 1) - 1;
      extraTunnel(p.id, 30, supplyY[p.net] + 14 * k, supply[p.net]);
    }
    interfacePins.push({ pinId: p.id, label: p.label, internalTunnel: p.id });
  }
  const h = symbol.height;
  return {
    schemaVersion: 3, typeId: spec.board.typeId, name: spec.board.name, language: "pt-BR",
    translations: { en: { name: spec.board.nameEn } },
    serialPorts: serialPorts(spec),
    components, topology: { revision: 1, nodes, conductors }, interface: interfacePins, symbol,
    exposedComponents: [
      { componentId: "button_en", x: 20, y: h - 46, rotation: 0, flipH: false, flipV: false, scale: 1, layer: 0 },
      { componentId: "button_boot", x: 50, y: h - 46, rotation: 0, flipH: false, flipV: false, scale: 1, layer: 1 },
    ],
    exportedPropertyComponentIds: ["mcu1"],
    icon: {
      width: 28, height: 40, pins: [],
      shapes: [
        { kind: "rect", x: 3, y: 1, w: 22, h: 38, rx: 1.5, ry: 1.5, stroke: "#052e16", fill: "#14532d", strokeWidth: 1 },
        { kind: "rect", x: 8, y: 4, w: 12, h: 15, stroke: "#4b5563", fill: "#9ca3af", strokeWidth: 0.5 },
        { kind: "rect", x: 8, y: 34, w: 4, h: 5, stroke: "#475569", fill: "#cbd5e1", strokeWidth: 0.5 },
        { kind: "rect", x: 16, y: 34, w: 4, h: 5, stroke: "#475569", fill: "#cbd5e1", strokeWidth: 0.5 },
        ...[6, 10, 14, 18, 22, 26, 30].flatMap((y) => [
          { kind: "line", x1: 0, y1: y, x2: 3, y2: y, stroke: "#c8ccd1" }, { kind: "line", x1: 25, y1: y, x2: 28, y2: y, stroke: "#c8ccd1" }]),
      ],
    },
    folderPath: ["Microcontroladores", "Espressif"],
  };
}

const chip = chipPackage();
const outputs = [
  [path.join(adapterDir, "mcu.lsdevice"), manifest(chip)],
  [path.join(repo, "subcircuits", spec.board.file), board(chip)],
];
let stale = false;
for (const [file, content] of outputs) {
  const text = JSON.stringify(content, null, 2) + "\n";
  const same = fs.existsSync(file) && fs.readFileSync(file, "utf8").replace(/\r\n/g, "\n") === text;
  if (flag === "--check") {
    if (!same) { stale = true; console.error(`desatualizado: ${path.relative(repo, file)}`); }
  } else if (!same) {
    fs.writeFileSync(file, text);
    console.log(`gerado: ${path.relative(repo, file)}`);
  }
}
process.exit(stale ? 1 : 0);
