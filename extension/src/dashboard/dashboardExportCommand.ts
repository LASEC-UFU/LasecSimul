import * as fs from "fs";
import * as path from "path";
import * as vscode from "vscode";
import { buildDashboardVisualRuntime } from "./DashboardVisualRuntime";
import { projectDashboardModel } from "./DashboardModelProjector";
import { dashboardComponentResolver } from "./dashboardComponentResolver";
import { exportDashboardPackage } from "./DashboardPackageExporter";
import { webviewComponentToProjectComponent } from "../project/projectCommands";
import { createEmptyProject, type ProjectTopology } from "../project/ProjectTypes";
import { validateVisualDocuments } from "../project/ProjectSerializer";
import { shouldSyncComponentToCore } from "../core/coreLifecycle";
import { state } from "../state";
import { listScreens, rootSchematicState } from "../visual/screenStore";

/** Exports an immutable HMI definition; SlideFlow receives a package, never the editor. */
export async function exportDashboardForSlideFlowCommand(extensionUri: vscode.Uri): Promise<void> {
  try {
    await state.catalogReadyPromise;
    const root = rootSchematicState();
    const projectFilePath = state.currentProjectFilePath;
    const screens = [...listScreens()];
    if (!screens.length) {
      void vscode.window.showInformationMessage("Este projeto ainda não possui uma Tela HMI para exportar.");
      return;
    }
    const selected = await vscode.window.showQuickPick(screens.map((document) => ({
      label: document.title,
      description: `${document.pages.length} página(s) · ${document.id}`,
      document,
    })), { title: "Exportar dashboard para Lazec Slide Flow", placeHolder: "Selecione a Tela HMI que será empacotada" });
    if (!selected) return;

    const controlOptions = [
      { label: "Pausar", description: "Permitir pausar a simulação", id: "pause" as const, picked: true },
      { label: "Retomar", description: "Permitir retomar a simulação", id: "resume" as const, picked: true },
      { label: "Reiniciar", description: "Recriar a simulação no estado inicial", id: "reset" as const, picked: true },
      { label: "Avançar um passo", description: "Permitir executar um passo discreto do Core", id: "step" as const, picked: false },
    ];
    const selectedControls = await vscode.window.showQuickPick(controlOptions, {
      canPickMany: true,
      title: "Controles permitidos no Slide Flow",
      placeHolder: "Selecione os comandos que o pacote poderá executar",
    });
    if (!selectedControls) return;

    const project = {
      ...createEmptyProject(),
      components: root.components.filter((component) => shouldSyncComponentToCore(component.typeId)).map(webviewComponentToProjectComponent),
      topology: root.topology as ProjectTopology,
      visualDocuments: [structuredClone(selected.document)],
      ...(root.subsystems?.length ? { subsystems: structuredClone(root.subsystems) } : {}),
      ...(root.modelWorkspace?.length ? { modelWorkspace: structuredClone(root.modelWorkspace) } : {}),
    };
    const visual = buildDashboardVisualRuntime(selected.document, project, root.catalog, selectedControls.map(({ id }) => id));
    const coreModel = projectDashboardModel(project, dashboardComponentResolver({ catalog: root.catalog }));
    const extensionPackage = JSON.parse(fs.readFileSync(path.join(extensionUri.fsPath, "package.json"), "utf8")) as { version?: string };
    if (!extensionPackage.version) throw new Error("Não foi possível identificar a versão do LasecSimul.");
    const archive = await exportDashboardPackage({
      name: selected.document.title,
      description: "Dashboard exportado do LasecSimul para execução no Lazec Slide Flow.",
      authoringToolVersion: extensionPackage.version,
      visualDocument: selected.document,
      simulationProject: project,
      coreModel,
      runtimeJs: visual.runtimeJs,
      runtimeCss: visual.runtimeCss,
      previewPng: visual.previewPng,
      policy: visual.policy,
      validateSimulationSnapshot: (candidate) => {
        if (candidate.schemaVersion !== 2 || !Array.isArray(candidate.components) || !candidate.topology) {
          throw new Error("Snapshot do projeto inválido para exportação.");
        }
      },
      validateVisualDocument: (candidate) => validateVisualDocuments([candidate]),
    });
    const baseName = selected.document.title.trim().replace(/[<>:"/\\|?*\x00-\x1f]/g, "-") || "dashboard";
    const target = await vscode.window.showSaveDialog({
      title: "Salvar pacote de dashboard",
      defaultUri: vscode.Uri.file(path.join(path.dirname(projectFilePath ?? extensionUri.fsPath), `${baseName}.lazecdashboard`)),
      filters: { "Lazec Slide Flow dashboard": ["lazecdashboard"] },
      saveLabel: "Exportar dashboard",
    });
    if (!target) return;
    const targetPath = target.fsPath.toLowerCase().endsWith(".lazecdashboard") ? target.fsPath : `${target.fsPath}.lazecdashboard`;
    fs.writeFileSync(targetPath, archive);
    void vscode.window.showInformationMessage(`Dashboard exportado: ${targetPath}`);
  } catch (error) {
    void vscode.window.showErrorMessage(`Não foi possível exportar o dashboard: ${error instanceof Error ? error.message : String(error)}`);
  }
}
