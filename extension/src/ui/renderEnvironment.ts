/**
 * Ambiente de desenho da Webview (docs/70, item 1.4). Numa sessão RDP sem placa de vídeo -- as
 * bancadas por thin-client --, o Chromium do VS Code desenha com o WARP ("Microsoft Basic Render
 * Driver"), um Direct3D por software que custou 2-3x mais CPU no zoom do que a renderização por
 * software do próprio Chromium. Quando a Webview relata o WARP, o LasecSimul oferece UMA vez gravar
 * `"disable-hardware-acceleration": true` no `argv.json` do VS Code (vale depois de reiniciar). O
 * botão da paleta liga e desliga a mesma opção depois.
 * Aqui ficam as partes puras (testadas em Node); a oferta em si está em `renderEnvironmentAdvice.ts`.
 */
import * as os from "os";
import * as path from "path";

const ARGV_KEY = "disable-hardware-acceleration";

/** O renderizador WebGL relatado é o WARP (Direct3D por software do Windows)? */
export function isWarpRenderer(renderer: string | undefined): boolean {
  return typeof renderer === "string" && /Microsoft Basic Render Driver/i.test(renderer);
}

/** Troca comentários por espaços (mesmo comprimento), respeitando strings -- para achar chaves e
 * chaves de objeto sem confundir com texto comentado. */
function maskJsoncComments(text: string): string {
  let out = "";
  let index = 0;
  while (index < text.length) {
    const char = text[index]!;
    const next = text[index + 1];
    if (char === "\"") {
      let end = index + 1;
      while (end < text.length && text[end] !== "\"") end += text[end] === "\\" ? 2 : 1;
      out += text.slice(index, end + 1);
      index = end + 1;
    } else if (char === "/" && next === "/") {
      let end = index;
      while (end < text.length && text[end] !== "\n") end += 1;
      out += " ".repeat(end - index);
      index = end;
    } else if (char === "/" && next === "*") {
      const close = text.indexOf("*/", index + 2);
      const end = close < 0 ? text.length : close + 2;
      out += text.slice(index, end).replace(/[^\n]/g, " ");
      index = end;
    } else {
      out += char;
      index += 1;
    }
  }
  return out;
}

/** O `argv.json` (JSON com comentários) já pede renderização por software? */
export function argvDisablesHardwareAcceleration(text: string): boolean {
  return /"disable-hardware-acceleration"\s*:\s*true\b/.test(maskJsoncComments(text));
}

/** Devolve o `argv.json` com `"disable-hardware-acceleration": true`, preservando comentários e o
 * resto do conteúdo. Sem arquivo (ou sem objeto), cria um mínimo. */
export function withHardwareAccelerationDisabled(text: string | undefined): string {
  return withHardwareAccelerationSetting(text, true) ?? "";
}

/**
 * `disable = true`: como `withHardwareAccelerationDisabled`. `disable = false` (ligar de novo): troca
 * um valor existente por `false`; sem a chave, a aceleração já é o padrão e não há o que gravar
 * (`undefined` = deixar o arquivo como está).
 */
export function withHardwareAccelerationSetting(text: string | undefined, disable: boolean): string | undefined {
  const fresh = `// Argumentos permanentes do VS Code. LasecSimul desligou a aceleração de hardware (sessão remota\n// sem placa de vídeo): o desenho por software do Chromium custa menos CPU que o WARP.\n{\n\t"${ARGV_KEY}": true\n}\n`;
  const value = disable ? "true" : "false";
  if (text === undefined || text.trim() === "") return disable ? fresh : undefined;
  const masked = maskJsoncComments(text);
  const existing = /"disable-hardware-acceleration"\s*:\s*(true|false|"[^"]*"|-?\d+(?:\.\d+)?|null)/.exec(masked);
  if (existing) {
    const valueStart = existing.index + existing[0].length - existing[1]!.length;
    return `${text.slice(0, valueStart)}${value}${text.slice(valueStart + existing[1]!.length)}`;
  }
  if (!disable) return undefined;
  const open = masked.indexOf("{");
  if (open < 0) return fresh;
  const close = masked.lastIndexOf("}");
  const hasOtherKeys = close > open && /"/.test(masked.slice(open + 1, close));
  const newline = text.includes("\r\n") ? "\r\n" : "\n";
  const entry = `${newline}\t"${ARGV_KEY}": true${hasOtherKeys ? "," : ""}`;
  return `${text.slice(0, open + 1)}${entry}${text.slice(open + 1)}`;
}

/** `argv.json` desta instalação do VS Code (`.vscode`, `.vscode-insiders`, `.vscode-oss` ou portátil). */
export function argvJsonPath(appName: string, env: NodeJS.ProcessEnv = process.env, home = os.homedir()): string {
  if (env.VSCODE_PORTABLE) return path.join(env.VSCODE_PORTABLE, "argv.json");
  const folder = /insiders/i.test(appName) ? ".vscode-insiders" : /codium|oss/i.test(appName) ? ".vscode-oss" : ".vscode";
  return path.join(home, folder, "argv.json");
}

