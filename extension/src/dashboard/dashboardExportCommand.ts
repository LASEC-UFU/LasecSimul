import * as fs from "fs";
import * as path from "path";
import * as vscode from "vscode";
import { buildDashboardVisualRuntime } from "./DashboardVisualRuntime";
import { buildCalculusLabDashboardRuntime } from "./CalculusLabDashboardRuntime";
import { projectDashboardModel } from "./DashboardModelProjector";
import { dashboardComponentResolver } from "./dashboardComponentResolver";
import { exportDashboardPackage } from "./DashboardPackageExporter";
import { webviewComponentToProjectComponent } from "../project/projectCommands";
import { createEmptyProject, type ProjectTopology } from "../project/ProjectTypes";
import { validateVisualDocuments } from "../project/ProjectSerializer";
import { shouldSyncComponentToCore } from "../core/coreLifecycle";
import { state } from "../state";
import { listScreens, rootSchematicState } from "../visual/screenStore";
import { CALCULUS_LAB_SCHEMA_VERSION, isProcessActivity, validateCalculusLab, type LabActivity } from "../ui/webview/lab/activity";
import { PLANTS } from "../ui/webview/lab/plants";
import { MATH_ACTIVITY_TYPE_ID } from "../ui/webview/mathWidgets";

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

    const isLabScreen = selected.document.pages.some((page) => page.elements.some((element) => element.typeId === MATH_ACTIVITY_TYPE_ID));
    const controlOptions = [
      { label: "Pausar", description: "Permitir pausar a simulação", id: "pause" as const, picked: true },
      { label: "Retomar", description: "Permitir retomar a simulação", id: "resume" as const, picked: true },
      { label: "Reiniciar", description: "Recriar a simulação no estado inicial", id: "reset" as const, picked: true },
      { label: "Avançar um passo", description: "Permitir executar um passo discreto do Core", id: "step" as const, picked: false },
    ];
    const selectedControls = isLabScreen ? [] : await vscode.window.showQuickPick(controlOptions, {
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
    const activities: LabActivity[] = [];
    if (isLabScreen) {
      for (const page of selected.document.pages) {
        const math = page.elements.filter((element) => element.typeId === MATH_ACTIVITY_TYPE_ID);
        if (math.length !== 1 || page.elements.length !== 1) {
          throw new Error(`A página “${page.name}” precisa conter somente uma atividade do Laboratório para exportação ao PowerPoint.`);
        }
        const raw = math[0]!.properties?.activityJson;
        if (typeof raw !== "string") throw new Error(`A atividade da página “${page.name}” não contém uma definição válida.`);
        let parsed: unknown;
        try { parsed = JSON.parse(raw); } catch { throw new Error(`A definição da atividade “${page.name}” não é JSON válido.`); }
        const lab = validateCalculusLab({ schemaVersion: CALCULUS_LAB_SCHEMA_VERSION, activities: [parsed as LabActivity] });
        if (!lab || lab.activities.length !== 1) throw new Error(`A atividade da página “${page.name}” não passou pela validação do Laboratório.`);
        const activity = lab.activities[0]!;
        if (isProcessActivity(activity)) {
          const plant = PLANTS[activity.kind];
          const candidates = project.components.filter((component) => {
            if (component.typeId === plant.typeId) return true;
            const definition = project.subsystems?.find((item) => item.typeId === component.typeId);
            return definition?.origin?.typeId === plant.typeId;
          });
          const selectedPlant = activity.plantComponentId
            ? candidates.find((component) => component.id === activity.plantComponentId)
            : candidates.length === 1 ? candidates[0] : undefined;
          if (!selectedPlant) {
            throw new Error(candidates.length > 1
              ? `A atividade \"${activity.title}\" corresponde a mais de uma planta; selecione a instÃ¢ncia no editor do LaboratÃ³rio antes de exportar.`
              : `A planta da atividade \"${activity.title}\" nÃ£o estÃ¡ incorporada ao projeto. Insira a planta no LasecSimul e tente novamente.`);
          }
          activities.push({ ...activity, plantComponentId: selectedPlant.id });
        } else {
          activities.push(activity);
        }
      }
    }
    const labRuntime = isLabScreen ? buildCalculusLabDashboardRuntime(extensionUri.fsPath, activities) : undefined;
    const hasLabProcesses = Boolean(labRuntime?.processBindings.length);
    const labProcessBindings = labRuntime?.processBindings ?? [];
    const simulationProject = isLabScreen && hasLabProcesses ? {
      ...project,
      components: project.components.filter((component) => labProcessBindings.some((binding) => binding.componentId === component.id)),
      wires: [],
      topology: { ...project.topology, nodes: [], conductors: [] },
    } : project;
    const coreModel = isLabScreen && !hasLabProcesses ? { components: [], wires: [], workspace: [], simulationConfig: {} }
      : projectDashboardModel(simulationProject, dashboardComponentResolver({ catalog: root.catalog }));
    const extensionPackage = JSON.parse(fs.readFileSync(path.join(extensionUri.fsPath, "package.json"), "utf8")) as { version?: string };
    if (!extensionPackage.version) throw new Error("Não foi possível identificar a versão do LasecSimul.");
    const archive = await exportDashboardPackage({
      name: selected.document.title,
      description: "Dashboard exportado do LasecSimul para execução no Lazec Slide Flow.",
      authoringToolVersion: extensionPackage.version,
      visualDocument: selected.document,
      simulationProject: isLabScreen && hasLabProcesses ? simulationProject : project,
      coreModel,
      runtimeJs: labRuntime?.runtimeJs ?? visual.runtimeJs,
      runtimeCss: labRuntime?.runtimeCss ?? visual.runtimeCss,
      previewPng: visual.previewPng,
      ...(labRuntime ? {
        ...(hasLabProcesses ? {} : { runtimeMode: "offline-interactive" as const }),
        assets: labRuntime.assets,
        ...(hasLabProcesses ? {
          extensions: { "lasecsimul.calculus-lab.v1": { schemaVersion: 1, processes: labProcessBindings } },
          policy: { parameters: {}, outputs: {}, capabilities: ["pause", "resume", "reset"] as const },
        } : { policy: { parameters: {}, outputs: {}, capabilities: [] } }),
      } : { policy: visual.policy }),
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
