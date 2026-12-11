import * as path from "path";
import { assert, createTestRunner } from "../ipc/testSupport/MockCoreServer";
import { argvDisablesHardwareAcceleration, argvJsonPath, isWarpRenderer, withHardwareAccelerationDisabled, withHardwareAccelerationSetting } from "./renderEnvironment";

/** Lê como o VS Code lê o `argv.json`: JSON com comentários (sem vírgula sobrando). */
function parseJsonc(text: string): Record<string, unknown> {
  const withoutComments = text.replace(/("(?:[^"\\]|\\.)*")|\/\/[^\n]*|\/\*[\s\S]*?\*\//g, (match, str: string | undefined) => str ?? "");
  return JSON.parse(withoutComments) as Record<string, unknown>;
}

const VSCODE_DEFAULT = `// This configuration file allows you to pass permanent command line arguments to VS Code.
// Only a subset of arguments is currently supported to reduce the likelihood of breaking
// the installation.
//
// PLEASE DO NOT CHANGE WITHOUT UNDERSTANDING THE IMPACT
//
// NOTE: Changing this file requires a restart of VS Code.
{
\t// Use software rendering instead of hardware accelerated rendering.
\t// This can help in cases where you see rendering issues in VS Code.
\t// "disable-hardware-acceleration": true,

\t// Allows to disable crash reporting.
\t// Should restart the app if the value is changed.
\t"enable-crash-reporter": true,

\t// Unique id used for correlating crash reports sent from this instance.
\t// Do not edit this value.
\t"crash-reporter-id": "0f1e2d3c-aaaa-bbbb-cccc-1234567890ab"
}
`;

(async () => {
  const { test, finish } = createTestRunner("renderEnvironment");

  await test("reconhece o WARP pelo renderizador WebGL", () => {
    assert(isWarpRenderer("ANGLE (Microsoft, Microsoft Basic Render Driver (0x0000008C) Direct3D11 vs_5_0 ps_5_0, D3D11)"), "WARP");
    assert(!isWarpRenderer("ANGLE (Intel, Intel(R) UHD Graphics 620 Direct3D11 vs_5_0 ps_5_0, D3D11)"), "placa real");
    assert(!isWarpRenderer("ANGLE (Google, Vulkan 1.3.0 (SwiftShader Device (Subzero)), SwiftShader driver)"), "já em software");
    assert(!isWarpRenderer(undefined), "sem WebGL");
  });

  await test("argv.json padrão do VS Code: a linha comentada não conta, a nova entra sem estragar o resto", () => {
    assert(!argvDisablesHardwareAcceleration(VSCODE_DEFAULT), "comentário não é configuração");
    const edited = withHardwareAccelerationDisabled(VSCODE_DEFAULT);
    assert(argvDisablesHardwareAcceleration(edited), "agora pede software");
    const parsed = parseJsonc(edited);
    assert(parsed["disable-hardware-acceleration"] === true, "valor gravado");
    assert(parsed["enable-crash-reporter"] === true && parsed["crash-reporter-id"] === "0f1e2d3c-aaaa-bbbb-cccc-1234567890ab", "resto intacto");
    assert(edited.includes("// NOTE: Changing this file requires a restart of VS Code."), "comentários preservados");
    assert(withHardwareAccelerationDisabled(edited) === edited, "aplicar de novo não muda nada");
  });

  await test("valor false existente vira true; objeto vazio e arquivo ausente continuam JSON válido", () => {
    const withFalse = `{\r\n\t"disable-hardware-acceleration": false,\r\n\t"locale": "pt-br"\r\n}\r\n`;
    const fixed = withHardwareAccelerationDisabled(withFalse);
    assert(parseJsonc(fixed)["disable-hardware-acceleration"] === true && parseJsonc(fixed).locale === "pt-br", "false -> true");
    const empty = withHardwareAccelerationDisabled("{\n}\n");
    assert(parseJsonc(empty)["disable-hardware-acceleration"] === true, "objeto vazio sem vírgula sobrando");
    assert(parseJsonc(withHardwareAccelerationDisabled(undefined))["disable-hardware-acceleration"] === true, "arquivo ausente");
    const urlInString = `{ "proxy": "http://x//y", "z": 1 }`;
    assert(parseJsonc(withHardwareAccelerationDisabled(urlInString)).proxy === "http://x//y", "// dentro de string não é comentário");
  });

  await test("ligar de novo: true vira false; sem a chave (padrão) não há o que gravar", () => {
    const disabled = withHardwareAccelerationDisabled(VSCODE_DEFAULT);
    const enabled = withHardwareAccelerationSetting(disabled, false);
    assert(enabled !== undefined && !argvDisablesHardwareAcceleration(enabled), "volta a ligar");
    const parsed = parseJsonc(enabled!);
    assert(parsed["disable-hardware-acceleration"] === false && parsed["enable-crash-reporter"] === true, "valor false, resto intacto");
    assert(argvDisablesHardwareAcceleration(withHardwareAccelerationSetting(enabled, true)!), "e desliga de novo");
    assert(withHardwareAccelerationSetting(VSCODE_DEFAULT, false) === undefined, "só comentário: nada a gravar");
    assert(withHardwareAccelerationSetting(undefined, false) === undefined, "sem arquivo: nada a gravar");
  });

  await test("caminho do argv.json por instalação", () => {
    const home = path.join("C:", "Users", "aluno");
    assert(argvJsonPath("Visual Studio Code", {}, home) === path.join(home, ".vscode", "argv.json"), "estável");
    assert(argvJsonPath("Visual Studio Code - Insiders", {}, home) === path.join(home, ".vscode-insiders", "argv.json"), "insiders");
    assert(argvJsonPath("VSCodium", {}, home) === path.join(home, ".vscode-oss", "argv.json"), "codium");
    assert(argvJsonPath("Visual Studio Code", { VSCODE_PORTABLE: path.join("D:", "vscode", "data") }, home) === path.join("D:", "vscode", "data", "argv.json"), "portátil");
  });

  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})().catch((error) => { console.error(error); process.exitCode = 1; });
