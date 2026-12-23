import type { IpdLineClass } from "../ui/webview/ipdLineStyle";
import type { HmiApplication } from "../ui/webview/model";
import type { CalculusLab } from "../ui/webview/lab/activity";
import type { SubsystemDefinition } from "../ui/webview/subsystemModel";
import type { ControlDesignProject } from "../ui/webview/controlDesigner/types";
import type { IdentProject } from "../ident/identification";
import type { VisualDocument } from "../ui/webview/visualDocument";
export type { HmiApplication, HmiPage, HmiPageElement, HmiPageNavigationItem } from "../ui/webview/model";

import type { ModelWorkspaceVariable } from "./modelWorkspace";
import type { ProjectCheckedMcuConfig } from "../ui/webview/checkedMcu";
export type { ProjectCheckedMcuConfig } from "../ui/webview/checkedMcu";

export const LS_PROJ_SCHEMA_VERSION = 2 as const;

export interface ProjectSimulationSettings {
  frequencyHz?: number;
  timeScale?: number;
  paused?: boolean;
  integrationMethod?: "automatic" | "backwardEuler" | "trapezoidal" | "gear2";
  initialStepSeconds?: number;
  minimumStepSeconds?: number;
  maximumStepSeconds?: number;
  relativeTolerance?: number;
  absoluteTolerance?: number;
  maximumNewtonIterations?: number;
  threadCount?: number;
  adaptiveTimeStep?: boolean;
}

export interface ProjectWire {
  id: string;
  from: { componentId: string; pinId: string };
  to: { componentId: string; pinId: string };
}

export type ProjectTopologyEndpoint =
  | { kind: "port"; componentId: string; pinId: string }
  | { kind: "node"; nodeId: string };

export interface ProjectTopology {
  revision: number;
  nodes: Array<{ id: string; position: { x: number; y: number } }>;
  conductors: Array<{
    id: string;
    from: ProjectTopologyEndpoint;
    to: ProjectTopologyEndpoint;
    vertices: Array<{ x: number; y: number }>;
    /** Mantém a conexão no Core, mas permite diagramas de subcircuito por túneis sem linha visível. */
    hidden?: boolean;
    /** Classe visual ISA/IPD opcional; ausência mantém o fio elétrico nativo. */
    lineClass?: IpdLineClass;
  }>;
}

/** Referência do "bloco genérico de subcircuito" a um `.lssubcircuit` escolhido por caminho (fora
 * de `registeredSources[]` -- ver `.spec/archive/legacy-v2/lasecsimul-subcircuits.spec` seção 12). `path` é relativo
 * ao diretório do próprio `.lsproj` quando possível, senão absoluto. `lastKnownTypeId`/
 * `lastKnownPinIds` são a ÚNICA exceção deliberada à regra "nunca persistir pinos" (comentário em
 * `extension.ts::projectToWebviewState`): sem um `RegisteredSource` pra consultar, não há de onde
 * re-derivar os pinos quando o arquivo está ausente -- o snapshot preserva a integridade estrutural
 * dos fios (`ProjectWire.from/to.pinId`) até o usuário relocalizar o arquivo. */
export interface ProjectSubcircuitRef {
  path: string;
  lastKnownTypeId?: string;
  lastKnownPinIds?: string[];
  /** Manifesto `.lssubcircuit` INCORPORADO ao projeto: o `.lsproj` carrega o modelo e não depende
   * de biblioteca instalada nem de arquivo ao lado. Tem precedência sobre `path`, que fica só como
   * nome de referência (ver `project/embeddedSubcircuits.ts`). */
  embedded?: Record<string, unknown>;
}

/** Referência não registrada do componente genérico Externos/Device. */
export interface ProjectDeviceRef {
  path: string;
  lastKnownTypeId?: string;
  lastKnownPinIds?: string[];
  /** Permite reconstruir o placeholder e detectar alteração do arquivo entre sessões. */
  lastKnownMtimeMs?: number;
}

