import * as vscode from "vscode";
import { formatSpeed, requestedSpeedLabel, SIMULATION_SPEEDS, SimulationSpeedModel } from "./simulationSpeedModel";

const model = new SimulationSpeedModel();
let item: vscode.StatusBarItem | undefined;

function refresh(): void {
  if (!item) return;
  const requested = vscode.workspace.getConfiguration("lasecsimul.simulation").get<number>("realTimeRate", 1);
  const requestedLabel = requestedSpeedLabel(requested);
  const actual = model.circuitRate === undefined ? "sem medição" : `circuito ${formatSpeed(model.circuitRate)}`;
  const mcu = model.mcuRate === undefined ? "" : ` · MCU ${formatSpeed(model.mcuRate)}`;
  item.text = `$(dashboard) sol. ${requestedLabel} · ${actual}${mcu}`;
  item.tooltip = `Velocidade solicitada: ${requestedLabel}.\n` +
    "Circuito e MCU: avanço do tempo virtual por segundo real, medidos separadamente.\n" +
    "Clique para escolher a velocidade.";
}

export function sampleSimulationSpeed(wallMs: number, circuitNs: number, mcuNs?: number): void {
  model.sample(wallMs, circuitNs, mcuNs); refresh();
}

export function clearSimulationSpeed(): void { model.reset(); refresh(); }

export function registerSimulationSpeed(context: vscode.ExtensionContext): void {
  item = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left, 19);
  item.name = "LasecSimul: velocidade da simulação";
  item.command = "lasecsimul.selectSimulationSpeed";
  context.subscriptions.push(item, { dispose: () => { item = undefined; model.reset(); } },
    vscode.workspace.onDidChangeConfiguration(event => {
      if (event.affectsConfiguration("lasecsimul.simulation.realTimeRate")) clearSimulationSpeed();
    }),
    vscode.commands.registerCommand("lasecsimul.selectSimulationSpeed", async () => {
      const config = vscode.workspace.getConfiguration("lasecsimul.simulation");
      const current = config.get<number>("realTimeRate", 1);
      const picked = await vscode.window.showQuickPick(SIMULATION_SPEEDS.map(rate => ({
        label: requestedSpeedLabel(rate), rate,
        description: rate === current ? "Selecionada" : rate === 0 ? "Máximo do computador" : rate === 1 ? "Tempo real" : "",
        detail: rate === 0 ? "Avança o sistema no máximo possível, preservando os tempos virtuais dos dados e eventos."
          : `${formatSpeed(rate)} de tempo simulado por segundo real, conforme a capacidade disponível.`,
      })), { title: "Velocidade da simulação", placeHolder: "Escolha o ritmo do sistema simulado" });
      if (picked) {
        const target = vscode.workspace.workspaceFolders?.length ? vscode.ConfigurationTarget.Workspace : vscode.ConfigurationTarget.Global;
        if (picked.rate === 0 && config.get<number>("targetStepUs", 0) !== 0)
          await config.update("targetStepUs", 0, target);
        await config.update("realTimeRate", picked.rate, target);
      }
    }));
  refresh(); item.show();
}
