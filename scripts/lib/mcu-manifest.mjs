// O que o manifesto de qualquer MCU (mcu-adapters/*/mcu.lsdevice) tem em comum: o simbolo do encapsulamento, o icone da
// paleta, os arquivos do plugin e a gravacao dos gerados. Quem usa: generate-esp-board.mjs e generate-stm32-chip.mjs.
import fs from "node:fs";
import path from "node:path";

export const PITCH = 8;
export const round = (v) => Math.round(v * 1000) / 1000;

export const nativeEntry = {
  "win32-x64": "build/win-x64/adapter.dll",
  "linux-x64": "build/linux-x64/adapter.so",
  "darwin-universal": "build/macos-universal/adapter.dylib",
};

/** Um quadrado com os pinos nos quatro lados. `describe(p)` da' o id e o rotulo de um item das listas `sides`. */
export function chipPackage(name, sides, describe) {
  const { left, bottom, right, top } = sides;
  const size = (Math.max(left.length, bottom.length, right.length, top.length) + 2) * PITCH;
  const place = (count, i) => round((size - (count - 1) * PITCH) / 2 + i * PITCH);
  const pin = (p, x, y, angle) => {
    const { id, label } = describe(p);
    return { id, x, y, angle, length: PITCH, label, leadOrigin: "terminal", aliases: [label] };
  };
  const text = (value, y, fontSize) => ({ kind: "text", x: size / 2, y, value, fontSize, color: "#fafac8" });
  return {
    width: size, height: size, border: false, background: { kind: "none" },
    shapes: [
      { kind: "rect", x: 0, y: 0, w: size, h: size, rx: 1, ry: 1, stroke: "#111111", fill: "#323246", strokeWidth: 1.5 },
      { kind: "rect", x: size / 2 - 14, y: size / 2 - 9, w: 28, h: 18, stroke: "#94a3b8", fill: "none", strokeWidth: 0.5 },
      text(name, size / 2 - 1, 5), text("QEMU", size / 2 + 5, 3),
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

export function chipIcon(label) {
  return [
    '<svg viewBox="0 0 20 20" xmlns="http://www.w3.org/2000/svg">',
    '<rect x="3" y="3" width="14" height="14" rx="1" fill="#323246" stroke="#aaa" stroke-width="1"/>',
    ...[5.5, 8.5, 11.5, 14.5].flatMap((v) => [`M0 ${v}h3`, `M17 ${v}h3`, `M${v} 0v3`, `M${v} 17v3`])
      .map((d) => `<path d="${d}" stroke="#bbb" stroke-width="1.1"/>`),
    `<text x="10" y="12" font-size="5" text-anchor="middle" fill="#fafac8">${label}</text></svg>`,
  ].join("");
}

/** Grava [arquivo, conteudo] que mudaram; com `check`, so' diz quais mudariam. Devolve true se algum estiver velho. */
export function writeGenerated(repo, outputs, check) {
  let stale = false;
  for (const [file, content] of outputs) {
    const text = JSON.stringify(content, null, 2) + "\n";
    const same = fs.existsSync(file) && fs.readFileSync(file, "utf8").replace(/\r\n/g, "\n") === text;
    if (check) {
      if (!same) { stale = true; console.error(`desatualizado: ${path.relative(repo, file)}`); }
    } else if (!same) {
      fs.writeFileSync(file, text);
      console.log(`gerado: ${path.relative(repo, file)}`);
    }
  }
  return stale;
}
