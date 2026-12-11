/**
 * Oferta de desligar a aceleração de hardware quando a Webview desenha com o WARP (docs/70, item 1.4;
 * ver `renderEnvironment.ts`).
 */
import * as fs from "fs";
import * as path from "path";
import * as vscode from "vscode";
import { argvDisablesHardwareAcceleration, argvJsonPath, isWarpRenderer, withHardwareAccelerationDisabled } from "./renderEnvironment";

const OFFER_KEY = "lasecsimul.renderAdvice.warpOffered";

/** Mensagem `renderEnvironment` da Webview: oferece a troca uma vez por máquina/perfil. */
export async function adviseOnRenderEnvironment(context: vscode.ExtensionContext, renderer: string | undefined): Promise<void> {
  if (process.platform !== "win32" || !isWarpRenderer(renderer)) return;
  // Só para quem usa a extensão instalada: num host de desenvolvimento (F5, bancadas E2E) a pergunta
  // só atrapalha.
  if (context.extensionMode !== vscode.ExtensionMode.Production) return;
  if (context.globalState.get<boolean>(OFFER_KEY)) return;
  const argvPath = argvJsonPath(vscode.env.appName);
  let current: string | undefined;
  try {
    current = fs.readFileSync(argvPath, "utf8");
  } catch {
    current = undefined;
  }
  // Já desligada e ainda assim WARP: o VS Code não foi reiniciado. Nada a oferecer.
  if (current !== undefined && argvDisablesHardwareAcceleration(current)) return;
  await context.globalState.update(OFFER_KEY, true);
  const apply = "Desligar aceleração";
  const choice = await vscode.window.showInformationMessage(
    "LasecSimul: este VS Code desenha com a placa de vídeo por software do Windows (WARP, comum em acesso remoto). " +
    "O zoom do esquemático fica mais leve com a aceleração de hardware desligada. Desligar? (vale depois de reiniciar o VS Code)",
    apply, "Agora não");
  if (choice !== apply) return;
  try {
    fs.mkdirSync(path.dirname(argvPath), { recursive: true });
    fs.writeFileSync(argvPath, withHardwareAccelerationDisabled(current), "utf8");
  } catch (error) {
    void vscode.window.showWarningMessage(`LasecSimul: não foi possível gravar ${argvPath}: ${error instanceof Error ? error.message : String(error)}`);
    return;
  }
  // Recarregar a janela não basta: o `argv.json` só é lido quando o VS Code inteiro abre.
  void vscode.window.showInformationMessage(`LasecSimul: gravado em ${argvPath}. Feche todas as janelas do VS Code e abra de novo para valer.`);
}