export interface ProjectComponent {
  id: string;
  typeId: string;
  properties: Record<string, unknown>;
  /** Nome com índice (ex: "Resistor-1") — ausente em projetos salvos antes desta versão; recalculado
   * a partir do catálogo nesse caso (mesmo comportamento de sempre, ver `projectToWebviewState`). */
  label?: string;
  showId?: boolean;
  showValue?: boolean;
  showDialValue?: boolean;
  /** Qual propriedade numérica aparece no rótulo de valor, quando o typeId tem mais de uma
   * candidata (achado de auditoria de UI 2026-07-09, ver `WebviewComponentModel.valueLabelPropertyKey`
   * em `ui/webview/model.ts`). Ausente == usa o default do catálogo. */
  valueLabelPropertyKey?: string;
  flipH?: boolean;
  flipV?: boolean;
  /** Bloqueio de edição em lote (ver `ui/webview/model.ts::WebviewComponentModel.locked`) --
   * distinto de qualquer conceito do Core, nunca sincronizado via `setProperty`. Ausente == `false`. */
  locked?: boolean;
  /** Visibilidade escolhida pelo usuário (ver `ui/webview/model.ts::WebviewComponentModel.hiddenByUser`)
   * -- distinto do `hidden` derivado do catálogo (nunca persistido, sempre recalculado do typeId).
   * Ausente == `false`. */
  hiddenByUser?: boolean;
  visual?: {
    x?: number;
    y?: number;
    rotation?: 0 | 90 | 180 | 270;
  };
  subcircuitRef?: ProjectSubcircuitRef;
  deviceRef?: ProjectDeviceRef;
  /** Só presente pra `typeId === "digital.generic_fpga"` -- mesma chave irmã que o payload
   * `addComponent` já usa com o Core (`ComponentParams.fpgaSources/fpgaTop/fpgaStandard/
   * fpgaPorts`). `sources` são caminhos RELATIVOS à pasta do `.lsproj` (projeto precisa sobreviver
   * a ser movido, mesma convenção de `deviceRef`/`subcircuitRef`). Deliberadamente SEM
   * ghdlBinary/vpiModulePath/cacheRootDir -- toolchain é ambiente-específico, nunca persistido,
   * resolvido fresco de `lasecsimul.fpga.*` a cada sessão (mesma disciplina do caminho vendorizado
   * do QEMU, ver `mcuCommands.ts::resolveDefaultQemuBinaryPath`). */
  fpga?: ProjectFpgaConfig;
  plc?: ProjectPlcConfig;
  checkedMcu?: ProjectCheckedMcuConfig;
}

export interface ProjectFpgaConfig {
  language: "vhdl";
  backend: "ghdl";
  standard: string;
  top: string;
  /** Caminhos relativos à pasta do `.lsproj`. */
  sources: string[];
  ports: Array<{ name: string; direction: "in" | "out"; width: number; downto: boolean; leftIndex?: number; rightIndex?: number }>;
}

export interface ProjectPlcConfig {
  iecProjectRef?: string;
  entryConfiguration?: string;
  artifactRef?: string;
  expectedArtifactHash?: string;
  exportedIoBindingVersion?: number;
  exportedIo?: Array<{ ioId: string; name: string; direction: "input" | "output"; iecType: string }>;
}

export interface ProjectFirmwareConfig {
  chipId: string;
  firmwarePath: string;
  arguments?: string[];
}

export interface ProjectDocument {
  schemaVersion: number;
  components: ProjectComponent[];
  wires: ProjectWire[];
  /** Fonte canônica v2. `wires` permanece temporariamente apenas como projeção interna durante a
   * migração da Webview e não é gravado pelo serializer v2. */
  topology: ProjectTopology;
  visual: {
    wires: Array<{ id: string; selected?: boolean; points?: { x: number; y: number }[] }>;
    viewport: { x: number; y: number; zoom: number };
    /** `"explicit"`: o arquivo foi gravado por uma versão em que a rota de cada fio é a que está em
     * `topology.conductors[].vertices` (um fio sem vértices é uma reta ou um "L", por decisão do
     * usuário). Ausente: arquivo anterior, em que fio sem vértices era redesenhado por um roteador
     * automático a cada abertura -- essas rotas são calculadas UMA vez ao abrir e passam a valer
     * como gravadas (ver `projectCommands.ts::freezeLegacyAutomaticRoutes`). */
    wireRoutes?: "explicit";
  };
  simulationSettings: ProjectSimulationSettings;
  mcuFirmware?: ProjectFirmwareConfig[];
  /** Telas HMI do projeto (documentos visuais, docs/62 §4): cada uma é aberta por um botão
   * `tools.hmi_screen` do esquemático. Substitui `hmiApplication`. */
  visualDocuments?: VisualDocument[];
  /** Formato anterior (uma aplicação HMI única por projeto): só lido, convertido em tela na abertura. */
  hmiApplication?: HmiApplication;
  /** Laboratório de Cálculo (ADR 0015): `schemaVersion` próprio; não altera `LS_PROJ_SCHEMA_VERSION`. */
  calculusLab?: CalculusLab;
  /** Definições de subsistemas INTERNOS (manifestos schemaVersion 3 completos, ver
   * `ui/webview/subsystemModel.ts`): o projeto não depende de arquivo externo para elas. */
  subsystems?: SubsystemDefinition[];
  controlDesignProject?: ControlDesignProject;
  identProject?: IdentProject;
  /** Model Workspace (docs/66 §3): variáveis dos parâmetros dos blocos `sl.*`, em ordem de avaliação. */
  modelWorkspace?: ModelWorkspaceVariable[];
}

export function createEmptyProject(): ProjectDocument {
  return {
    schemaVersion: LS_PROJ_SCHEMA_VERSION,
    components: [],
    wires: [],
    topology: { revision: 0, nodes: [], conductors: [] },
    visual: {
      wires: [],
      viewport: { x: 0, y: 0, zoom: 1 },
    },
    simulationSettings: {},
  };
}
