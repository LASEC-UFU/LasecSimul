/**
 * Aceleração de hardware do VS Code (docs/70, itens 1.3 e 1.4; ver `renderEnvironment.ts`):
 *  - a oferta automática, uma vez, quando a Webview desenha com o WARP;
 *  - o liga/desliga manual (menu da paleta e paleta de comandos).
 *
 * A opção é do Chromium e só é lida quando o VS Code inteiro abre: recarregar o esquemático ou a
 * janela não muda nada. Por isso toda troca oferece fechar o VS Code.
 */
import * as fs from "fs";
import * as path from "path";
import * as vscode from "vscode";
import { argvDisablesHardwareAcceleration, argvJsonPath, isWarpRenderer, withHardwareAccelerationSetting } from "./renderEnvironment";

const OFFER_KEY = "lasecsimul.renderAdvice.warpOffered";
const QUIT_NOW = "Fechar o VS Code agora";

/** Como o VS Code abriu nesta sessão (o `argv.json` pode ter mudado depois, sem valer ainda). */
let disabledAtStartup: boolean | undefined;

function readArgv(): { argvPath: string; text: string | undefined } {
  const argvPath = argvJsonPath(vscode.env.appName);
  try {
    return { argvPath, text: fs.readFileSync(argvPath, "utf8") };
  } catch {
    return { argvPath, text: undefined };
  }
}

/** Na ativação: guarda o valor com que o VS Code abriu. */
export function rememberStartupRenderSetting(): void {
  const { text } = readArgv();
  disabledAtStartup = text !== undefined && argvDisablesHardwareAcceleration(text);
}

/** Grava a opção; `false` se não conseguiu (já avisou). */
async function writeSetting(disable: boolean): Promise<boolean> {
  const { argvPath, text } = readArgv();
  const next = withHardwareAccelerationSetting(text, disable);
  if (next === undefined || next === text) return true;
  try {
    fs.mkdirSync(path.dirname(argvPath), { recursive: true });
    fs.writeFileSync(argvPath, next, "utf8");
    return true;
  } catch (error) {
    void vscode.window.showWarningMessage(`LasecSimul: não foi possível gravar ${argvPath}: ${error instanceof Error ? error.message : String(error)}`);
    return false;
  }
}

/** Fecha todas as janelas (o VS Code pergunta antes sobre arquivos não salvos). */
async function offerQuit(message: string): Promise<void> {
  const choice = await vscode.window.showInformationMessage(message, QUIT_NOW);
  if (choice === QUIT_NOW) await vscode.commands.executeCommand("workbench.action.quit");
}

/** Mensagem `renderEnvironment` da Webview: oferece a troca uma vez por máquina/perfil. */
export async function adviseOnRenderEnvironment(context: vscode.ExtensionContext, renderer: string | undefined): Promise<void> {
  if (process.platform !== "win32" || !isWarpRenderer(renderer)) return;
  // Só para quem usa a extensão instalada: num host de desenvolvimento (F5, bancadas E2E) a pergunta
  // só atrapalha.
  if (context.extensionMode !== vscode.ExtensionMode.Production) return;
  if (context.globalState.get<boolean>(OFFER_KEY)) return;
  const { text } = readArgv();
  // Já desligada e ainda assim WARP: o VS Code não foi reiniciado. Nada a oferecer.
  if (text !== undefined && argvDisablesHardwareAcceleration(text)) return;
  await context.globalState.update(OFFER_KEY, true);
  const apply = "Desligar aceleração";
  const choice = await vscode.window.showInformationMessage(
    "LasecSimul: este VS Code desenha com a placa de vídeo por software do Windows (WARP, comum em acesso remoto). " +
    "O zoom do esquemático fica mais leve com a aceleração de hardware desligada. Desligar? " +
    "(vale depois de fechar e abrir o VS Code; dá para ligar de novo no menu \"...\" da paleta de componentes)",
    apply, "Agora não");
  if (choice !== apply) return;
  if (!(await writeSetting(true))) return;
  await offerQuit("LasecSimul: aceleração de hardware desligada. Vale depois de fechar todas as janelas do VS Code e abrir de novo.");
}

/** Comando `lasecsimul.toggleHardwareAcceleration`. */
export async function toggleHardwareAcceleration(): Promise<void> {
  const { text } = readArgv();
  const disabledNow = text !== undefined && argvDisablesHardwareAcceleration(text);
  const pending = disabledAtStartup !== undefined && disabledAtStartup !== disabledNow;
  const state = disabledNow ? "DESLIGADA (desenho por software)" : "LIGADA";
  const pendingNote = pending ? " A troca já foi gravada, mas só vale depois de fechar e abrir o VS Code." : "";
  const detail = disabledNow
    ? "Num computador com placa de vídeo própria, ligada costuma ser melhor."
    : "Em acesso remoto (RDP, thin client) ou em computador sem placa de vídeo, desligada deixa o zoom do esquemático bem mais leve.";
  const action = disabledNow ? "Ligar" : "Desligar";
  const choice = await vscode.window.showInformationMessage(
    `LasecSimul: a aceleração de hardware do VS Code está ${state}.${pendingNote}`,
    {
      modal: true,
      detail: `${detail}\n\nA troca só vale depois de fechar todas as janelas do VS Code e abrir de novo: recarregar o esquemático não basta.`,
    },
    action);
  if (choice !== action) return;
  if (!(await writeSetting(!disabledNow))) return;
  await offerQuit(`LasecSimul: aceleração de hardware ${disabledNow ? "ligada" : "desligada"}. Vale depois de fechar todas as janelas do VS Code e abrir de novo.`);
}
