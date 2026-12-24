import { WEBVIEW_MESSAGE_VERSION, CREATE_VIRTUAL_PORT_OPTION, AnalyzerVectorHistory, ComponentReadoutValue, HostToWebviewMessage, InternalComponentSnapshot, SimulationStatus, WebviewToHostMessage } from "./messages.js";
import { conditionsHold } from "./blockLibrary/spec.js";
import { helpCenterUrl } from "./helpCenter.js";
import { CanonicalEndpoint, CanonicalTopologyDocument, HmiApplication, HmiPage, HmiPageElement, InteractionKindEntry, McuSerialPortEntry, PackagePin, PropertySchemaEntry, SYMBOL_PIN_TYPE_ID, TUNNEL_TYPE_ID, TopologyNode, ViewSpecInteraction, WebviewComponentCatalogEntry, WebviewComponentModel, WebviewProjectState, WebviewWireModel, defaultHmiNavigationVisual, endpointId, endpointPinId, nodeEndpoint, portEndpoint, remapEndpoint } from "./model.js";
import { isSubsystemTypeId, subsystemClosure, type SubsystemDefinition } from "./subsystemModel.js";
import { HMI_SCREEN_TYPE_ID, HMI_3D_SCREEN_TYPE_ID, remapBindingPaths, type PresentationContext, type ScreenViewState, type VisualDocument, type VisualSession, type VisualWindowInfo } from "./visualDocument.js";
import { watchWebviewGeometry } from "./windowGeometry.js";
import {
  MATH_ACTIVITY_TYPE_ID, MATH_PARAMETER_TYPE_ID, MATH_TREND_TYPE_ID, activityFromProperties, isMathTypeId, isMathWidgetTypeId, isParameterName, mathScopeOf,
  parameterTrack, parameterValueAt, type TrendSample,
} from "./mathWidgets.js";
import { ACTIVITY_KIND_LABEL, defaultActivity, type LabActivityKind } from "./lab/activity.js";
import {
  INTERACTIVE_LAB_WIDGET_TYPE_IDS, LAB_WIDGET_TYPE_IDS, MATH_PROCESS_TANK_TYPE_ID, MATH_SERIES_CHART_TYPE_ID, MATH_SIM_CONTROLS_TYPE_ID,
  plantParameterSpec, plantParameterValueAt, seriesChartFrame, simControlsLayout, sliderTrack, type ChartState, type SimCommand,
} from "./labWidgets.js";
import { SeriesBuffer } from "./lab/series/SeriesBuffer.js";
import { PLANTS } from "./lab/plants.js";
import { labActivityPage, uniqueLabPageSuffix } from "./labPages.js";
import { isComposedPlantKind, labComposedPage } from "./labComposedPages.js";
import { reorderedZOrder, zOrderModeForKey, type ZOrderMode } from "./zOrder.js";
import { graphicalRuntimeProperties, isGraphicalTypeId } from "./graphicsBinding.js";
import { auditHmiApplication, createHmiAuditHtml, createHmiAuditReport, defaultHmiAuditRuleProfile, filterHmiAuditFindings, fingerprintHmiAuditInputs, HMI_AUDIT_RULE_IDS, hmiAuditFindingKey } from "./hmiAudit.js";
import { GraphicalActionPhase, GraphicalActionValue, graphicalActionConfig, graphicalActionDisplayValue, isGraphicalActionTypeId, resolveGraphicalActionValue } from "./graphicsAction.js";
import { childPropertyKey, effectiveChildProperties, isChildPropertyKey } from "./childPropertyOverrides.js";
import { ComponentBox, PIN_RADIUS, componentBox, componentLocalOrigin, componentSymbolSvg, dialKnobSvg, hasRealPinPosition, instancePinPlacements, isDifferentialOscope, livePackagePreviewSymbolSvg, missingSubcircuitPlaceholderSvg, packageLayoutTransform, packageSymbolSvg, pinLocalPosition, registerPackage, registerBlockSpec, resolvedPackageFor, runtimeSurfaceImageHref } from "./componentSymbols.js";
import { compactImageUrlsInMarkup } from "./imageUrls.js";
import { configureSymbolLayers, invalidateAllSymbolLayers, layerComponentSymbol, refreshSymbolLayersAfterViewportChange, setSymbolLayersEnabled, symbolLayerStats } from "./symbolLayers.js";
import { ExternalLabelKind, SYMBOL_PIN_LABEL_ALIGN_KEY, formatProbeVoltage, genericExternalLabelFontSize, isExternalProbeReadout, labelPropertyKey, nextLabelRotation, resolveDefaultExternalLabelOffset, resolveExternalLabelColor, symbolPinLabelPackageFields } from "./componentLabels.js";
import { resizedComponentSize, sceneToLocal, svgLocalTransform, transformLocalPoint, transformedLocalBounds } from "./componentGeometry.js";
import { detectChannelTrigger, digitalStepPath, findTriggerAnchorIndex, triggerAlignedWindowEndNs, visibleSampleWindowByTime } from "./instrumentTrigger.js";
import { analogSampleHoldPath, clampInstrumentWindow, decodeInstrumentState, encodeInstrumentState, panInstrumentTime, zoomInstrumentTimeAt } from "./instrumentViewport.js";
import {
  Point,
  WIRE_GRID_SIZE,
  buildOrthogonalPath,
  moveOrthogonalWireCorner,
  moveOrthogonalWireSegment,
  nearestPointOnOrthogonalSegment,
  nearestSnappedPointOnOrthogonalSegment,
  normalizeOrthogonalPath,
  samePoint,
  snapCoordinate,
  splitWireRouteAtPoint,
  wireConnectCornerIndexLikeSimulIDE,
  wireCornerIndexNearSegmentPoint,
} from "./wireGeometry.js";
import { formatEngineeringValue, defaultSiPrefixFactor, SI_PREFIXES } from "./valueFormatting.js";
import { mergeScopeHistory } from "./scopeMirror.js";
import { ConnectionEndpoint, autoRoutedWirePoints, connectEndpointToNode, isJunctionVisible, movableTopologyNodeIds, normalizeWireGeometry, endpointScenePosition as resolveEndpointScenePosition, wirePolylinePoints as resolveWirePolylinePoints } from "./wireTopology.js";
import { WireDraft, finishWireDraft, fixWireDraftCorner, moveWireDraft, simplifyWirePath, snapToDraftGrid, startWireDraft, translatePoints, undoWireDraftCorner, wireDraftPath } from "./wireRouting.js";
import { assertTopologyInvariants } from "./topologyDocument.js";
import { WireSpatialIndex } from "./wireSpatialIndex.js";
import { DockPort, PortDockIndex, buildPortDockIndex, findMagneticDock, magneticDockRadius } from "./connectionEngine.js";
import { BatchPropertyPatch, PropertyField, PropertyFieldKind, SharedFieldValue, SharedPropertyField, computeGenericInstanceFields, computeSharedPropertyFields, planBatchPropertyChange, propertyFieldKindFromEditor } from "./batchProperties.js";
import { parseSerialInput, serialFormatBytes, SerialFormat } from "./serialFormat.js";
import { shouldRenderSimulationSnapshot, simulationControlModel } from "./simulationControls.js";
import { isHighWireVoltage, reconcileWireVoltages } from "./wirePresentation.js";
import { continuousDialValueFromPointer, steppedDialValue } from "./dialInteraction.js";
import { contextMenuViewportSize, positionContextSubmenu, positionRootContextMenu } from "./contextMenuPosition.js";
import { IpdAlignMode, IpdAlignmentNode, alignIpdNodes, distributeIpdNodes } from "./ipdAlignment.js";
import { IpdNavigationItem, describeIpdNavigationSelection, ipdNavigationOrder, stepIpdNavigation } from "./ipdKeyboardNavigation.js";
import { cleanIpdWireVertices } from "./ipdVertexClean.js";
import { IPD_LINE_CLASSES, IPD_LINE_GLYPHS, IpdLineClass, ipdGlyphStations, ipdLineClassCssSuffix, ipdLineClassLabel, ipdLineStroke } from "./ipdLineStyle.js";
import { regenerateGenericSubcircuitState } from "./genericSubcircuitPackage.js";
import { formatHartHex, hartCommonTableForType, hartVariableTypeOptions } from "./hartCommonTables.js";

const SVG_NS = "http://www.w3.org/2000/svg";
const FINE_WIRE_STEP = WIRE_GRID_SIZE / 10;
let editingTerminalsComponentId: string | undefined;
let editingTerminalsPinId: string | undefined;

interface WindowWithInitialState extends Window {
  __LASECSIMUL_INITIAL_STATE__?: WebviewProjectState;
}

declare const acquireVsCodeApi: undefined | (() => { postMessage(message: unknown): void; setState(state: unknown): void; getState(): unknown });

const vscode = typeof acquireVsCodeApi === "function" ? acquireVsCodeApi() : undefined;
const app = document.getElementById("app");

function createEmptyState(): WebviewProjectState {
  return {
    locale: "pt-BR",
    catalog: [],
    components: [],
    topology: { revision: 0, nodes: [], conductors: [] },
    viewport: { x: 0, y: 0, zoom: 1 },
    selectedComponentIds: [],
    selectedWireIds: [],
    symbolElements: [],
    iconElements: [],
    exposedComponents: [],
    exportedPropertyComponentIds: [],
    symbolMode: undefined,
  };
}

/** `vscode.getState()` pode devolver um estado persistido de ANTES desta versão (seleção era
 * `selectedComponentId?: string` singular, não array) — sem normalizar, `.includes()`/`.filter()`
 * num `undefined` quebraria na primeira interação. Migração unidirecional, sem perda de dados real
 * (seleção não é algo que precise sobreviver a uma atualização da extensão). */
function normalizeProjectState(raw: unknown): WebviewProjectState {
  const candidate = raw && typeof raw === "object"
    ? raw as Partial<WebviewProjectState> & { selectedComponentId?: string; selectedWireId?: string }
    : {};
  const legacy = candidate;
  const topology = candidate.topology && typeof candidate.topology === "object"
    ? candidate.topology as Partial<WebviewProjectState["topology"]>
    : {} as Partial<WebviewProjectState["topology"]>;
  const viewport = candidate.viewport && typeof candidate.viewport === "object"
    ? candidate.viewport as Partial<WebviewProjectState["viewport"]>
    : {} as Partial<WebviewProjectState["viewport"]>;
  return {
    ...createEmptyState(),
    ...candidate,
    pendingConnection: undefined,
    locale: candidate.locale === "en" ? "en" : "pt-BR",
    catalog: Array.isArray(candidate.catalog) ? candidate.catalog : [],
    components: Array.isArray(candidate.components) ? candidate.components : [],
    topology: {
      revision: typeof topology.revision === "number" ? topology.revision : 0,
      nodes: Array.isArray(topology.nodes) ? topology.nodes : [],
      conductors: Array.isArray(topology.conductors) ? topology.conductors : [],
    },
    viewport: {
      x: typeof viewport.x === "number" ? viewport.x : 0,
      y: typeof viewport.y === "number" ? viewport.y : 0,
      zoom: typeof viewport.zoom === "number" && viewport.zoom > 0 ? viewport.zoom : 1,
    },
    selectedComponentIds: Array.isArray(candidate.selectedComponentIds)
      ? candidate.selectedComponentIds
      : legacy.selectedComponentId
        ? [legacy.selectedComponentId]
        : [],
    selectedWireIds: Array.isArray(candidate.selectedWireIds)
      ? candidate.selectedWireIds
      : legacy.selectedWireId
        ? [legacy.selectedWireId]
        : [],
    symbolElements: Array.isArray(candidate.symbolElements) ? candidate.symbolElements : [],
    iconElements: Array.isArray(candidate.iconElements) ? candidate.iconElements : [],
    exposedComponents: Array.isArray(candidate.exposedComponents) ? candidate.exposedComponents : [],
    exportedPropertyComponentIds: Array.isArray(candidate.exportedPropertyComponentIds) ? candidate.exportedPropertyComponentIds : [],
  };
}

/** `componentSymbols.ts` cacheia o layout de `package` por typeId num registro próprio (módulo
 * importado uma vez, sobrevive a troca de `state`) -- precisa ser re-sincronizado toda vez que o
 * catálogo chega de novo (Épico G: cada item registrado pode trazer um `package` real). */
function syncPackageRegistry(catalog: WebviewProjectState["catalog"]): void {
  if (!Array.isArray(catalog)) return;
  for (const entry of catalog) {
    registerPackage(entry.typeId, entry.package, entry.logicSymbolPackage, entry.boardPackage);
    registerBlockSpec(entry.typeId, entry.blockSpec);
  }
}

const initialWindowState = (window as WindowWithInitialState).__LASECSIMUL_INITIAL_STATE__;
const persistedWebviewState = vscode?.getState() as WebviewProjectState | undefined;
let state = normalizeProjectState(persistedWebviewState ?? initialWindowState ?? createEmptyState());
syncPackageRegistry(state.catalog);

let catalogLookupSource: WebviewProjectState["catalog"] | undefined;
let catalogEntryByTypeId = new Map<string, WebviewComponentCatalogEntry>();

/** Vista visual: o catálogo dela é só o que ela usa; entradas novas chegam com a colocação ou a colagem. */
function mergeCatalogEntries(entries: readonly WebviewComponentCatalogEntry[]): void {
  const missing = entries.filter((entry) => !catalogEntryFor(entry.typeId));
  if (missing.length === 0) return;
  state = { ...state, catalog: [...state.catalog, ...missing] };
  syncPackageRegistry(missing);
}

function catalogEntryFor(typeId: string): WebviewComponentCatalogEntry | undefined {
  if (catalogLookupSource !== state.catalog) {
    catalogLookupSource = state.catalog;
    catalogEntryByTypeId = new Map(state.catalog.map((entry) => [entry.typeId, entry]));
  }
  return catalogEntryByTypeId.get(typeId);
}

// Histórico de undo/redo do circuito principal e da sessão de autoria de símbolo/subcircuito (ver
// definição completa de `UndoHistory`/`resetUndoHistory` mais abaixo, junto do resto do mecanismo de
// undo). Inicializados aqui (antes de qualquer interação do usuário) pra que a 1ª ação já seja
// desfazível -- inicializar só na 1ª chamada de `persistState()` capturaria o estado JÁ mutado por
// essa 1ª ação como "baseline", tornando-a não-desfazível.
let mainUndoHistory = createUndoHistory();
/** Verdadeiro só durante a aplicação de um snapshot de undo/redo -- impede que a própria
 * `persistState()` disparada por `applyUndoSnapshot` grave OUTRO snapshot em cima do que acabou de
 * ser restaurado (senão desfazer criaria uma entrada de refazer idêntica à de desfazer, e vice-versa,
 * quebrando a pilha). */
let isApplyingUndoSnapshot = false;

/** Refatoração Subcircuito/Símbolo/Ícone: qual cena o motor genérico (seleção/hit-test/arrastar/
 * rotacionar/painel de propriedades/copiar-colar/apagar/undo-redo/z-order/adicionar-da-paleta) está
 * editando AGORA -- puramente estado de UI em memória da Webview, nunca sincronizado com o host,
 * sempre resetado pra `"circuit"` fora de uma sessão de "Abrir Subcircuito". Trocar o modo NUNCA
 * salva nem recarrega o documento (só troca qual array o motor genérico enxerga, ver
 * `activeSceneComponents()`). Declarado ANTES de `resetUndoHistory(mainUndoHistory)` abaixo --
 * `captureUndoSnapshot()`/`activeSceneComponents()` leem esta variável, e `let` fica em temporal
 * dead zone até sua própria linha de declaração executar (bug real: `resetUndoHistory` chamado no
 * escopo do módulo, antes da declaração, lançava "Cannot access before initialization"). */
type SubcircuitEditorMode = "circuit" | "symbol" | "icon" | "hmi";
let subcircuitEditorMode: SubcircuitEditorMode = "circuit";
let selectedHmiPageId: string | undefined;
let hmiPresentationMode = false;
let hmiSceneCache: { pageId: string; elements: WebviewComponentModel[]; sourceByElementId: Map<string, string> } | undefined;

/** Painel Visual (Tela HMI, docs/61-62): este MESMO bundle, travado na cena "hmi" de UM documento
 * (`state.hmiApplication` é a tela). O documento, o desfazer e a sessão pertencem ao Host -- o VS
 * Code recria esta Webview a cada troca de janela (Dock/Undock), então nada disso pode morar só aqui. */
/** Nonce desta página: os scripts inline do `<iframe>` de cada atividade herdam a CSP dela. */
interface LabEmbedResources { nonce: string }
interface VisualRoleConfig {
  documentId: string;
  title: string;
  labEmbed?: LabEmbedResources;
  /** Faceplate de subsistema aberto no contexto de uma instância: os componentes da cena são os
   * internos da definição (com os valores da instância) e a telemetria é a da instância. */
  faceplate?: { instanceId: string; instanceLabel: string };
  session?: VisualSession;
  window?: VisualWindowInfo;
  history?: { canUndo: boolean; canRedo: boolean };
}
const visualRole = (window as Window & { __LASECSIMUL_VISUAL_ROLE__?: VisualRoleConfig }).__LASECSIMUL_VISUAL_ROLE__;
if (visualRole) subcircuitEditorMode = "hmi";
let visualWindowInfo: VisualWindowInfo = { docking: "docked", window: "normal", canUndock: false, canFullscreen: false };
let visualContext: PresentationContext = "hmi";
let visualHistory = { canUndo: false, canRedo: false };
let visualStateReceived = false;
/** O documento que o Host tem (o embutido no HTML, depois cada `init`/patch): só o que difere disto é edição. */
let lastSentVisualDocumentKey: string | undefined = visualRole && state.hmiApplication ? JSON.stringify(state.hmiApplication) : undefined;
/** Contadores das métricas da unificação visual (docs/63 §3.2), só no papel visual e baratos: o E2E de
 * desempenho lê `window.__visualStats`. */
const visualStats = { documentSends: 0, initBytes: 0, mathRepaintMs: [] as number[], boot: { modulesLoaded: performance.now(), ready: 0, init: 0 } };
if (visualRole) (window as unknown as { __visualStats: typeof visualStats }).__visualStats = visualStats;

/** Elementos matemáticos (`mathWidgets.ts`): valores dos parâmetros na OPERAÇÃO, por página (na edição
 * vale o valor autorado), e amostras das tendências por elemento. Nada disto é gravado no documento. */
const mathParameterValuesByPage = new Map<string, Record<string, number>>();
const trendSamplesByElement = new Map<string, TrendSample[]>();
/** Modo Apresentação das atividades do Laboratório (casca `lab`), da sessão da vista. */
let labPresentation = false;
/** Esquemático: onde está a tela de cada botão `tools.hmi_screen` (indicador no botão). */
let screenStatesById: Record<string, ScreenViewState> = {};

resetUndoHistory(mainUndoHistory);

/** Reconciliação incremental da camada de render. O shell (`appbar` + `.canvas` + `.canvas-content`)
 * é mantido vivo entre renders; as camadas internas são atualizadas sem `app.innerHTML = ""`.
 * Componentes também são cacheados por id para preservar listeners e estado de interação. */
const componentElementsById = new Map<string, HTMLElement>();
/** `${outerComponentId}:${innerComponentId}` -> `<svg>` do item exposto no overlay de Modo Placa
 * (`renderBoardOverlaysFor`) -- permite `patchBoardOverlayRuntimeVisuals` atualizar SÓ o desenho do
 * LED a cada tick de telemetria (~50 ms com o padrão de 20 Hz) sem chamar `render()` (que reconstrói o esquemático
 * INTEIRO). Diferente de `componentElementsById`, os `<div>` do overlay são recriados a CADA
 * `render()` (não reaproveitados entre chamadas) -- por isso este Map é limpo e repovoado no início
 * de cada `render()`, só serve pra achar o elemento vivo ENTRE duas chamadas de `render()`. */
const boardOverlaySvgByKey = new Map<string, SVGSVGElement>();
/** `outerComponentId` -> todo `<div>` do overlay de Modo Placa que pertence a essa instância (o
 * corpo/símbolo de cada item exposto E o rótulo id/value de cada um, ver `renderBoardOverlaysFor`)
 * -- populado/limpo junto de `boardOverlaySvgByKey`. Fix real 2026-07-18 ("os elementos expostos não
 * movimentam junto, só quando solta o mouse, dá uma impressão muito ruim"): o `onMove` de arrastar
 * um componente (`createComponentElement`) só atualizava a posição do PRÓPRIO componente -- o
 * overlay (desenhado por FORA, como elementos irmãos) ficava parado até o próximo `render()`
 * completo (no `pointerup`). Usado pra mover estes elementos JUNTO, em tempo real, pelo MESMO delta. */
const boardOverlayElementsByOuterId = new Map<string, HTMLElement[]>();
/** Mesmo princípio de `componentElementsById` (UI-4) -- o `<polyline>` de cada fio é 100% não-
 * interativo (`pointer-events:none`, ver `render()`), sem listener nenhum pra se preocupar em
 * recriar com closure obsoleta; reaproveitar via Map em vez de recriar do zero a cada `render()`
 * evita `createElementNS`+5 atributos por fio em circuitos grandes. As alças de segmento/canto
 * (`renderWireSegmentHandles`/`renderWireCornerHandles`) continuam recriadas -- têm listener próprio
 * capturando `points`/`index` da chamada atual, mexer nisso é um risco de interação bem maior pra um
 * ganho bem menor (poucas alças por fio vs. potencialmente centenas de fios). */
/** Alças de redimensionar ATUALMENTE no DOM (ver `renderResizeHandles`). Existe pelos dois mesmos
 * motivos de `boardOverlayElementsByOuterId`: elas são desenhadas por FORA do `<div>` do componente,
 * como elementos irmãos, então (a) precisam ser removidas explicitamente a cada `render()` -- não
 * são alcançadas por `componentElementsById`, e (b) precisam acompanhar o arrasto pelo MESMO delta,
 * senão ficam paradas na posição antiga até o `pointerup`. */
let resizeHandleElements: HTMLElement[] = [];
const wirePolylineElementsById = new Map<string, SVGPolylineElement>();
/** Segundo traço, atrás do principal, usado somente por `pipe.jacketed` do IPD. */
const wireOutlineElementsById = new Map<string, SVGPolylineElement>();
const wireSpatialIndex = new WireSpatialIndex(64);
const wireSpatialSignatures = new Map<string, string>();
let appBarElement: HTMLElement | undefined;
let canvasElement: HTMLDivElement | undefined;
let canvasContentElement: HTMLDivElement | undefined;
let wireLayerElement: SVGSVGElement | undefined;
let canvasAnnouncerElement: HTMLParagraphElement | undefined;
/** Zoom por scroll ainda não persistido (ver `scheduleViewportPersist`). Enquanto definido, o
 * `state.viewport` LOCAL é o único válido -- o Host só conhece um viewport de antes do gesto. */
let viewportPersistTimer: ReturnType<typeof setTimeout> | undefined;
let canvasKeyboardCurrentId: string | undefined;
let lastCanvasAnnouncement = "";

const UI_TEXT = {
  "pt-BR": {
    nothingSelected: "Nada selecionado",
    wireLabel: "Fio",
    canvasAriaLabel: "Diagrama editável. Use Tab para percorrer objetos e Escape para sair do percurso.",
    openProject: "Abrir projeto",
    saveProject: "Salvar projeto",
    runSimulation: "Iniciar simulação",
    pauseSimulation: "Pausar simulação",
    continueSimulation: "Continuar simulação",
    stopSimulation: "Parar simulação",
    componentProperties: "Propriedades do componente",
    editTerminals: "Editar terminais",
    finishTerminalEditing: "Concluir edição dos terminais",
    restoreTerminal: "Restaurar terminal",
    deleteSelectedWire: "Apagar fio selecionado",
    deleteSelectedComponent: "Apagar componente selecionado",
    deleteSelectedItems: "Apagar selecionados",
    running: "Rodando",
    paused: "Pausado",
    stopped: "Parado",
    mcuRealTimeRatioTooltip: "Taxa real do relógio virtual do MCU/QEMU -- diferente da taxa do solver elétrico ao lado, que sempre acompanha o relógio de parede por design. Abaixo de 100% aqui indica que millis()/UART/timers do firmware estão rodando mais devagar que o tempo real.",
    properties: "Propriedades",
    copy: "Copiar",
    cut: "Cortar",
    paste: "Colar",
    undo: "Desfazer",
    redo: "Refazer",
    remove: "Remover",
    delete: "Excluir",
    deleteWire: "Excluir fio",
    rotate: "Rotacionar",
    rotateCw: "Girar no sentido horario",
    rotateCcw: "Girar no sentido anti-horario",
    rotate180: "Girar 180°",
    labelColor: "Cor",
    labelFontSize: "Tamanho da fonte",
    labelAlignment: "Alinhamento",
    labelAlignStart: "Esquerda",
    labelAlignCenter: "Centro",
    labelAlignEnd: "Direita",
    flipHorizontal: "Inverter horizontalmente",
    flipVertical: "Inverter verticalmente",
    alignHorizontal: "Alinhar horizontalmente pelo primeiro item",
    alignVertical: "Alinhar verticalmente pelo primeiro item",
    distributeHorizontal: "Distribuir igualmente na horizontal",
    distributeVertical: "Distribuir igualmente na vertical",
    ipdGeometryAlignment: "Componentes: geometria visual (IPD)",
    ipdAlignLeft: "Alinhar bordas à esquerda",
    ipdAlignRight: "Alinhar bordas à direita",
    ipdAlignTop: "Alinhar bordas superiores",
    ipdAlignBottom: "Alinhar bordas inferiores",
    ipdAlignCenterHorizontal: "Centralizar no eixo horizontal",
    ipdAlignCenterVertical: "Centralizar no eixo vertical",
    ipdDistributeHorizontal: "Distribuir centros na horizontal",
    ipdDistributeVertical: "Distribuir centros na vertical",
    help: "Ajuda",
    show: "Mostrar",
    title: "Título:",
    visual: "Visual",
    principal: "Principal",
    virtualPortTag: "virtual LasecSimul",
    createVirtualPort: "Criar porta virtual…",
    shortcut: "Atalho",
    reading: "Leitura",
    measuredVoltage: "Tensao Medida",
    showName: "Mostrar nome",
    showValue: "Mostrar valor",
    showDialValue: "Mostrar ajuste do dial",
    noProperties: "Nenhuma propriedade disponivel nesta aba.",
    type: "Type",
    uid: "Uid",
    openSubcircuit: "Abrir Sistema Externo",
    openInternalModel: "Abrir Modelo Interno",
    editSubsystemPanel: "Editar Painel",
    insertAnotherInstance: "Inserir outra instância",
    duplicateSubsystem: "Duplicar como definição independente…",
    renameSubsystem: "Renomear subsistema…",
    exportSubsystem: "Exportar como sistema externo…",
    embedExternalSystem: "Incorporar ao projeto",
    addExternalToPalette: "Adicionar à paleta",
    chooseSubcircuitFile: "Procurar...",
    noSubcircuitFileChosen: "(nenhum)",
    plcProgramNone: "(nenhum programa vinculado)",
    plcOpenProgram: "Abrir programa",
    locateSubcircuitFile: "Localizar arquivo do sistema externo...",
    locateDeviceFile: "Localizar ou recarregar arquivo do Device...",
    linkToTunnel: "Vincular a túnel...",
    unlinkTunnel: "Desvincular túnel",
    noTunnelsInScene: "(nenhum túnel na cena)",
    markAsPackageShape: "Marcar como elemento do Package",
    unmarkAsPackageShape: "Desmarcar como elemento do Package",
    bringPackageShapeForward: "Trazer para frente",
    sendPackageShapeBackward: "Enviar para trás",
    bringToFront: "Trazer para a frente de tudo",
    groupSelection: "Agrupar",
    ungroupSelection: "Desagrupar",
    sendToBack: "Enviar para o fundo",
    zOrderGroup: "Ordem de sobreposição",
    cleanupDuplicatePackage: "Corrigir Package/pinos duplicados",
    loadFirmware: "Carregar firmware",
    debugFirmware: "Depurar com GDB",
    openSerialMonitor: "Abrir monitor serial",
    firmwareGroup: "Firmware",
    firmwarePath: "Firmware (.bin/.elf)",
    qemuBinary: "Binario QEMU",
    fpgaLoadCode: "Carregar código VHDL...",
    plcNewProject: "Novo programa",
    fpgaUnconfigured: "Nenhum código carregado; o bloco ainda não possui entradas ou saídas.",
    fpgaOpenSource: "Abrir/editar VHDL",
    fpgaConfigure: "Alterar arquivos e entity...",
    fpgaConfigureGhdl: "Configurar simulador GHDL...",
    fpgaSources: "Fontes VHDL",
    fpgaTop: "Entity principal",
    fpgaStandard: "Versao VHDL",
    fpgaAnalyzeVhdl: "Analisar VHDL",
    fpgaRun: "Rodar FPGA",
    fpgaStop: "Parar FPGA",
    fpgaRestart: "Reiniciar FPGA",
    fpgaShowLogs: "Ver log do GHDL",
    boardMode: "Modo Placa",
    exposed: "Exposto",
    selectExposedComponents: "Selecione os Componentes expostos",
    exposedComponentsDialogTitle: "Componentes Expostos",
    exposedComponentsConfirm: "OK",
    exposedComponentsCancel: "Cancelar",
    exposedComponentsSelectAll: "Selecionar todos",
    exposedComponentsClearAll: "Limpar seleção",
    notGraphicalHint: "(sem efeito visual no Modo Placa)",
    selectExportedProperties: "Selecionar Propriedades Exportadas",
    exportedPropertiesDialogTitle: "Propriedades Exportadas",
    exportProperties: "Exportar propriedades",
    unexportProperties: "Remover exportação de propriedades",
    createSubcircuit: "Criar Subsistema Interno",
    selectAll: "Selecionar tudo",
    unknownComponent: "Componente desconhecido",
    zoomFitSelection: "Ajustar zoom à seleção",
    zoomFitAll: "Ajustar zoom a tudo",
    zoomReset: "Zoom 1:1",
    blocksToDsl: "Converter blocos para DSL",
    dslToBlocks: "Aplicar DSL aos blocos",
    saveProjectAs: "Salvar Como",
    importCircuit: "Importar Circuito...",
    editingSubcircuit: "Editando:",
    subcircuitEditorModeCircuit: "Modelo Interno",
    subcircuitEditorModeSymbol: "Painel",
    subcircuitEditorModeIcon: "Ícone",
    createPin: "Criar Pino",
    createHmiPage: "Criar página HMI com a seleção",
    genericEncapsulation: "Encapsulamento Genérico",
    customEncapsulation: "Encapsulamento Personalizado",
    replaceCustomEncapsulation: "Substituir o encapsulamento personalizado pelo genérico? O desenho atual será descartado.",
    pinElectricalId: "ID Elétrico do Pino",
    createAdditionalTunnel: "Criar túnel adicional",
    exposeComponent: "Expor no Painel",
    unexposeComponent: "Remover exposição no Painel",
    backToMainCircuit: "Voltar ao nível superior",
    componentsSelected: "componentes selecionados",
    labelsSelected: "rótulos selecionados",
    mixedValuePlaceholder: "(vários valores)",
    batchNoSharedFields: "Nenhuma propriedade compartilhada entre os itens selecionados.",
    batchApplyRejected: "Valor não aceito por todos os componentes selecionados -- nada foi alterado.",
    genericFieldGroup: "Geral",
    genericFieldX: "Posição X",
    genericFieldY: "Posição Y",
    genericFieldRotation: "Rotação",
    genericFieldLocked: "Bloqueado",
    genericFieldHidden: "Oculto",
    multipleTypesLabel: "tipos diferentes",
  },
  en: {
    nothingSelected: "Nothing selected",
    wireLabel: "Wire",
    canvasAriaLabel: "Editable diagram. Use Tab to walk objects and Escape to leave the object walk.",
    openProject: "Open project",
    saveProject: "Save project",
    runSimulation: "Run simulation",
    pauseSimulation: "Pause simulation",
    continueSimulation: "Continue simulation",
    stopSimulation: "Stop simulation",
    componentProperties: "Component properties",
    editTerminals: "Edit terminals",
    finishTerminalEditing: "Finish editing terminals",
    restoreTerminal: "Reset terminal",
    deleteSelectedWire: "Delete selected wire",
    deleteSelectedComponent: "Delete selected component",
    deleteSelectedItems: "Delete selected items",
    running: "Running",
    paused: "Paused",
    stopped: "Stopped",
    mcuRealTimeRatioTooltip: "Real-time ratio of the MCU/QEMU virtual clock -- different from the electrical solver rate next to it, which always tracks wall-clock time by design. Below 100% here means the firmware's millis()/UART/timers are running slower than real time.",
    properties: "Properties",
    copy: "Copy",
    cut: "Cut",
    paste: "Paste",
    undo: "Undo",
    redo: "Redo",
    remove: "Remove",
    delete: "Delete",
    deleteWire: "Delete wire",
    rotate: "Rotate",
    rotateCw: "Rotate clockwise",
    rotateCcw: "Rotate counter-clockwise",
    rotate180: "Rotate 180°",
    labelColor: "Color",
    labelFontSize: "Font size",
    labelAlignment: "Alignment",
    labelAlignStart: "Left",
    labelAlignCenter: "Center",
    labelAlignEnd: "Right",
    flipHorizontal: "Flip horizontally",
    flipVertical: "Flip vertically",
    alignHorizontal: "Align horizontally to first item",
    alignVertical: "Align vertically to first item",
    distributeHorizontal: "Distribute evenly horizontally",
    distributeVertical: "Distribute evenly vertically",
    ipdGeometryAlignment: "Components: visual geometry (IPD)",
    ipdAlignLeft: "Align left edges",
    ipdAlignRight: "Align right edges",
    ipdAlignTop: "Align top edges",
    ipdAlignBottom: "Align bottom edges",
    ipdAlignCenterHorizontal: "Center on horizontal axis",
    ipdAlignCenterVertical: "Center on vertical axis",
    ipdDistributeHorizontal: "Distribute centers horizontally",
    ipdDistributeVertical: "Distribute centers vertically",
    help: "Help",
    show: "Show",
    title: "Title:",
    visual: "Visual",
    principal: "Main",
    virtualPortTag: "LasecSimul virtual",
    createVirtualPort: "Create virtual port…",
    shortcut: "Shortcut",
    reading: "Reading",
    measuredVoltage: "Measured Voltage",
    showName: "Show name",
    showValue: "Show value",
    showDialValue: "Show dial setting",
    noProperties: "No properties available in this tab.",
    type: "Type",
    uid: "Uid",
    openSubcircuit: "Open External System",
    openInternalModel: "Open Internal Model",
    editSubsystemPanel: "Edit Panel",
    insertAnotherInstance: "Insert another instance",
    duplicateSubsystem: "Duplicate as independent definition…",
    renameSubsystem: "Rename subsystem…",
    exportSubsystem: "Export as external system…",
    embedExternalSystem: "Embed into project",
    addExternalToPalette: "Add to palette",
    chooseSubcircuitFile: "Browse...",
    noSubcircuitFileChosen: "(none)",
    plcProgramNone: "(no program linked)",
    plcOpenProgram: "Open program",
    locateSubcircuitFile: "Locate external system file...",
    locateDeviceFile: "Locate or reload Device file...",
    linkToTunnel: "Link to tunnel...",
    unlinkTunnel: "Unlink tunnel",
    noTunnelsInScene: "(no tunnels in scene)",
    markAsPackageShape: "Mark as Package element",
    unmarkAsPackageShape: "Unmark as Package element",
    bringPackageShapeForward: "Bring forward",
    sendPackageShapeBackward: "Send backward",
    bringToFront: "Bring to front",
    groupSelection: "Group",
    ungroupSelection: "Ungroup",
    sendToBack: "Send to back",
    zOrderGroup: "Z-order",
    cleanupDuplicatePackage: "Fix duplicate Package/pins",
    loadFirmware: "Load firmware",
    debugFirmware: "Debug with GDB",
    openSerialMonitor: "Open serial monitor",
    firmwareGroup: "Firmware",
    firmwarePath: "Firmware (.bin/.elf)",
    fpgaLoadCode: "Load VHDL code...",
    plcNewProject: "New program",
    fpgaUnconfigured: "No code loaded; the block does not have inputs or outputs yet.",
    fpgaOpenSource: "Open/edit VHDL",
    fpgaConfigure: "Change files and entity...",
    fpgaConfigureGhdl: "Configure GHDL simulator...",
    fpgaSources: "VHDL sources",
    fpgaTop: "Top entity",
    fpgaStandard: "VHDL version",
    fpgaAnalyzeVhdl: "Analyze VHDL",
    fpgaRun: "Run FPGA",
    fpgaStop: "Stop FPGA",
    fpgaRestart: "Restart FPGA",
    fpgaShowLogs: "View GHDL log",
    qemuBinary: "QEMU binary",
    boardMode: "Board Mode",
    exposed: "Exposed",
    selectExposedComponents: "Select Exposed Components",
    exposedComponentsDialogTitle: "Exposed Components",
    exposedComponentsConfirm: "OK",
    exposedComponentsCancel: "Cancel",
    exposedComponentsSelectAll: "Select all",
    exposedComponentsClearAll: "Clear selection",
    notGraphicalHint: "(no visual effect in Board Mode)",
    selectExportedProperties: "Select Exported Properties",
    exportedPropertiesDialogTitle: "Exported Properties",
    exportProperties: "Export properties",
    unexportProperties: "Remove property export",
    createSubcircuit: "Create Internal Subsystem",
    selectAll: "Select all",
    unknownComponent: "Unknown component",
    zoomFitSelection: "Zoom to selection",
    zoomFitAll: "Zoom to fit all",
    zoomReset: "Zoom 1:1",
    blocksToDsl: "Convert blocks to DSL",
    dslToBlocks: "Apply DSL to blocks",
    saveProjectAs: "Save As",
    importCircuit: "Import Circuit...",
    editingSubcircuit: "Editing:",
    subcircuitEditorModeCircuit: "Internal Model",
    subcircuitEditorModeSymbol: "Panel",
    subcircuitEditorModeIcon: "Icon",
    createPin: "Create Pin",
    createHmiPage: "Create HMI page from selection",
    genericEncapsulation: "Generic Encapsulation",
    customEncapsulation: "Custom Encapsulation",
    replaceCustomEncapsulation: "Replace the custom encapsulation with the generic one? The current drawing will be discarded.",
    pinElectricalId: "Pin Electrical ID",
    createAdditionalTunnel: "Create additional tunnel",
    exposeComponent: "Expose in Panel",
    unexposeComponent: "Remove exposure in Panel",
    backToMainCircuit: "Up one level",
    componentsSelected: "components selected",
    labelsSelected: "labels selected",
    mixedValuePlaceholder: "(multiple values)",
    batchNoSharedFields: "No property shared between the selected items.",
    batchApplyRejected: "Value not accepted by every selected component -- nothing was changed.",
    genericFieldGroup: "General",
    genericFieldX: "Position X",
    genericFieldY: "Position Y",
    genericFieldRotation: "Rotation",
    genericFieldLocked: "Locked",
    genericFieldHidden: "Hidden",
    multipleTypesLabel: "different types",
  },
} as const;

function currentLocale(): "pt-BR" | "en" {
  return state.locale === "en" ? "en" : "pt-BR";
}

function t(key: keyof typeof UI_TEXT["pt-BR"]): string {
  return UI_TEXT[currentLocale()][key];
}

let readoutsByComponentId: Record<string, ComponentReadoutValue> = {};
let readoutTransportStatus: "connected" | "disconnected" = "connected";
let readoutSampleTimestampNs: number | undefined;
let telemetryLastFrameReceivedAtMs: number | undefined;
let hmiTelemetryStale = false;
/** Base64 do estado visual vivo, somente para packages que declaram `runtimeState`. */
let visualStatesByComponentId: Record<string, string> = {};
// Histórico APROXIMADO (1 amostra por poll de IPC, ~50 ms de parede com o padrão de 20 Hz, sem relação com o tempo
// SIMULADO do circuito) -- só pra pré-visualização PEQUENA do analisador lógico e pros símbolos sem
// package (`scopePanelSvg`/`logicAnalyzerPanelSvg`). A tela pequena do osciloscópio NÃO usa isto:
// uma amostra a cada ~50 ms de parede cai numa fase qualquer de um sinal de 60 Hz e desenhava
// zigue-zague. Ela usa o histórico real abaixo, igual à janela "Expande" (ver `scopeMirror.ts`).
let scopeHistoryByComponentId: Record<string, number[][]> = {};
let logicHistoryByComponentId: Record<string, number[]> = {};
const INSTRUMENT_POLL_INTERVAL_MS = 300;
const INSTRUMENT_HISTORY_DEPTH = 600;

// Histórico REAL (tempo simulado de verdade, `Scheduler::nowNs()` do Core -- ver `core/src/
// components/meters/Oscope.hpp`/`LogicAnalyzer.hpp`) -- buscado via `requestInstrumentHistory` por
// deltas: pros popups abertos e, no osciloscópio, sempre (a tela pequena é a da janela "Expande",
// ver `updateReadoutHistories`). Com a janela "Expande" aberta, o host repassa para cá os lotes que
// ela pede, então as duas telas têm o mesmo histórico.
const realScopeHistoryByComponentId = new Map<string, Array<{ timestampsNs: number[]; values: number[] }>>();
/** Ritmo dos pedidos de histórico da tela pequena = `setInterval(req, 180)` da janela "Expande". */
const SCOPE_MIRROR_REQUEST_INTERVAL_MS = 180;
const scopeMirrorRequestedAtMs = new Map<string, number>();
const realLogicHistoryByComponentId = new Map<string, AnalyzerVectorHistory>();
let voltagesByWireId: Record<string, number> = {};
/** Estado visual mecânico do motor. O SimulIDE integra o ângulo a partir da tensão dos terminais
 * (`DcMotor::updatePos/updateStep`); fazemos a mesma projeção sobre a telemetria elétrica já
 * existente. O mapa sobrevive a `render()` e a Pause, portanto o rotor é um snapshot real da tela,
 * não uma animação CSS que reinicia quando o SVG é reconstruído. */
const dcMotorAnglesDeg = new Map<string, number>();
const dcMotorSpeedRatios = new Map<string, number>();
let dcMotorLastAnimationMs: number | undefined;
/** Leitura ao vivo (corrente/etc) de componentes internos expostos no overlay de Modo Placa --
 * chave `${outerComponentId}:${innerComponentId}`, ver `coreLifecycle.ts::pollBoardOverlayReadouts`.
 * Fix "LED onboard não acende quando exposto no símbolo" (2026-07-18). */
let boardOverlayReadoutsByKey: Record<string, ComponentReadoutValue> = {};

/** Fonte de um binding: id de componente, ou caminho `<instância>:<interno>` para ler um componente
 * interno de um subsistema (docs/62 §9–10; o Host lê da instância real e manda em `boardOverlayReadouts`). */
function readoutForBinding(id: string): ComponentReadoutValue | undefined {
  return readoutsByComponentId[id] ?? (id.includes(":") ? boardOverlayReadoutsByKey[id] : undefined);
}

const bindsInstancePath = (component: WebviewComponentModel): boolean =>
  ["", "B", "C"].some((suffix) => String(component.properties[`bindSource${suffix}`] ?? "").includes(":"));
let boardOverlayTransportStatus: "connected" | "disconnected" = "connected";
let boardOverlaySampleTimestampNs: number | undefined;
/** Raw runtime state (base64) of exposed inner components whose package
 * projects live state (`runtimeState`, e.g. a transmitter LCD). */
let boardOverlayVisualStatesByKey: Record<string, string> = {};

function boardOverlayRuntimeState(outerComponentId: string, item: { id: string; typeId: string }): Record<string, string> {
  const entry = catalogEntryFor(item.typeId);
  if (!entry?.package?.runtimeState && !entry?.boardPackage?.runtimeState) return {};
  const encoded = boardOverlayVisualStatesByKey[`${outerComponentId}:${item.id}`];
  return encoded ? { __runtime_state: encoded } : {};
}
/** Geometria do fio em desenho (`wireRouting.ts`): pontos já fixados + o "L" elástico até o cursor.
 * `state.pendingConnection` guarda só DE ONDE o fio sai; o rascunho nunca sai da Webview. */
let wireDraft: WireDraft | undefined;
let pendingWireDockTarget: DockPort | undefined;
/** Alvo magnético sobre OUTRO fio ou nó (ponto já encaixado) -- clicar ali cria/usa a junção. */
let pendingWireWireTarget: { wireId: string; point: Point } | undefined;
let pendingWireDockIndex: PortDockIndex | undefined;
/** Alcance, em pixels de TELA, para um fio em desenho grudar em outro fio. Menor que o dos pinos
 * (`DOCK_SCREEN_PX`): dá pra passar rente a um fio sem ser capturado por ele. */
const WIRE_DOCK_SCREEN_PX = 8;
let wireSegmentDrag:
  | {
      wireId: string;
      segmentIndex: number;
      axis: "x" | "y";
      startFullPoints: Point[];
      moved: boolean;
    }
  | undefined;
let wireCornerDrag:
  | {
      wireId: string;
      pointIndex: number;
      startFullPoints: Point[];
      moved: boolean;
    }
  | undefined;
let selectedWireSegment:
  | {
      wireId: string;
      segmentIndex: number;
    }
  | undefined;
let selectedWireCorner:
  | {
      wireId: string;
      pointIndex: number;
    }
  | undefined;
/** Um arrasto real (canto/segmento com `drag.moved === true`) dispara um `click` sintético logo
 * depois em alguns navegadores/plataformas mesmo com bastante deslocamento -- sem esta trava, esse
 * clique cairia no novo gesto "clicar num fio sempre inicia uma derivação" (ver
 * `renderWireCornerHandles`/`renderWireSegmentHandles`) e criaria uma junção indesejada logo após
 * mover um fio. Setado no `finish()` de cada arrasto quando `moved===true`, consumido (e resetado)
 * no início do próximo `click`. */
let suppressNextWireInteractionClick = false;
// O clique a suprimir é sempre o do MESMO aperto que terminou o arrasto. Zerar a cada novo aperto
// garante que a flag nunca sobre pra engolir um clique legítimo (ex.: arrasto solto fora da janela).
window.addEventListener("pointerdown", () => { suppressNextWireInteractionClick = false; }, { capture: true });
let simulationStatus: SimulationStatus = "stopped";
/** Taxa real alcançada (ver `messages.ts::simulationRate`) -- `undefined` == sem leitura ainda ou
 * simulação parada, mostra só o rótulo de status sem número junto. */
let simulationRate: number | undefined;
/** Taxa real do relógio virtual do MCU/QEMU (ver `messages.ts::mcuRealTimeRatio`, achado 2026-07-22)
 * -- `undefined` == sem MCU no circuito atual ou sem amostra suficiente ainda. Indicador SEPARADO
 * de `simulationRate`: aquele mede o solver elétrico (pareado ao relógio de parede por design),
 * este mede se o MCU/QEMU (base de `millis()`) está de fato acompanhando o tempo real. */
let mcuRealTimeRatio: number | undefined;
let activePropertyTarget:
  | { kind: "project"; componentId: string }
  | { kind: "project-batch"; componentIds: string[] }
  | { kind: "exposed-internal"; outerComponentId: string; sourceId: string; snapshot: InternalComponentSnapshot; model: WebviewComponentModel }
  | { kind: "text-label"; componentId: string; labelKind: ExternalLabelKind }
  | { kind: "text-label-batch"; labels: { componentId: string; labelKind: ExternalLabelKind }[] }
  | { kind: "exposed-label"; outerComponentId: string; sourceId: string; innerComponentId: string; labelKind: ExternalLabelKind }
  | undefined;
/** Mensagem de rejeição (rule 10/11) da ÚLTIMA tentativa de aplicar um campo em lote -- exibida
 * dentro do próprio diálogo (sem mecanismo de toast/notificação genérico na Webview hoje, ver
 * `applyBatchChange`); limpa ao reabrir/atualizar o diálogo com sucesso. */
let activeBatchPropertyError: string | undefined;
let propertyDialogShowAll = false;
const lasecPlotRuntime = new Map<string, { opened: boolean; clients: number; error?: string }>();
interface SerialLogChunk { direction: "rx" | "tx"; bytes: number[]; }
interface SerialTerminalRuntime {
  opened: boolean; online: boolean; error?: string; receiveFormat: SerialFormat; sendFormat: SerialFormat;
  chunks: SerialLogChunk[]; inputText: string; loadedFile?: Uint8Array; rxActivityUntil?: number; txActivityUntil?: number;
  /** Posição da janela depois de arrastada pela barra de título; `undefined` = centralizada. */
  x?: number; y?: number;
}
const serialTerminalRuntime = new Map<string, SerialTerminalRuntime>();
/** `true` entre `pointerdown` e `pointerup` dentro de uma janela do Serial Terminal. Com a UART
 * despejando dados (ex.: `Serial.println` a cada 50 ms), `renderSerialTerminalWindows` refazia o DOM
 * no meio do clique -- o `click` do "×"/botões nunca chegava e o arrasto perdia o elemento. Enquanto
 * isto vale, o render é só marcado como pendente e roda logo depois do gesto. */
let serialTerminalPointerActive = false;
let serialTerminalRenderPending = false;
interface SerialPortRuntime {
  opened: boolean; online: boolean; error?: string; rxBytes: number; txBytes: number;
  rxActivityUntil: number; txActivityUntil: number;
}
const serialPortRuntime = new Map<string, SerialPortRuntime>();
/** Serial ports present on the PC (COMx, com0com CNCx) for the Serial Port / HART modem port list;
 * the LasecSimul virtual ones (created with the bundled com0com) are marked in the list. */
let hostSerialPorts: string[] = [];
let hostVirtualSerialPorts: string[] = [];
let hostCanCreateVirtualPort = false;
let hostSerialPortsRequestedAt = 0;
let serialTerminalLayer: HTMLDivElement | undefined;
/** Painel "Abrir monitor serial UARTx" de um `QemuDevice` -- réplica visual/funcional do
 * `SerialMonitor` real do SimulIDE (`gui/serial/serialmon.cpp`): painéis Input/Output lado a lado,
 * Pause (descarta bytes recebidos enquanto pausado, igual ao `printIn`/`printOut` reais que fazem
 * `if(m_paused) return;` antes de qualquer coisa), modo de impressão ASCII/HEX/DEC/OCT/BIN, Limpar
 * por painel. Chave = mesma de `mcuSerialMonitorByKey` (`state.ts`, Extension) --
 * `${componentId}:${usartIndex}` ou `${outerComponentId}:${innerComponentId}:${usartIndex}`.
 * `inputBytes`/`outputBytes` são byte-exatos, drenados de `uart{N}_rx_monitor_hex`/
 * `_tx_monitor_hex` (Core, ver doc-comment de `mcuSerialMonitorData`, `messages.ts`) -- mesma
 * separação Entrada/Saída do `SerialMonitor` real do SimulIDE.
 * Caixa de envio (achado 2026-07-22): ao contrário do `send=false` do `SerialMonitor` real do
 * SimulIDE, este ganha escrita -- `requestMcuSerialMonitorWrite` injeta bytes direto no RX real da
 * USART via `uart{N}_rx_inject_hex` (Core), sem exigir fio nenhum (mesmo espírito do resto do
 * monitor). Bytes enviados aparecem no próprio painel "Entrada" (o Core também os injeta em
 * `rxMonitor`, ver `EspAdapter.cpp::usartInjectRxBytes`), então a Webview não precisa ecoá-los
 * localmente. */
interface McuSerialMonitorRuntime {
  label: string; portLabel: string; opened: boolean; online: boolean; error?: string;
  inputBytes: number[]; outputBytes: number[]; printFormat: SerialFormat; paused: boolean;
  /** Caixa de envio (achado 2026-07-22) -- `sendText`/`sendFormat` só existem do lado Webview
   * (mesmo padrão de `SerialTerminalRuntime.inputText`/`sendFormat`); o painel deixou de ser
   * `send=false` puro do SerialMonitor real do SimulIDE, ganhando escrita via
   * `uart{N}_rx_inject_hex` (Core). */
  sendText: string; sendFormat: SerialFormat; canWrite?: boolean;
}
const mcuSerialMonitorRuntime = new Map<string, McuSerialMonitorRuntime>();
let mcuSerialMonitorLayer: HTMLDivElement | undefined;
/** `subsystems`: definições INTERNAS do documento de origem usadas pelos componentes copiados (com as
 * dependências, cópia profunda) -- a colagem em outro documento as importa sem depender da origem. */
let clipboardItems: { components: WebviewComponentModel[]; wires: WebviewWireModel[]; hmiSourceByClipboardId?: Map<string, string>; subsystems?: SubsystemDefinition[] } | undefined;
/** Área de transferência das vistas visuais (docs/62 §13.1): copiar numa Tela/Faceplate e colar em OUTRA
 * vista passa pelo Host. `localClipboardAt` diz se a cópia local é mais nova que a recebida. */
let localClipboardAt = 0;
let sharedVisualClipboard: { at: number; components: WebviewComponentModel[]; faceplateInstanceId?: string } | undefined;
const activePushShortcutIds = new Set<string>();
/** `true` durante QUALQUER gesto de arrastar componente em andamento (mouse ainda pressionado) --
 * mesmo com shell persistente, o render de telemetria pode trocar SVG interno e estado visual no
 * meio de um gesto que depende de `setPointerCapture()`/listeners `pointermove`/`pointerup`.
 * Como `componentReadout`/`wireVoltages` chegam a cada ~50 ms com o padrão de 20 Hz DURANTE a simulação e cada um chama
 * `render()` sem condição, um arrasto em andamento durante a simulação era interrompido a cada
 * poll -- o usuário só conseguia mover um pedacinho por vez, "soltar e começar de novo" a cada
 * ~50 ms com o padrão de 20 Hz (bug relatado 2026-06-30). Enquanto isto for `true`, esses dois handlers pulam o
 * `render()` (ainda atualizam os dados em cache -- a tela só fica "atrasada" até o solte do mouse,
 * que já chama `render()` no fim do gesto). */
let isDraggingComponent = false;
let isDraggingGraphicalOperator = false;

/** Guarda de render concorrente GENÉRICA (UI-1) -- `true` durante QUALQUER gesto de arrastar em
 * andamento (componente OU canto/segmento de fio, ver `wireCornerDrag`/`wireSegmentDrag`), não só
 * componente. Motivo é o mesmo de `isDraggingComponent` (telemetria chegando a cada ~50 ms com o padrão de 20 Hz durante a
 * simulação chamaria `render()` sem condição, atropelando o gesto em andamento) -- antes só cobria
 * arrasto de componente, então um `render()` de telemetria no meio de um arrasto de fio (agora
 * incremental via `updateWireVisual`, ver UI-2/UI-3) reconstruiria o canvas inteiro à toa. */
function isInteractiveGestureInProgress(): boolean {
  return isDraggingComponent || isDraggingGraphicalOperator || wireCornerDrag !== undefined || wireSegmentDrag !== undefined;
}

function serialTerminalLogText(runtime: SerialTerminalRuntime): string {
  return runtime.chunks.map((chunk) => serialFormatBytes(chunk.bytes, runtime.receiveFormat)).join("");
}

/** Mantém a barra de título alcançável: a janela pode sair parcialmente da tela (pra liberar o
 * esquemático), mas nunca a ponto de não dar mais pra pegá-la de volta. */
function clampSerialTerminalPosition(x: number, y: number, width: number): { x: number; y: number } {
  return {
    x: Math.max(60 - width, Math.min(window.innerWidth - 60, x)),
    y: Math.max(0, Math.min(window.innerHeight - 32, y)),
  };
}

function renderSerialTerminalWindows(): void {
  if (!serialTerminalLayer) {
    serialTerminalLayer = document.createElement("div");
    serialTerminalLayer.className = "serial-terminal-layer";
    document.body.appendChild(serialTerminalLayer);
  }
  if (serialTerminalPointerActive) { serialTerminalRenderPending = true; return; }
  serialTerminalRenderPending = false;
  serialTerminalLayer.innerHTML = "";
  for (const [componentId, runtime] of serialTerminalRuntime) {
    if (!runtime.opened) continue;
    const component = state.components.find((entry) => entry.id === componentId);
    if (!component) continue;
    const windowEl = document.createElement("section"); windowEl.className = "serial-terminal-window";
    if (runtime.x !== undefined && runtime.y !== undefined) {
      windowEl.classList.add("serial-terminal-window--placed");
      windowEl.style.left = `${runtime.x}px`; windowEl.style.top = `${runtime.y}px`;
    }
    // <select> fica de fora: o dropdown nativo pode engolir o `pointerup` e deixaria o render travado.
    windowEl.addEventListener("pointerdown", (event) => {
      if (event.button !== 0 || (event.target as HTMLElement).closest("select")) return;
      serialTerminalPointerActive = true;
      const release = () => {
        window.removeEventListener("pointerup", release); window.removeEventListener("pointercancel", release);
        serialTerminalPointerActive = false;
        // Adiado: o `click` é despachado logo após este `pointerup` e precisa achar o botão original.
        if (serialTerminalRenderPending) setTimeout(renderSerialTerminalWindows, 0);
      };
      window.addEventListener("pointerup", release); window.addEventListener("pointercancel", release);
    });
    const title = document.createElement("header"); title.className = "serial-terminal-window__title";
    const identity = document.createElement("strong"); identity.textContent = component.label;
    const status = document.createElement("span"); status.textContent = runtime.error ? `⚠ ${runtime.error}` : runtime.online ? "● Online" : "○ Simulação parada";
    const close = document.createElement("button"); close.textContent = "×"; close.title = "Fechar";
    close.addEventListener("click", () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestToggleSerialTerminal", componentId }));
    title.append(identity, status, close);
    title.addEventListener("pointerdown", (event) => {
      if (event.button !== 0 || event.target === close) return;
      event.preventDefault();
      const rect = windowEl.getBoundingClientRect();
      const offsetX = event.clientX - rect.left;
      const offsetY = event.clientY - rect.top;
      windowEl.classList.add("serial-terminal-window--placed");
      const onMove = (moveEvent: PointerEvent) => {
        const position = clampSerialTerminalPosition(moveEvent.clientX - offsetX, moveEvent.clientY - offsetY, windowEl.offsetWidth);
        // Relê do mapa: um `serialTerminalStatus` no meio do arrasto troca o objeto do runtime.
        const current = serialTerminalRuntime.get(componentId);
        if (current) { current.x = position.x; current.y = position.y; }
        windowEl.style.left = `${position.x}px`; windowEl.style.top = `${position.y}px`;
      };
      const onUp = () => {
        window.removeEventListener("pointermove", onMove);
        window.removeEventListener("pointerup", onUp);
        window.removeEventListener("pointercancel", onUp);
      };
      onMove(event);
      window.addEventListener("pointermove", onMove);
      window.addEventListener("pointerup", onUp);
      window.addEventListener("pointercancel", onUp);
    });

    const receiveBar = document.createElement("div"); receiveBar.className = "serial-terminal-window__toolbar";
    const save = document.createElement("button"); save.textContent = "Salvar log";
    const clearReceive = document.createElement("button"); clearReceive.textContent = "Limpar";
    const receiveSelect = document.createElement("select");
    for (const mode of ["ASCII", "HEX", "DEC", "OCT", "BIN"] as SerialFormat[]) { const option = document.createElement("option"); option.value = mode; option.textContent = mode; option.selected = mode === runtime.receiveFormat; receiveSelect.append(option); }
    save.addEventListener("click", () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestSerialTerminalSaveLog", text: serialTerminalLogText(runtime) }));
    clearReceive.addEventListener("click", () => { runtime.chunks = []; renderSerialTerminalWindows(); });
    receiveSelect.addEventListener("change", () => { runtime.receiveFormat = receiveSelect.value as SerialFormat; renderSerialTerminalWindows(); });
    receiveBar.append(save, clearReceive, document.createTextNode("Formato:"), receiveSelect);
    const output = document.createElement("pre"); output.className = "serial-terminal-window__output";
    for (const chunk of runtime.chunks) { const span = document.createElement("span"); span.className = `serial-terminal-window__${chunk.direction}`; span.textContent = serialFormatBytes(chunk.bytes, runtime.receiveFormat); output.append(span); }

    const sendBar = document.createElement("div"); sendBar.className = "serial-terminal-window__toolbar";
    const load = document.createElement("button"); load.textContent = "Carregar arquivo";
    const clearSend = document.createElement("button"); clearSend.textContent = "Limpar";
    const sendButton = document.createElement("button"); sendButton.textContent = "Enviar";
    const sendSelect = document.createElement("select");
    for (const mode of ["ASCII", "HEX", "DEC", "OCT", "BIN"] as SerialFormat[]) { const option = document.createElement("option"); option.value = mode; option.textContent = mode; option.selected = mode === runtime.sendFormat; sendSelect.append(option); }
    const input = document.createElement("textarea"); input.className = "serial-terminal-window__input";
    if (runtime.loadedFile) { runtime.inputText = runtime.sendFormat === "ASCII" ? new TextDecoder().decode(runtime.loadedFile) : serialFormatBytes([...runtime.loadedFile], runtime.sendFormat); runtime.loadedFile = undefined; }
    input.value = runtime.inputText;
    input.addEventListener("input", () => { runtime.inputText = input.value; });
    const error = document.createElement("div"); error.className = "serial-terminal-window__error";
    load.addEventListener("click", () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestSerialTerminalLoadFile", componentId }));
    clearSend.addEventListener("click", () => { input.value = ""; runtime.inputText = ""; });
    sendSelect.addEventListener("change", () => { runtime.sendFormat = sendSelect.value as SerialFormat; });
    sendButton.addEventListener("click", () => {
      try {
        const bytes = parseSerialInput(input.value, runtime.sendFormat);
        if (!bytes.byteLength) return;
        runtime.chunks.push({ direction: "tx", bytes: [...bytes] }); runtime.txActivityUntil = Date.now() + 180;
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestSerialTerminalWrite", componentId, dataHex: Array.from(bytes).map((byte) => byte.toString(16).padStart(2, "0")).join("") });
        render(); renderSerialTerminalWindows();
      } catch (cause) { error.textContent = cause instanceof Error ? cause.message : String(cause); }
    });
    sendBar.append(load, clearSend, sendButton, document.createTextNode("Formato:"), sendSelect);
    windowEl.append(title, receiveBar, output, sendBar, input, error); serialTerminalLayer.append(windowEl);
    output.scrollTop = output.scrollHeight;
  }
}

function renderMcuSerialMonitorWindows(): void {
  if (!mcuSerialMonitorLayer) {
    mcuSerialMonitorLayer = document.createElement("div");
    mcuSerialMonitorLayer.className = "mcu-serial-monitor-layer";
    document.body.appendChild(mcuSerialMonitorLayer);
  }
  mcuSerialMonitorLayer.innerHTML = "";
  for (const [key, runtime] of mcuSerialMonitorRuntime) {
    if (!runtime.opened) continue;
    const windowEl = document.createElement("section"); windowEl.className = "mcu-serial-monitor-window";
    const title = document.createElement("header"); title.className = "mcu-serial-monitor-window__title";
    const identity = document.createElement("strong"); identity.textContent = `${runtime.label} — ${runtime.portLabel}`;
    const status = document.createElement("span"); status.textContent = runtime.error ? `⚠ ${runtime.error}` : runtime.online ? "● Online" : "○ Simulação parada";
    const close = document.createElement("button"); close.textContent = "×"; close.title = "Fechar";
    close.addEventListener("click", () => {
      runtime.opened = false;
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestCloseMcuSerialMonitor", key });
      renderMcuSerialMonitorWindows();
    });
    title.append(identity, status, close);

    const toolbar = document.createElement("div"); toolbar.className = "mcu-serial-monitor-window__toolbar";
    const pause = document.createElement("button"); pause.textContent = runtime.paused ? "Retomar" : "Pausar";
    pause.addEventListener("click", () => { runtime.paused = !runtime.paused; renderMcuSerialMonitorWindows(); });
    const formatLabel = document.createElement("span"); formatLabel.textContent = "Formato:";
    const formatSelect = document.createElement("select");
    for (const mode of ["ASCII", "HEX", "DEC", "OCT", "BIN"] as SerialFormat[]) { const option = document.createElement("option"); option.value = mode; option.textContent = mode; option.selected = mode === runtime.printFormat; formatSelect.append(option); }
    formatSelect.addEventListener("change", () => { runtime.printFormat = formatSelect.value as SerialFormat; renderMcuSerialMonitorWindows(); });
    toolbar.append(pause, formatLabel, formatSelect);

    const panels = document.createElement("div"); panels.className = "mcu-serial-monitor-window__panels";
    const makePanel = (heading: string, bytes: number[], onClear: () => void): HTMLDivElement => {
      const panel = document.createElement("div"); panel.className = "mcu-serial-monitor-window__panel";
      const bar = document.createElement("div"); bar.className = "mcu-serial-monitor-window__panel-bar";
      const clear = document.createElement("button"); clear.textContent = "Limpar";
      clear.addEventListener("click", () => { onClear(); renderMcuSerialMonitorWindows(); });
      const label = document.createElement("span"); label.textContent = heading;
      bar.append(clear, label);
      const output = document.createElement("pre"); output.className = "mcu-serial-monitor-window__output";
      output.textContent = serialFormatBytes(bytes, runtime.printFormat);
      panel.append(bar, output);
      requestAnimationFrame(() => { output.scrollTop = output.scrollHeight; });
      return panel;
    };
    panels.append(
      makePanel(" Entrada", runtime.inputBytes, () => { runtime.inputBytes = []; }),
      makePanel(" Saída", runtime.outputBytes, () => { runtime.outputBytes = []; }),
    );

    const sendBar = document.createElement("div"); sendBar.className = "mcu-serial-monitor-window__toolbar";
    const clearSend = document.createElement("button"); clearSend.textContent = "Limpar";
    const sendButton = document.createElement("button"); sendButton.textContent = "Enviar";
    const sendSelect = document.createElement("select");
    for (const mode of ["ASCII", "HEX", "DEC", "OCT", "BIN"] as SerialFormat[]) { const option = document.createElement("option"); option.value = mode; option.textContent = mode; option.selected = mode === runtime.sendFormat; sendSelect.append(option); }
    const input = document.createElement("textarea"); input.className = "mcu-serial-monitor-window__input";
    input.value = runtime.sendText;
    if (runtime.canWrite === false) {
      input.disabled = sendButton.disabled = sendSelect.disabled = clearSend.disabled = true;
      input.placeholder = "Observacao dos bytes; envio pelo monitor ainda indisponivel.";
    }
    input.addEventListener("input", () => { runtime.sendText = input.value; });
    const sendError = document.createElement("div"); sendError.className = "mcu-serial-monitor-window__error";
    clearSend.addEventListener("click", () => { input.value = ""; runtime.sendText = ""; });
    sendSelect.addEventListener("change", () => { runtime.sendFormat = sendSelect.value as SerialFormat; });
    sendButton.addEventListener("click", () => {
      if (runtime.canWrite === false) return;
      try {
        const bytes = parseSerialInput(input.value, runtime.sendFormat);
        if (!bytes.byteLength) return;
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestMcuSerialMonitorWrite", key, dataHex: Array.from(bytes).map((byte) => byte.toString(16).padStart(2, "0")).join("") });
        sendError.textContent = "";
      } catch (cause) { sendError.textContent = cause instanceof Error ? cause.message : String(cause); }
    });
    sendBar.append(clearSend, sendButton, document.createTextNode("Formato:"), sendSelect);

    windowEl.append(title, toolbar, panels, sendBar, input, sendError);
    mcuSerialMonitorLayer.append(windowEl);
  }
}

/** Seleção múltipla de rótulos externos (id/value) -- pedido real: "preciso selecionar vários textos
 * independentemente dos pinos". Array (não `Set`) pra preservar ORDEM de seleção real, mesmo
 * contrato de `state.selectedComponentIds` (ver `selectedComponentsInSelectionOrder`) -- alinhar/
 * distribuir precisam de "primeiro"/"último" selecionado, nunca ordem de cena. Convive lado a lado
 * com `state.selectedComponentIds` (NUNCA um substitui o outro) -- mistura rótulo+componente na
 * mesma seleção é suportada (pedido real: "rótulos + componentes juntos"). */
let selectedTextLabels: { componentId: string; kind: ExternalLabelKind }[] = [];
/** Dial com foco próprio, equivalente ao foco do QGraphicsProxyWidget/QDial no SimulIDE. */
let activeDialComponentId: string | undefined;

// Modo de posicionamento de componente (SimulIDE-style: clicar na paleta → mover → clicar no canvas).
let placingTypeId: string | null = null;
let placementGhostEl: HTMLElement | null = null;


/** Ponto ÚNICO de indireção pra "a cena que o motor genérico está editando" -- Modo Subcircuito
 * continua sendo `state.components` (circuito interno real); Modo Símbolo/Ícone passam a ser
 * `state.symbolElements`/`state.iconElements` (elementos gráficos + pinos externos, NUNCA
 * misturados a `components[]`). Operações específicas de fio/topologia (que só existem no circuito
 * real) e de simulação/telemetria continuam usando `state.components` diretamente -- só as
 * operações genéricas de cena (seleção, hit-test, arrastar, girar, painel de propriedades, copiar/
 * colar, apagar, undo/redo, z-order, adicionar item da paleta, zoom/exportar) passam por aqui. */
function activeSceneComponents(): WebviewComponentModel[] {
  if (subcircuitEditorMode === "hmi") return hmiSceneComponents();
  if (subcircuitEditorMode === "symbol") return state.symbolElements;
  if (subcircuitEditorMode === "icon") return state.iconElements;
  return state.components;
}

/** Companheiro de `activeSceneComponents()` pra toda operação que SUBSTITUI o array inteiro (nunca
 * muta os objetos individuais em-lugar) -- escreve de volta na mesma seção que `activeSceneComponents()`
 * leria, conforme o modo atual. */
function setActiveSceneComponents(next: WebviewComponentModel[]): void {
  if (subcircuitEditorMode === "hmi") {
    hmiSceneCache = { pageId: selectedHmiPageId ?? "", elements: next, sourceByElementId: hmiSceneCache?.sourceByElementId ?? new Map() };
    commitHmiSceneToPage();
  } else if (subcircuitEditorMode === "symbol") {
    state = { ...state, symbolElements: next };
  } else if (subcircuitEditorMode === "icon") {
    state = { ...state, iconElements: next };
  } else {
    state = { ...state, components: next };
  }
}

function hmiPageForEditing() {
  const app = state.hmiApplication;
  if (!app?.pages.length) return undefined;
  const page = app.pages.find((entry) => entry.id === selectedHmiPageId) ?? app.pages.find((entry) => entry.id === app.startPageId) ?? app.pages[0];
  if (page) selectedHmiPageId = page.id;
  return page;
}

function hmiSceneComponents(): WebviewComponentModel[] {
  const page = hmiPageForEditing();
  if (!page) return [];
  if (hmiSceneCache?.pageId === page.id) return hmiSceneCache.elements;
  const sourceByElementId = new Map<string, string>();
  const elements = page.elements.flatMap((item) => {
    const source = item.componentId ? state.components.find((component) => component.id === item.componentId) : undefined;
    const typeId = source?.typeId ?? item.typeId;
    if (!typeId || (!source && !typeId.startsWith("graphics."))) return [];
    if (source) sourceByElementId.set(item.id, source.id);
    const catalogEntry = catalogEntryFor(typeId);
    const properties = { ...(source?.properties ?? catalogEntry?.defaultProperties ?? {}), ...(item.properties ?? {}) };
    if (typeId === MATH_ACTIVITY_TYPE_ID) {
      // A definição da atividade manda: o campo "Planta" do Inspector nasce com o que ela já usa.
      const plant = activityFromProperties(properties)?.plantComponentId;
      properties.plantComponentId = typeof plant === "string" ? plant : "";
    }
    // Caixa natural com as MESMAS propriedades da cena (largura/altura próprias do elemento incluídas):
    // `commitHmiSceneToPage` mede com elas, e medir aqui com as do catálogo dobrava o tamanho a cada
    // ida e volta página -> cena -> página (bug visto ao a Webview da Tela HMI renascer no Undock).
    const naturalBox = componentBox(typeId, properties);
    if (item.visual.width > 0 && naturalBox.width > 0) properties.__simulideSceneScaleX = item.visual.width / naturalBox.width;
    if (item.visual.height > 0 && naturalBox.height > 0) properties.__simulideSceneScaleY = item.visual.height / naturalBox.height;
    return [{
      ...(source ?? {}),
      id: item.id,
      typeId,
      label: item.label ?? source?.label ?? catalogEntry?.label ?? typeId,
      x: item.visual.x,
      y: item.visual.y,
      rotation: item.visual.rotation ?? source?.rotation ?? 0,
      pins: [],
      locked: false,
      hiddenByUser: false,
      properties,
    } as WebviewComponentModel];
  });
  hmiSceneCache = { pageId: page.id, elements, sourceByElementId };
  if (visualRole && state.hmiApplication && JSON.stringify(state.hmiApplication) === lastSentVisualDocumentKey) {
    // Cena montada a partir do documento do Host, sem edição local pendente: a forma normalizada
    // (caixas, propriedades completas) vira a referência -- senão a 1ª gravação depois de cada
    // `init` (ex.: a Webview renasce ao desacoplar) chegaria ao Host como uma edição fantasma.
    commitHmiSceneToPage();
    lastSentVisualDocumentKey = JSON.stringify(state.hmiApplication);
  }
  return elements;
}

function commitHmiSceneToPage(): void {
  if (subcircuitEditorMode !== "hmi" || !hmiSceneCache?.pageId || !state.hmiApplication) return;
  const currentPage = state.hmiApplication.pages.find((page) => page.id === hmiSceneCache!.pageId);
  if (!currentPage) return;
  const elements: HmiPageElement[] = hmiSceneCache.elements.flatMap<HmiPageElement>((component): HmiPageElement[] => {
    const componentId = hmiSceneCache!.sourceByElementId.get(component.id);
    const box = componentBox(component.typeId, component.properties);
    const properties = { ...component.properties };
    delete properties.__simulideSceneScaleX;
    delete properties.__simulideSceneScaleY;
    const visual = { x: component.x, y: component.y, width: box.width, height: box.height, rotation: component.rotation };
    if (!componentId) return [{ id: component.id, typeId: component.typeId, label: component.label, properties, visual }];
    const source = state.components.find((entry) => entry.id === componentId);
    if (!source) return [];
    const propertyOverrides = Object.fromEntries(Object.entries(properties).filter(([key, value]) =>
      JSON.stringify(value) !== JSON.stringify(source.properties[key])));
    return [{ id: component.id, componentId, ...(component.label !== source.label ? { label: component.label } : {}),
      ...(Object.keys(propertyOverrides).length > 0 ? { properties: propertyOverrides } : {}), visual }];
  });
  const renderedElementIds = new Set(elements.map((element) => element.id));
  const orphanReferences = currentPage.elements.filter((element) => element.componentId &&
    !state.components.some((component) => component.id === element.componentId) && !renderedElementIds.has(element.id));
  const pageElements = [...elements, ...orphanReferences];
  const pages = state.hmiApplication.pages.map((page) => page.id === currentPage.id ? { ...page, elements: pageElements } : page);
  state = { ...state, hmiApplication: { ...state.hmiApplication, pages } };
}

/** Traduz `subcircuitEditorMode` ("circuit"|"symbol"|"icon") pro vocabulário do modelo canônico do
 * host (`core/schematicModel.ts::ElementScope`, "schematic"|"symbol"|"icon") -- usado pelos verbos
 * IPC que precisam informar EXPLICITAMENTE em qual cena operar (`requestInsertItems`), já que o host
 * não pode adivinhar isso a partir de ids ainda inexistentes (itens recém-colados/duplicados). */
function currentElementScope(): "schematic" | "symbol" | "icon" {
  return subcircuitEditorMode === "symbol" || subcircuitEditorMode === "icon" ? subcircuitEditorMode : "schematic";
}

/** Troca o modo do editor de subcircuito -- NUNCA salva, NUNCA recarrega o documento, NUNCA
 * fecha/reabre a Webview (requisito explícito do pedido original); só troca qual array o motor
 * genérico enxerga e re-renderiza. Cancela ferramenta ativa/seleção (mesmo padrão de
 * `setSubcircuitBoardMode`) pra nunca deixar um draft de fio ou posicionamento pendente apontando
 * pra uma cena que está prestes a sumir da tela. Reseta o histórico de undo/redo -- as 3 cenas são
 * conteúdos INDEPENDENTES (túneis/componentes reais vs. formas do símbolo vs. formas do ícone);
 * sem isto, desfazer logo após trocar de modo comparia contra o baseline da cena ANTERIOR. */
function setSubcircuitEditorMode(mode: SubcircuitEditorMode): void {
  if (visualRole && mode !== "hmi") return;
  if (mode === "hmi" && !state.hmiApplication?.pages.length) return;
  if (mode !== "hmi" && !state.subcircuitEditingContext && subcircuitEditorMode !== "hmi") return;
  if (mode === subcircuitEditorMode) return;
  if (subcircuitEditorMode === "hmi") commitHmiSceneToPage();
  hmiPresentationMode = false;
  cancelActiveTool();
  clearSelection();
  subcircuitEditorMode = mode;
  hmiSceneCache = undefined;
  resetUndoHistory(mainUndoHistory);
  render();
  // Centraliza e enquadra automaticamente a cena inteira sempre que o modo troca (pedido original:
  // "ao abrir Subcircuito, Símbolo ou Ícone, centralize o conteúdo e aplique Ajustar zoom a tudo") --
  // cada modo é uma cena INDEPENDENTE (circuito real vs. formas do Símbolo vs. do Ícone, seção
  // "Refatoração Subcircuito/Símbolo/Ícone" acima), então o viewport da cena anterior quase nunca faz
  // sentido pra próxima.
  zoomToFitAllDeferred();
}

const DEFAULT_SYMBOL_CANVAS = { width: 56, height: 40, border: true };

function regenerateCurrentGenericSymbol(): void {
  state = regenerateGenericSubcircuitState(state, newComponentId);
}

function setSubcircuitSymbolMode(mode: "generic" | "custom"): void {
  if (!state.subcircuitEditingContext || state.symbolMode === mode) return;
  if (mode === "generic" && state.symbolElements.length > 0 && !window.confirm(t("replaceCustomEncapsulation"))) {
    render();
    return;
  }
  state = { ...state, symbolMode: mode };
  if (mode === "generic") regenerateCurrentGenericSymbol();
  persistState();
  render();
  zoomToFitAllDeferred();
}

/** Cria um novo pino no Modo Símbolo -- ação dedicada (comando/botão), nunca um typeId comum da
 * paleta (pedido original: "sem typeId de pino na paleta geral"). Cria o pino + seu túnel interno
 * OBRIGATÓRIO atomicamente (`symbolElements`+`components`, nunca um sem o outro) -- puramente local
 * (sem round-trip pro host: Símbolo/Ícone nunca têm presença no Core, mesmo padrão de
 * `componentsToAddForTypeId`/paleta). Garante que o CANVAS do Símbolo existe (`state.symbolCanvas`)
 * -- sem isto, um pino criado antes de qualquer Símbolo ser autorado se perderia ao salvar
 * (`writeSubcircuitEditingSessionBack` só grava `symbol` quando `symbolCanvas` está definido). */
function createSymbolPinCommand(): void {
  if (subcircuitEditorMode !== "symbol") return;
  const pinId = newComponentId();
  const tunnelId = newComponentId();
  const pinComponentId = newComponentId();
  const length = 8;
  const box = Math.max(14, length * 2 + 6);
  const pinElement: WebviewComponentModel = {
    id: pinComponentId,
    typeId: SYMBOL_PIN_TYPE_ID,
    label: pinId,
    x: -box / 2,
    y: -box / 2,
    rotation: 0, // desenho canônico (lead pra +X) -- posição/rotação iniciais arbitrárias, o usuário ajusta arrastando
    pins: [],
    properties: { pinId, length },
  };
  const tunnelComponent: WebviewComponentModel = {
    id: tunnelId,
    typeId: TUNNEL_TYPE_ID,
    label: pinId,
    x: 0,
    y: 0,
    rotation: 0,
    pins: [],
    properties: { name: pinId, pinId },
  };
  state = {
    ...state,
    symbolCanvas: state.symbolCanvas ?? DEFAULT_SYMBOL_CANVAS,
    symbolElements: [...state.symbolElements, pinElement],
    components: [...state.components, tunnelComponent],
    selectedComponentIds: [pinComponentId],
    selectedWireIds: [],
  };
  regenerateCurrentGenericSymbol();
  persistState();
  render();
}

/** Cria um túnel ADICIONAL pro pino `pinComponentId` -- ação explícita, distinta da criação do
 * próprio pino (pedido original). Mesmo `pinId`/nome do pino (identidade elétrica compartilhada,
 * união automática pelo Core por nome -- nenhuma mudança no Core precisa disso). */
function createAdditionalTunnelCommand(pinComponentId: string): void {
  const pinElement = state.symbolElements.find((element) => element.id === pinComponentId);
  const pinId = typeof pinElement?.properties.pinId === "string" ? pinElement.properties.pinId : undefined;
  if (!pinId) return;
  const tunnelComponent: WebviewComponentModel = {
    id: newComponentId(),
    typeId: TUNNEL_TYPE_ID,
    label: pinId,
    x: 0,
    y: 0,
    rotation: 0,
    pins: [],
    properties: { name: pinId, pinId },
  };
  state = { ...state, components: [...state.components, tunnelComponent] };
  persistState();
  render();
}

/** Alterna a exposição de um componente interno no Símbolo (absorve "Modo Placa") -- toggle
 * dedicado por componente (pedido original: "por-componente, primário", diálogo em lote pode
 * continuar existindo à parte). Puramente local: `exposedComponents[]` já é um campo comum de
 * `WebviewProjectState`, sincronizado pelo mecanismo genérico `projectChanged` (sem verbo IPC
 * novo). Posição/rotação/escala/camada iniciais são um palpite razoável (origem, escala 1, camada no
 * topo) -- ajustáveis depois arrastando a projeção no Modo Símbolo. */
/** Posição padrão pra uma exposição RECÉM-marcada -- empilha à DIREITA do canvas do Símbolo (mesmo
 * princípio de `fallbackBoardVisualPosition`, usado pelo overlay na instância já colocada), nunca em
 * cima do corpo/fundo do Símbolo. Sem isto, uma exposição nova nascia em (0,0) -- quase sempre DENTRO
 * da foto/corpo real, um componente de tamanho nativo (ex: o MCU inteiro, 120x120) cobrindo boa parte
 * de um Símbolo bem menor (ex: 88x176 do ESP32 DevKitC) por padrão, parecendo que "o Símbolo inteiro
 * virou o componente exposto" antes do usuário sequer arrastar/redimensionar pra posição final. */
function fallbackExposedComponentPosition(index: number): { x: number; y: number } {
  const canvasWidth = state.symbolCanvas?.width ?? 0;
  return { x: canvasWidth + 16, y: 8 + index * 64 };
}

function toggleExposedComponentCommand(componentId: string): void {
  const alreadyExposed = state.exposedComponents.some((entry) => entry.componentId === componentId);
  if (alreadyExposed) {
    state = { ...state, exposedComponents: state.exposedComponents.filter((entry) => entry.componentId !== componentId) };
  } else {
    const maxLayer = state.exposedComponents.reduce((max, entry) => Math.max(max, entry.layer), -1);
    const position = fallbackExposedComponentPosition(state.exposedComponents.length);
    state = {
      ...state,
      exposedComponents: [
        ...state.exposedComponents,
        { componentId, x: position.x, y: position.y, rotation: 0, flipH: false, flipV: false, scale: 1, layer: maxLayer + 1 },
      ],
    };
  }
  persistState();
  render();
}

/** Reconcilia `state.exposedComponents[]` inteiro contra um conjunto de ids selecionados de uma vez
 * (diálogo "Selecionar Componentes Expostos" abaixo) -- entradas que já existiam e continuam
 * selecionadas ficam INTOCADAS (posição/rotação/escala já ajustadas pelo usuário sobrevivem); só
 * adiciona as novas (mesma posição padrão de `toggleExposedComponentCommand`) e remove as
 * desmarcadas. Espelha `applyExposedSelection` (`subcircuitBoardMode.ts`, removido) -- mesmo
 * princípio, adaptado pro array `exposedComponents[]` em vez do campo plano `component.exposed`. */
function applyExposedComponentSelection(selectedIds: ReadonlySet<string>): void {
  const kept = state.exposedComponents.filter((entry) => selectedIds.has(entry.componentId));
  const keptIds = new Set(kept.map((entry) => entry.componentId));
  let maxLayer = kept.reduce((max, entry) => Math.max(max, entry.layer), -1);
  const added = [...selectedIds]
    .filter((id) => !keptIds.has(id))
    .map((componentId, index) => {
      const position = fallbackExposedComponentPosition(kept.length + index);
      maxLayer += 1;
      return { componentId, x: position.x, y: position.y, rotation: 0 as const, flipH: false, flipV: false, scale: 1, layer: maxLayer };
    });
  state = { ...state, exposedComponents: [...kept, ...added] };
  persistState();
  render();
}

/** Alterna se `componentId` exporta suas propriedades pro submenu "Propriedades" da instância do
 * subcircuito no schematic principal -- INDEPENDENTE de `state.exposedComponents` (pedido real:
 * "componente exposto e propriedade exportada devem ser conceitos independentes"). Sem
 * posição/rotação/escala (não é uma apresentação visual), só um id numa lista. */
function toggleExportedPropertyCommand(componentId: string): void {
  const alreadyExported = state.exportedPropertyComponentIds.includes(componentId);
  state = {
    ...state,
    exportedPropertyComponentIds: alreadyExported
      ? state.exportedPropertyComponentIds.filter((id) => id !== componentId)
      : [...state.exportedPropertyComponentIds, componentId],
  };
  persistState();
  render();
}

/** Reconcilia `state.exportedPropertyComponentIds` inteiro contra um conjunto de ids selecionados
 * de uma vez (diálogo "Selecionar Propriedades Exportadas" abaixo) -- mesmo princípio de
 * `applyExposedComponentSelection`, mais simples (sem posição/rotação/escala pra preservar). */
function applyExportedPropertySelection(selectedIds: ReadonlySet<string>): void {
  state = { ...state, exportedPropertyComponentIds: [...selectedIds] };
  persistState();
  render();
}

/** "Selecione os Componentes Expostos" -- diálogo de seleção em lote (absorve "Modo Placa", mesmo
 * princípio de `openExposedComponentsDialog`/`subcircuitBoardMode.ts`, removido nesta refatoração
 * mas trazido de volta a pedido do usuário: o toggle por-componente do menu de contexto -- seção
 * `exposeComponentMenuItems` -- continua existindo, mas só dentro do Modo Subcircuito; este diálogo
 * é o caminho pra fazer a mesma coisa SEM sair do Modo Símbolo, vendo todos de uma vez). Lista todo
 * componente interno não-oculto (`state.components`, nunca `activeSceneComponents()` -- exposição só
 * faz sentido pro circuito real, independente de qual cena está sendo editada agora). */
function openExposedComponentsDialog(): void {
  if (!state.subcircuitEditingContext) return;
  const dialog = document.createElement("dialog");
  dialog.className = "exposed-components-dialog";
  const form = document.createElement("form");
  form.method = "dialog";
  form.className = "exposed-components-form";
  const title = document.createElement("h2");
  title.textContent = t("exposedComponentsDialogTitle");
  form.appendChild(title);
  const list = document.createElement("div");
  list.className = "exposed-components-list";
  const choices = new Map<string, HTMLInputElement>();
  const currentlyExposed = new Set(state.exposedComponents.map((entry) => entry.componentId));
  for (const component of state.components.filter((entry) => !entry.hidden)) {
    const row = document.createElement("label");
    row.className = "exposed-components-row";
    const input = document.createElement("input");
    input.type = "checkbox";
    input.checked = currentlyExposed.has(component.id);
    choices.set(component.id, input);
    const text = document.createElement("span");
    text.textContent = `${component.label} (${component.id})${catalogEntryFor(component.typeId)?.graphical === true ? "" : ` ${t("notGraphicalHint")}`}`;
    row.append(input, text);
    list.appendChild(row);
  }
  form.appendChild(list);
  const actions = document.createElement("div");
  actions.className = "exposed-components-actions";
  const selectAll = document.createElement("button");
  selectAll.type = "button"; selectAll.textContent = t("exposedComponentsSelectAll");
  selectAll.onclick = () => choices.forEach((input) => { input.checked = true; });
  const clearAll = document.createElement("button");
  clearAll.type = "button"; clearAll.textContent = t("exposedComponentsClearAll");
  clearAll.onclick = () => choices.forEach((input) => { input.checked = false; });
  const cancel = document.createElement("button");
  cancel.type = "button"; cancel.textContent = t("exposedComponentsCancel"); cancel.onclick = () => dialog.close("cancel");
  const confirm = document.createElement("button");
  confirm.type = "submit"; confirm.value = "confirm"; confirm.textContent = t("exposedComponentsConfirm");
  actions.append(selectAll, clearAll, cancel, confirm);
  form.appendChild(actions);
  dialog.appendChild(form);
  dialog.addEventListener("close", () => {
    if (dialog.returnValue === "confirm") {
      applyExposedComponentSelection(new Set([...choices].filter(([, input]) => input.checked).map(([id]) => id)));
    }
    dialog.remove();
  });
  document.body.appendChild(dialog);
  dialog.showModal();
}

/** "Selecionar Propriedades Exportadas" -- diálogo de seleção em lote pro NOVO conceito
 * `exportedPropertyComponentIds`, INDEPENDENTE de "Selecione os Componentes Expostos" acima (pedido
 * real: "crie o recurso de poder selecionar quais componentes terão suas propriedades exportadas na
 * área de edição do subcircuito"). Mesma UI/CSS de `openExposedComponentsDialog` (reaproveitadas,
 * conceito irmão) -- lista TODO componente interno não-oculto, sem distinção `graphical` (exportar
 * propriedades não depende de aparência visual, diferente de "exposto"). */
function openExportedPropertiesDialog(): void {
  if (!state.subcircuitEditingContext) return;
  const dialog = document.createElement("dialog");
  dialog.className = "exposed-components-dialog";
  const form = document.createElement("form");
  form.method = "dialog";
  form.className = "exposed-components-form";
  const title = document.createElement("h2");
  title.textContent = t("exportedPropertiesDialogTitle");
  form.appendChild(title);
  const list = document.createElement("div");
  list.className = "exposed-components-list";
  const choices = new Map<string, HTMLInputElement>();
  const currentlyExported = new Set(state.exportedPropertyComponentIds);
  for (const component of state.components.filter((entry) => !entry.hidden)) {
    const row = document.createElement("label");
    row.className = "exposed-components-row";
    const input = document.createElement("input");
    input.type = "checkbox";
    input.checked = currentlyExported.has(component.id);
    choices.set(component.id, input);
    const text = document.createElement("span");
    text.textContent = `${component.label} (${component.id})`;
    row.append(input, text);
    list.appendChild(row);
  }
  form.appendChild(list);
  const actions = document.createElement("div");
  actions.className = "exposed-components-actions";
  const selectAll = document.createElement("button");
  selectAll.type = "button"; selectAll.textContent = t("exposedComponentsSelectAll");
  selectAll.onclick = () => choices.forEach((input) => { input.checked = true; });
  const clearAll = document.createElement("button");
  clearAll.type = "button"; clearAll.textContent = t("exposedComponentsClearAll");
  clearAll.onclick = () => choices.forEach((input) => { input.checked = false; });
  const cancel = document.createElement("button");
  cancel.type = "button"; cancel.textContent = t("exposedComponentsCancel"); cancel.onclick = () => dialog.close("cancel");
  const confirm = document.createElement("button");
  confirm.type = "submit"; confirm.value = "confirm"; confirm.textContent = t("exposedComponentsConfirm");
  actions.append(selectAll, clearAll, cancel, confirm);
  form.appendChild(actions);
  dialog.appendChild(form);
  dialog.addEventListener("close", () => {
    if (dialog.returnValue === "confirm") {
      applyExportedPropertySelection(new Set([...choices].filter(([, input]) => input.checked).map(([id]) => id)));
    }
    dialog.remove();
  });
  document.body.appendChild(dialog);
  dialog.showModal();
}

const propertyDialog = document.createElement("dialog");
propertyDialog.className = "property-dialog";
document.body.appendChild(propertyDialog);
propertyDialog.addEventListener("click", (event) => {
  if (event.target === propertyDialog) propertyDialog.close();
});
propertyDialog.addEventListener("close", () => {
  activePropertyTarget = undefined;
  propertyDialog.className = "property-dialog";
});

// The property editor is part of the schematic itself.  It does not depend on
// VS Code's auxiliary sidebar, so selection and editing remain in one surface.
const propertyDock = document.createElement("aside");
propertyDock.className = "property-dock";
document.body.appendChild(propertyDock);
let propertyDockWidth = 340;
// A representação é uma preferência de edição da sessão, não outro valor de
// dispositivo: o Core continua recebendo sempre o número canônico.  Mantê-la
// por componente faz o mesmo botão controlar os códigos das variáveis HART e
// os campos internos do perfil que aparecem na folha acima delas.
type HartPresentation = "human" | "hex";
const hartPresentationByComponentId = new Map<string, HartPresentation>();
function hartPresentationFor(component: WebviewComponentModel): HartPresentation {
  return hartPresentationByComponentId.get(component.id) ?? "human";
}
function toggleHartPresentation(component: WebviewComponentModel): void {
  hartPresentationByComponentId.set(component.id, hartPresentationFor(component) === "human" ? "hex" : "human");
  renderPropertyDock();
  refreshOpenPropertyDialog();
}

type HartTextWireCodec = "packed8" | "packed16" | "packed24" | "latin1_32" | "deviceId" | "text";
const hartTextWireCodecByProperty: Readonly<Record<string, HartTextWireCodec>> = {
  // These four are actual HART on-wire fields, not a cosmetic UTF-8 view.
  tag: "packed8", message: "packed24", descriptor: "packed16", longTag: "latin1_32",
  // The device identifier is already persisted as its three-byte hexadecimal
  // identity. The remaining strings are still reversible byte views so HEX
  // truly applies to every editable field in the HART group.
  uniqueId: "deviceId", unit: "text", profileId: "text",
};

function hartHexBytes(bytes: readonly number[]): string {
  return bytes.map((byte) => byte.toString(16).toUpperCase().padStart(2, "0")).join(" ");
}
function hartParseHexBytes(value: string): number[] | undefined {
  const normalized = value.trim().replace(/^0x/i, "").replace(/[\s:_-]/g, "");
  if (!normalized || normalized.length % 2 !== 0 || /[^0-9a-f]/i.test(normalized)) return undefined;
  const bytes: number[] = [];
  for (let index = 0; index < normalized.length; index += 2) bytes.push(Number.parseInt(normalized.slice(index, index + 2), 16));
  return bytes;
}
function hartEncodePackedText(text: string, charCount: number): number[] {
  const six = Array.from({ length: charCount }, (_, index) => {
    const code = (text[index] ?? " ").toUpperCase().charCodeAt(0);
    return code >= 0x20 && code <= 0x5F ? code & 0x3F : 0;
  });
  const bytes = Array.from({ length: Math.ceil(charCount * 6 / 8) }, () => 0);
  let bitPos = 0;
  for (const value of six) for (let bit = 5; bit >= 0; bit -= 1) {
    if ((value & (1 << bit)) !== 0) bytes[Math.floor(bitPos / 8)]! |= 1 << (7 - (bitPos % 8));
    bitPos += 1;
  }
  return bytes;
}
function hartDecodePackedText(bytes: readonly number[]): string {
  let bitPos = 0;
  let text = "";
  for (let index = 0; index < Math.floor(bytes.length * 8 / 6); index += 1) {
    let six = 0;
    for (let bit = 0; bit < 6; bit += 1) {
      six = (six << 1) | ((bytes[Math.floor(bitPos / 8)]! >> (7 - (bitPos % 8))) & 1);
      bitPos += 1;
    }
    text += String.fromCharCode(six < 0x20 ? six + 0x40 : six);
  }
  return text.trimEnd();
}
function hartTextAsHex(value: unknown, codec: HartTextWireCodec): string {
  const text = String(value ?? "");
  if (codec === "deviceId") return `0x${text.replace(/[^0-9a-f]/gi, "").toUpperCase().padStart(6, "0").slice(-6)}`;
  if (codec === "packed8") return hartHexBytes(hartEncodePackedText(text, 8));
  if (codec === "packed16") return hartHexBytes(hartEncodePackedText(text, 16));
  if (codec === "packed24") return hartHexBytes(hartEncodePackedText(text, 24));
  const maxLength = codec === "latin1_32" ? 32 : undefined;
  const bytes = Array.from(text, (character) => character.charCodeAt(0) & 0xFF);
  if (maxLength !== undefined) while (bytes.length < maxLength) bytes.push(0x20);
  return hartHexBytes(maxLength === undefined ? bytes : bytes.slice(0, maxLength));
}
function hartTextFromHex(value: string, codec: HartTextWireCodec): string | undefined {
  if (codec === "deviceId") {
    const compact = value.trim().replace(/^0x/i, "").replace(/[\s:_-]/g, "");
    return /^[0-9a-f]{6}$/i.test(compact) ? compact.toUpperCase() : undefined;
  }
  const bytes = hartParseHexBytes(value);
  if (!bytes) return undefined;
  if (codec === "packed8" && bytes.length !== 6) return undefined;
  if (codec === "packed16" && bytes.length !== 12) return undefined;
  if (codec === "packed24" && bytes.length !== 18) return undefined;
  if (codec === "packed8" || codec === "packed16" || codec === "packed24") return hartDecodePackedText(bytes);
  if (codec === "latin1_32" && bytes.length !== 32) return undefined;
  return String.fromCharCode(...bytes).trimEnd();
}
const propertyDockToggle = document.createElement("button");
propertyDockToggle.type = "button";
propertyDockToggle.className = "property-dock-toggle";
propertyDockToggle.textContent = "Properties ‹";
propertyDockToggle.title = "Show properties";
propertyDockToggle.addEventListener("click", () => { propertyDockVisible = true; renderPropertyDock(); });
document.body.appendChild(propertyDockToggle);
let propertyDockVisible = true;

function renderPropertyDock(): void {
  propertyDock.replaceChildren();
  propertyDock.hidden = !propertyDockVisible;
  propertyDockToggle.hidden = propertyDockVisible;
  if (!propertyDockVisible) return;
  const resizeHandle = document.createElement("div");
  resizeHandle.className = "property-dock__resize";
  resizeHandle.title = "Drag to resize properties";
  resizeHandle.addEventListener("pointerdown", (event) => {
    event.preventDefault();
    resizeHandle.setPointerCapture(event.pointerId);
    const onMove = (move: PointerEvent) => {
      propertyDockWidth = Math.max(220, Math.min(Math.round(window.innerWidth * 0.65), window.innerWidth - move.clientX));
      propertyDock.style.width = `${propertyDockWidth}px`;
    };
    const onEnd = () => {
      window.removeEventListener("pointermove", onMove);
      window.removeEventListener("pointerup", onEnd);
      window.removeEventListener("pointercancel", onEnd);
    };
    window.addEventListener("pointermove", onMove);
    window.addEventListener("pointerup", onEnd, { once: true });
    window.addEventListener("pointercancel", onEnd, { once: true });
  });
  const header = document.createElement("header");
  header.className = "property-dock__header";
  const title = document.createElement("strong");
  title.textContent = "Properties";
  const close = document.createElement("button");
  close.type = "button";
  close.textContent = "›";
  close.title = "Collapse properties";
  close.addEventListener("click", () => { propertyDockVisible = false; renderPropertyDock(); });
  header.append(title, close);
  propertyDock.append(resizeHandle, header);
  const components = getSelectedComponents();
  if (components.length !== 1) {
    const empty = document.createElement("p");
    empty.className = "property-dock__empty";
    empty.textContent = components.length > 1 ? "Select one component to edit its properties." : "Select a component in the schematic.";
    propertyDock.appendChild(empty);
    return;
  }
  propertyDock.appendChild(renderPropertySheet(components[0]!, {
    onClose: () => { propertyDockVisible = false; renderPropertyDock(); },
  }));
  if (components[0]!.typeId.startsWith("protocol.hart.")) {
    propertyDock.appendChild(renderHartAuthoringSections(components[0]!));
  }
  const exported = renderExportedChildSection(components[0]!);
  if (exported) propertyDock.appendChild(exported);
}

/** "1=Aço carbono;2=Aço inox 316" -> [{value: 1, label: "Aço carbono"}, ...]. */
function parseConstantOptions(raw: unknown): Array<{ value: number; label: string }> {
  if (typeof raw !== "string" || !raw.trim()) return [];
  return raw.split(";").flatMap((entry) => {
    const separator = entry.indexOf("=");
    if (separator <= 0) return [];
    const value = Number(entry.slice(0, separator).trim());
    const label = entry.slice(separator + 1).trim();
    return Number.isFinite(value) && label ? [{ value, label }] : [];
  });
}

/** Propriedades exportadas de um subcircuito (LD301, TT301, tanque...) no próprio painel da
 * instância -- antes só existiam no menu de contexto, que nas primeiras aberturas vinha vazio
 * enquanto os dados internos ainda chegavam. Constantes (parâmetros de modelo) viram campos
 * diretos; os demais componentes exportados abrem a folha completa. Tudo é da INSTÂNCIA
 * (`childPropertyOverrides.ts`). */
function renderExportedChildSection(component: WebviewComponentModel): HTMLElement | undefined {
  const sourceId = catalogEntryFor(component.typeId)?.registeredSourceId;
  if (!sourceId) return undefined;
  ensureBoardOverlayData(component);
  const items = (boardOverlayDataByComponentId.get(component.id) ?? []).filter((item) => item.exported);
  if (items.length === 0) return undefined;
  const shell = document.createElement("section");
  shell.className = "property-dock__hart property-dock__exported";
  const details = document.createElement("details");
  details.open = true;
  const summary = document.createElement("summary");
  summary.textContent = "Propriedades exportadas";
  details.appendChild(summary);
  for (const item of items) {
    const effective = effectiveChildProperties(item.properties, component.properties, item.id);
    if (item.typeId === "control.constant") {
      const row = document.createElement("label");
      row.className = "property-dock__exported-row";
      const caption = document.createElement("span");
      const unit = typeof effective.unit === "string" && effective.unit ? ` (${effective.unit})` : "";
      caption.textContent = `${item.label}${unit}`;
      const commit = (value: number) => {
        if (!Number.isFinite(value)) return;
        const name = childPropertyKey(item.id, "value");
        component.properties[name] = value;
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name, value });
      };
      // `options` = "1=Aço carbono;2=Aço inox 316;..." -> escolha por nome; o valor segue numérico.
      const choices = parseConstantOptions(effective.options);
      if (choices.length > 0) {
        const select = document.createElement("select");
        for (const choice of choices) {
          const option = document.createElement("option");
          option.value = String(choice.value);
          option.textContent = choice.label;
          option.selected = Number(effective.value) === choice.value;
          select.appendChild(option);
        }
        select.addEventListener("change", () => commit(Number(select.value)));
        row.append(caption, select);
        details.appendChild(row);
        continue;
      }
      const input = document.createElement("input");
      input.type = "number";
      input.step = "any";
      input.value = String(effective.value ?? 0);
      input.addEventListener("change", () => commit(Number(input.value.replace(",", "."))));
      row.append(caption, input);
      details.appendChild(row);
      continue;
    }
    const button = document.createElement("button");
    button.type = "button";
    button.className = "property-dock__exported-button";
    button.textContent = `${item.label} — propriedades…`;
    button.addEventListener("click", () => openExposedInternalPropertyDialog(component.id, sourceId, item));
    details.appendChild(button);
  }
  shell.appendChild(details);
  return shell;
}

/** HART has two structured authoring collections that must remain visible in
 * the in-schematic inspector.  They travel through the same canonical
 * requestUpdateProperty path as every ordinary property. */
function renderHartAuthoringSections(component: WebviewComponentModel): HTMLElement {
  const shell = document.createElement("section");
  shell.className = "property-dock__hart";
  const makeCollection = (title: string, key: "hartVariablesJson" | "hartCommandsJson", empty: string): HTMLElement => {
    const details = document.createElement("details");
    details.open = true;
    const summary = document.createElement("summary");
    summary.textContent = title;
    let rows: Array<Record<string, unknown>> = [];
    try { const parsed = JSON.parse(String(component.properties[key] ?? empty)); if (Array.isArray(parsed)) rows = parsed.filter((row): row is Record<string, unknown> => Boolean(row && typeof row === "object")); } catch { /* Core validation reports malformed legacy data. */ }
    const commit = () => { component.properties[key] = JSON.stringify(rows); send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: key, value: component.properties[key] as string }); };
    const fields = key === "hartVariablesJson"
      ? [
          { key: "id", label: "Identificador", type: "text", readonly: true },
          { key: "name", label: "Nome", type: "text" },
          { key: "role", label: "Papel", type: "select", options: ["PV", "SV", "TV", "QV", "Internal", "DeviceSpecific", "VendorSpecific", "Custom"] },
          { key: "type", label: "Tipo", type: "select", options: hartVariableTypeOptions().map((option) => option.value) },
          { key: "direction", label: "Direção", type: "select", options: ["Internal", "Input", "Output"] },
          { key: "unit", label: "Unidade", type: "text" },
          { key: "value", label: "Valor", type: "number" },
          { key: "runtimeMutable", label: "Editável durante simulação", type: "checkbox" },
        ]
      : [
          { key: "id", label: "Número do comando", type: "number" },
          { key: "name", label: "Nome", type: "text" },
          { key: "enabled", label: "Habilitado", type: "checkbox" },
        ];
    const collection = document.createElement("div");
    collection.className = "property-dock__collection";
    const appendField = (grid: HTMLElement, row: Record<string, unknown>, field: typeof fields[number]) => {
      const label = document.createElement("label");
      label.className = "property-dock__field";
      const name = document.createElement("span");
      name.textContent = field.label;
      const input = field.type === "select" ? document.createElement("select") : document.createElement("input");
      if (input instanceof HTMLInputElement) {
        input.type = field.type === "checkbox" ? "checkbox" : field.type;
        input.readOnly = Boolean(field.readonly);
        input.checked = field.type === "checkbox" && row[field.key] === true;
        if (field.type !== "checkbox") input.value = String(row[field.key] ?? "");
      } else {
        for (const optionValue of field.options ?? []) {
          const option = document.createElement("option");
          option.value = optionValue;
          option.textContent = field.key === "type" ? (hartVariableTypeOptions().find((option) => option.value === optionValue)?.label ?? optionValue) : optionValue;
          input.appendChild(option);
        }
        input.value = String(row[field.key] ?? field.options?.[0] ?? "");
      }
      input.addEventListener("change", () => {
        if (field.readonly) return;
        row[field.key] = input instanceof HTMLInputElement && field.type === "checkbox" ? input.checked : field.type === "number" ? Number(input.value) : input.value;
        commit();
      });
      label.append(name, input);
      grid.appendChild(label);
    };
    const drawRows = () => {
      collection.replaceChildren();
      const hartPresentation = hartPresentationFor(component);
      rows.forEach((row, rowIndex) => {
        const item = document.createElement("section");
        item.className = "property-dock__item";
        const itemHeader = document.createElement("div");
        itemHeader.className = "property-dock__item-header";
        const itemTitle = document.createElement("strong");
        itemTitle.textContent = key === "hartVariablesJson" ? String(row.name || row.id || `Variável ${rowIndex + 1}`) : `Comando ${String(row.id ?? rowIndex + 1)}${row.name ? ` — ${String(row.name)}` : ""}`;
        const remove = document.createElement("button");
        remove.type = "button";
        remove.textContent = "Remover";
        remove.addEventListener("click", () => { rows.splice(rowIndex, 1); commit(); drawRows(); });
        itemHeader.append(itemTitle, remove);
        const grid = document.createElement("div");
        grid.className = "property-dock__grid";
        const typeTable = key === "hartVariablesJson" ? hartCommonTableForType(row.type) : undefined;
        fields.filter((field) => !(typeTable && field.key === "value")).forEach((field) => appendField(grid, row, field));
        if (key === "hartVariablesJson") {
          const table = typeTable;
          if (table) {
            const presentation = document.createElement("div");
            presentation.className = "property-dock__enum-value";
            const label = document.createElement("span"); label.textContent = "Valor";
            if (hartPresentation === "hex") {
              const hex = document.createElement("input");
              hex.value = formatHartHex(row.value, table.width);
              hex.title = "Código hexadecimal transmitido no protocolo";
              hex.addEventListener("change", () => {
                const value = Number.parseInt(hex.value.replace(/^0x/i, ""), 16);
                if (!Number.isNaN(value)) { row.value = value; commit(); drawRows(); }
              });
              presentation.append(label, hex);
            } else if (table.kind === "enum") {
              const select = document.createElement("select");
              const current = typeof row.value === "number" ? Math.trunc(row.value) : 0;
              const currentKnown = table.values[current] !== undefined;
              if (!currentKnown) { const option = document.createElement("option"); option.value = String(current); option.textContent = `${formatHartHex(current, table.width)} — Código não catalogado`; select.appendChild(option); }
              for (const [code, description] of Object.entries(table.values)) { const option = document.createElement("option"); option.value = code; option.textContent = `${formatHartHex(Number(code), table.width)} — ${description}`; select.appendChild(option); }
              select.value = String(current);
              select.addEventListener("change", () => { row.value = Number(select.value); commit(); drawRows(); });
              presentation.append(label, select);
            } else {
              const checks = document.createElement("div"); checks.className = "property-dock__bit-checks";
              const current = typeof row.value === "number" ? Math.trunc(row.value) : 0;
              for (const [maskText, description] of Object.entries(table.values).filter(([mask]) => Number(mask) !== 0)) {
                const mask = Number(maskText); const bit = document.createElement("label"); const checkbox = document.createElement("input"); checkbox.type = "checkbox"; checkbox.checked = (current & mask) === mask; checkbox.addEventListener("change", () => { const now = typeof row.value === "number" ? Math.trunc(row.value) : 0; row.value = checkbox.checked ? (now | mask) : (now & ~mask); commit(); drawRows(); }); bit.append(checkbox, document.createTextNode(`${formatHartHex(mask, table.width)} — ${description}`)); checks.appendChild(bit);
              }
              presentation.append(label, checks);
            }
            grid.appendChild(presentation);
          }
        }
        item.append(itemHeader, grid);
        if (key === "hartCommandsJson") {
          const steps = Array.isArray(row.responseSteps) ? row.responseSteps.filter((step): step is Record<string, unknown> => Boolean(step && typeof step === "object")) : [];
          row.responseSteps = steps;
          const response = document.createElement("details");
          response.className = "property-dock__response";
          const responseTitle = document.createElement("summary");
          responseTitle.textContent = "Resposta";
          response.appendChild(responseTitle);
          const renderSteps = () => {
            const stepList = document.createElement("div");
            stepList.className = "property-dock__steps";
            steps.forEach((step, stepIndex) => {
              const line = document.createElement("div");
              line.className = "property-dock__step";
              const kind = document.createElement("select");
              ["hex", "variable", "body", "bodySlice"].forEach((value) => { const option = document.createElement("option"); option.value = value; option.textContent = value === "hex" ? "Bytes hexadecimais" : value === "variable" ? "Variável" : value === "body" ? "Corpo da requisição" : "Parte do corpo"; kind.appendChild(option); });
              kind.value = String(step.kind ?? "hex");
              const value = document.createElement("input");
              const stepKind = kind.value;
              value.type = stepKind === "bodySlice" ? "number" : "text";
              value.placeholder = stepKind === "hex" ? "Ex.: CAFE" : stepKind === "variable" ? "Variável" : stepKind === "bodySlice" ? "Posição inicial" : "Sem parâmetro";
              value.disabled = stepKind === "body";
              value.value = String(stepKind === "hex" ? step.bytes ?? "" : stepKind === "variable" ? step.variable ?? "" : step.offset ?? 0);
              const updateStep = () => { step.kind = kind.value; if (kind.value === "hex") step.bytes = value.value; else if (kind.value === "variable") step.variable = value.value; else if (kind.value === "bodySlice") step.offset = Number(value.value); commit(); };
              kind.addEventListener("change", updateStep); value.addEventListener("change", updateStep);
              const deleteStep = document.createElement("button"); deleteStep.type = "button"; deleteStep.textContent = "−"; deleteStep.title = "Remover etapa"; deleteStep.addEventListener("click", () => { steps.splice(stepIndex, 1); commit(); drawRows(); });
              line.append(kind, value, deleteStep);
              if (stepKind === "bodySlice") { const length = document.createElement("input"); length.type = "number"; length.value = String(step.length ?? 1); length.title = "Tamanho"; length.addEventListener("change", () => { step.length = Number(length.value); commit(); }); line.appendChild(length); }
              stepList.appendChild(line);
            });
            const addStep = document.createElement("button"); addStep.type = "button"; addStep.textContent = "+ Adicionar etapa"; addStep.addEventListener("click", () => { steps.push({ kind: "hex", bytes: "" }); commit(); drawRows(); }); stepList.appendChild(addStep);
            response.replaceChildren(responseTitle, stepList);
          };
          renderSteps();
          item.appendChild(response);
        }
        collection.appendChild(item);
      });
    };
    drawRows();
    const add = document.createElement("button"); add.type = "button"; add.textContent = key === "hartVariablesJson" ? "+ Adicionar variável" : "+ Adicionar comando"; add.addEventListener("click", () => { rows.push(key === "hartVariablesJson" ? { id: `var${rows.length + 1}`, name: "Nova variável", unit: "", value: 0, role: "Internal", type: "Float32", direction: "Internal" } : { id: 128, name: "Novo comando", enabled: true, responseSteps: [] }); commit(); drawRows(); });
    details.append(summary, collection, add);
    return details;
  };
  shell.append(
    makeCollection("HART Variables", "hartVariablesJson", "[]"),
    makeCollection("HART Commands", "hartCommandsJson", "[]"),
  );
  return shell;
}

const contextMenu = document.createElement("div");
contextMenu.className = "context-menu";
contextMenu.hidden = true;
document.body.appendChild(contextMenu);

// Ghost do modo de posicionamento: posição absoluta na tela, segue o cursor.
document.addEventListener("pointermove", (event) => {
  if (!placingTypeId || !placementGhostEl) return;
  const zoom = state.viewport.zoom || 1;
  // O preview precisa materializar exatamente os mesmos defaults usados por
  // `makeComponentFromTypeId`. Passar `{}` fazia layouts dinâmicos perderem rows/columns/size e
  // calcularem uma caixa diferente da instância criada logo depois.
  const descriptor = catalogEntryFor(placingTypeId);
  const box = componentBox(placingTypeId, descriptor?.defaultProperties ?? {});
  const w = box.width * zoom;
  const h = box.height * zoom;
  placementGhostEl.style.left = `${event.clientX - w / 2}px`;
  placementGhostEl.style.top = `${event.clientY - h / 2}px`;
  placementGhostEl.style.width = `${w}px`;
  placementGhostEl.style.height = `${h}px`;
});

/** Popups de submenu (ver `renderContextMenuItems`) são anexados direto em `document.body`, fora de
 * `contextMenu` (pra não ficarem limitados pela largura/altura do menu pai) -- por isso precisam
 * ser removidos do DOM explicitamente ao fechar o menu, senão acumulam elementos órfãos a cada
 * abertura de um menu com submenu. */
let openSubmenuPopups: HTMLElement[] = [];
const submenuParentMenus = new Map<HTMLElement, HTMLElement>();
const submenuCloseTimers = new Map<HTMLElement, ReturnType<typeof setTimeout>>();

function clearSubmenuCloseTimer(submenu: HTMLElement): void {
  const timer = submenuCloseTimers.get(submenu);
  if (timer) clearTimeout(timer);
  submenuCloseTimers.delete(submenu);
}

function forEachSubmenuInPath(submenu: HTMLElement, visit: (entry: HTMLElement) => void): void {
  let current: HTMLElement | undefined = submenu;
  while (current && current !== contextMenu) {
    visit(current);
    current = submenuParentMenus.get(current);
  }
}

function hideSubmenuBranch(submenu: HTMLElement): void {
  clearSubmenuCloseTimer(submenu);
  submenu.hidden = true;
  for (const candidate of openSubmenuPopups) {
    if (submenuParentMenus.get(candidate) === submenu) hideSubmenuBranch(candidate);
  }
}

function isSubmenuAncestor(candidate: HTMLElement, submenu: HTMLElement): boolean {
  let parent = submenuParentMenus.get(submenu);
  while (parent && parent !== contextMenu) {
    if (parent === candidate) return true;
    parent = submenuParentMenus.get(parent);
  }
  return false;
}

function viewportDimensions(): { width: number; height: number } {
  return {
    width: document.documentElement.clientWidth || window.innerWidth,
    height: document.documentElement.clientHeight || window.innerHeight,
  };
}

/** Exibe primeiro para que `getBoundingClientRect()` devolva as dimensões finais do conteúdo. */
function measureContextMenu(menu: HTMLElement): { width: number; height: number } {
  const viewport = viewportDimensions();
  const maximum = contextMenuViewportSize(viewport);
  menu.style.maxWidth = `${maximum.width}px`;
  menu.style.maxHeight = `${maximum.height}px`;
  menu.style.left = "0px";
  menu.style.top = "0px";
  menu.hidden = false;
  const rect = menu.getBoundingClientRect();
  return { width: rect.width, height: rect.height };
}

function placeSubmenu(submenu: HTMLElement, button: HTMLElement, arrow: HTMLElement): void {
  const viewport = viewportDimensions();
  const anchor = button.getBoundingClientRect();
  const size = measureContextMenu(submenu);
  const position = positionContextSubmenu(anchor, size, viewport);
  submenu.style.left = `${position.left}px`;
  submenu.style.top = `${position.top}px`;
  arrow.textContent = position.direction === "left" ? "◀" : "▶";
}

function hideContextMenu(): void {
  contextMenu.hidden = true;
  contextMenu.innerHTML = "";
  for (const timer of submenuCloseTimers.values()) clearTimeout(timer);
  submenuCloseTimers.clear();
  for (const submenu of openSubmenuPopups) submenu.remove();
  openSubmenuPopups = [];
  submenuParentMenus.clear();
}

window.addEventListener("click", () => hideContextMenu());
window.addEventListener("blur", () => hideContextMenu());
window.addEventListener("resize", () => hideContextMenu());

/** Overlay de Modo Placa no circuito PRINCIPAL -- todo componente "graphical" marcado como exposto no
 * Símbolo (`exposedComponents[]`, ver seção 22 do `.spec` de subcircuitos) é desenhado sobre a foto
 * do package de QUALQUER instância de subcircuito colocada, na posição salva, e fica clicável durante
 * a simulação (ver `subpackage.cpp::setBoardMode()` real). Cache por componentId OUTER -- buscado sob
 * demanda (`ensureBoardOverlayData`) uma vez por instância `subcircuit-file` visível.
 *
 * **Correção 2026-07-16**: existia um gate extra `properties.boardModeEnabled === true` (Mecanismo
 * A/B distintos, ver `.spec/archive/legacy-v2/lasecsimul.spec` seção 26) que nunca foi de fato alcançável pela UI --
 * nenhum checkbox/propriedade/menu jamais setava esse campo, então o overlay nunca aparecia em
 * NENHUMA instância colocada de NENHUM subcircuito, apesar dos dados serem buscados normalmente.
 * `renderBoardOverlaysFor` já retorna vazio sozinho quando não há nada exposto/gráfico -- o gate era
 * redundante além de inalcançável, removido por inteiro. */
const boardOverlayDataByComponentId = new Map<string, InternalComponentSnapshot[]>();

function ensureBoardOverlayData(component: WebviewComponentModel): void {
  if (boardOverlayDataByComponentId.has(component.id)) return;
  const sourceId = catalogEntryFor(component.typeId)?.registeredSourceId;
  if (!sourceId) return;
  boardOverlayDataByComponentId.set(component.id, []); // marca "pedido em andamento" -- evita reenviar a cada render()
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestBoardOverlayData", componentId: component.id, sourceId });
}

/** Desenha os componentes "graphical" expostos de `component` (instância com Modo Placa ligado)
 * sobre a foto do package, na posição `boardVisual` RELATIVA à posição da instância no circuito
 * principal. `switches.push`/`switches.switch` ficam clicáveis (igual ao botão EN/BOOT reais
 * durante a simulação) -- a mudança de estado vai direto pro Core via
 * `requestUpdateBoardOverlayProperty` (ver `CoreApplication.cpp::"setSubcircuitChildProperty"`),
 * nunca por `state.components` (estes elementos não fazem parte do circuito do usuário). */
/** Posição padrão pra um componente exposto que AINDA não foi posicionado em Modo Placa nenhuma
 * vez (sem `boardVisual` no `.lssubcircuit`) -- sem isto, marcar "exposto" + ligar "Modo Placa" não
 * mostrava NADA (bug relatado 2026-06-30: usuário esperava ver um retângulo aparecer mesmo sem
 * posicionar manualmente antes). Empilha em coluna à DIREITA da foto do package, na ordem que
 * vieram -- só um ponto de partida razoável; o usuário arrasta pra posição final (ver drag abaixo,
 * que persiste em `boardVisual` na hora). */
function fallbackBoardVisualPosition(packageBox: ComponentBox, index: number): { x: number; y: number } {
  return { x: packageBox.width + 16, y: 8 + index * 64 };
}

/**
 * Aplica uma ação de operador de um controle HMI que vive DENTRO de um subcircuito e aparece
 * projetado sobre a instância (`renderBoardOverlaysFor`).
 *
 * É o irmão de `applyGraphicalOperatorAction`, com uma única diferença que importa: tanto o
 * controle quanto o alvo são componentes INTERNOS do `.lssubcircuit`, então a escrita não pode ir
 * por `requestUpdateProperty` (que endereça o circuito principal) e sim por
 * `requestUpdateBoardOverlayProperty` -- o mesmo caminho que o botão/chave exposto já usava, que
 * resolve o filho no Core (`setSubcircuitChildProperty`) e persiste no manifesto.
 *
 * Sem isto, um slider/setpoint/botão desenhado numa tela de processo era visível e clicável mas
 * não escrevia em lugar nenhum: operar só funcionava para um controle solto no canvas principal.
 */
function applyBoardOverlayOperatorAction(
  outerComponentId: string,
  items: InternalComponentSnapshot[],
  item: InternalComponentSnapshot,
  phase: GraphicalActionPhase,
  inputValue?: GraphicalActionValue,
): boolean {
  const config = graphicalActionConfig(item.properties);
  if (!config) return false;
  const target = items.find((candidate) => candidate.id === config.targetId);
  if (!target) return false;
  const nextValue = resolveGraphicalActionValue(config, target.properties[config.property], phase, inputValue);
  if (nextValue === undefined) return false;

  target.properties = { ...target.properties, [config.property]: nextValue };
  send({
    version: WEBVIEW_MESSAGE_VERSION,
    type: "requestUpdateBoardOverlayProperty",
    outerComponentId,
    innerComponentId: target.id,
    name: config.property,
    value: nextValue,
  });

  // Mesmo princípio do canvas: o controle sem binding continua legível pelo próprio `value`; com
  // binding, `graphicalRuntimeProperties` projeta a leitura por cima deste valor persistido.
  const displayValue = graphicalActionDisplayValue(config, nextValue, phase);
  if (displayValue !== undefined) {
    item.properties = { ...item.properties, value: displayValue };
    send({
      version: WEBVIEW_MESSAGE_VERSION,
      type: "requestUpdateBoardOverlayProperty",
      outerComponentId,
      innerComponentId: item.id,
      name: "value",
      value: displayValue,
    });
  }
  patchBoardOverlayRuntimeVisuals();
  return true;
}

function renderBoardOverlaysFor(component: WebviewComponentModel): HTMLElement[] {
  const items = boardOverlayDataByComponentId.get(component.id);
  if (!items || items.length === 0) return [];
  const packageBox = componentBox(component.typeId, component.properties);
  const sourceId = catalogEntryFor(component.typeId)?.registeredSourceId;
  // `boardVisual.x/y` (== `exposedComponents[].x/y`) é coordenada NATIVA do símbolo do subcircuito
  // (mesmo espaço que a posição arrastada em Modo Símbolo, já alinhada com a foto/fundo real por
  // `renderSymbolCanvasBackground`'s cancelamento de offset -- ver `.spec`). O `<div>` DESTA
  // instância (`component.x/y`) NÃO começa em coordenada nativa 0,0 do próprio símbolo -- começa em
  // `-offsetX*scaleX` (mesmo motivo de sempre: `resolvePackageLayout` desloca tudo pra caber leads
  // que protrudem além de `0..width`/`0..height`). Sem compensar aqui, o overlay ficava deslocado
  // por exatamente esse offset em relação à posição arrastada em Modo Símbolo -- bug real relatado
  // ("a posição dos objetos expostos no símbolo não está exatamente igual no esquemático").
  const deviceTransform = packageLayoutTransform(component.typeId, component.properties);
  const boardOffsetX = deviceTransform ? deviceTransform.offsetX * deviceTransform.scaleX : 0;
  const boardOffsetY = deviceTransform ? deviceTransform.offsetY * deviceTransform.scaleY : 0;
  const elements: HTMLElement[] = [];
  // Registra QUALQUER `<div>` deste overlay (corpo do item + rótulos) pra mover junto em tempo real
  // durante o arrasto do componente OUTER (ver `createComponentElement`'s `onMove`) -- sem isto, o
  // overlay inteiro ficava parado até o `pointerup` soltar e `render()` completo recalcular tudo,
  // dando a impressão de que o bloco e o overlay eram 2 coisas separadas (fix real 2026-07-18).
  const registerBoardOverlayChild = (child: HTMLElement): void => {
    const list = boardOverlayElementsByOuterId.get(component.id) ?? [];
    list.push(child);
    boardOverlayElementsByOuterId.set(component.id, list);
  };
  let fallbackIndex = 0;
  for (const item of items) {
    if (!item.exposed || !item.graphical) continue;
    const boardVisual = item.boardVisual ?? { ...fallbackBoardVisualPosition(packageBox, fallbackIndex++), rotation: 0 as const };
    // Estado real (cor/intensidade de LED, `closed` de switch/push, etc.) vem de `item.properties`
    // (as properties do componente interno de verdade, lidas do `.lssubcircuit` -- ver
    // `subcircuitInternals.ts::gatherInternalComponentSnapshots`) -- bug real corrigido aqui: antes
    // este overlay SEMPRE renderizava com `{closed:false}` fixo, ignorando `item.properties` por
    // inteiro, então um switch com `closed:true` salvo no arquivo aparecia aberto no overlay mesmo
    // assim. `boardVariant` é SEMPRE "board" aqui (nunca condicional a um `boardPackage` -- SimulIDE
    // real não tem nenhum `paint()` alternativo pro Board, ver `packageSymbolSvg`) -- só esconde
    // leads/rótulos de pino, nunca troca a aparência do corpo.
    const boardVariant = "board" as const;
    let properties: Record<string, string | number | boolean> = { closed: false, ...item.properties };
    // Fix "LED onboard não acende quando exposto no símbolo" (2026-07-18) -- `item.properties`
    // acima é só o ÚLTIMO valor SALVO no arquivo, nunca a corrente ao vivo; `boardOverlayReadoutsByKey`
    // vem de `pollBoardOverlayReadouts` (host) só pra itens com `readoutFormat` (`outputs.led`/
    // `outputs.led_bar` com `size:1`, ver `DiodeLegArray.hpp`). Mesmo `__led_fill` que
    // `runtimeSymbolProperties` calcula pro componente "de verdade" dentro do modo de edição do
    // subcircuito -- aqui é o MESMO valor, só que injetado no overlay do circuito principal.
    if (item.typeId === "outputs.led" || item.typeId === "outputs.led_bar") {
      const readout = boardOverlayReadoutsByKey[`${component.id}:${item.id}`];
      const colorName = typeof properties.color === "string" ? properties.color : "Yellow";
      properties = { ...properties, __led_fill: ledFillForReadout(colorName, typeof readout === "number" ? readout : undefined) };
    }
    // Elemento gráfico de supervisório exposto no símbolo: o `bindSource` dele é o id de OUTRO
    // componente INTERNO do mesmo subcircuito (ex: a sonda que mede o nível), então a leitura vive
    // em `boardOverlayReadoutsByKey` sob a chave `${instanciaExterna}:${idInterno}` -- nunca em
    // `readoutsByComponentId`, que só conhece componentes do circuito principal. Mesmo resolvedor de
    // binding do editor (`graphicsBinding.ts`), só trocando de onde vem a leitura: é isso que faz a
    // tela de processo animar na INSTÂNCIA colocada, e não apenas dentro do editor do subcircuito.
    if (isGraphicalTypeId(item.typeId)) {
      properties = {
        ...properties,
        ...graphicalRuntimeProperties(properties, (sourceId) => boardOverlayReadoutsByKey[`${component.id}:${sourceId}`], boardOverlayTransportStatus, hmiTelemetryStale, boardOverlaySampleTimestampNs),
      };
    }
    properties = { ...properties, ...boardOverlayRuntimeState(component.id, item) };
    const box = componentBox(item.typeId, properties, boardVariant);
    const el = document.createElement("div");
    // Item OPERAVEL (botao/chave/controle HMI) continua recebendo ponteiro; o resto do sinotico e'
    // puramente visual e NAO pode capturar clique -- senao a instancia do subcircuito embaixo fica
    // inalcancavel e nao da nem para seleciona-la, nem abrir "Abrir Subcircuito". Ver
    // `.component--board-overlay` em styles.css.
    const overlayInteractive = interactionKindFor(item.typeId) !== "none" || item.typeId.startsWith("graphics.hmi_")
      || item.typeId === "graphics.slider" || item.typeId === "graphics.setpoint" || item.typeId === "graphics.numeric_input";
    el.className = `component component--board-overlay${overlayInteractive ? " component--board-overlay--interactive" : ""}`;
    el.style.left = `${component.x + boardOffsetX + boardVisual.x}px`;
    el.style.top = `${component.y + boardOffsetY + boardVisual.y}px`;
    el.style.width = `${box.width}px`;
    el.style.height = `${box.height}px`;
    el.style.transformOrigin = "0 0";
    el.style.transform = `rotate(${boardVisual.rotation}deg) scale(${item.boardVisual?.scale ?? 1})`;
    el.title = item.label;
    registerBoardOverlayChild(el);

    const svg = document.createElementNS(SVG_NS, "svg");
    svg.setAttribute("viewBox", `0 0 ${box.width} ${box.height}`);
    svg.classList.add("component__symbol");
    // Mesmo grupo de corpo dos componentes: o desenho por camadas (symbolLayers.ts) também vale para
    // o que a instância expõe por cima de si (LCD, rótulos, controles).
    const overlayMarkup = packageSymbolSvg(item.typeId, properties, item.id, boardVariant) ?? componentSymbolSvg(item.typeId, properties);
    svg.innerHTML = `<g class="component__symbol-body">${overlayMarkup}</g>`;
    boardOverlayPatchedMarkup.set(svg, overlayMarkup);
    el.appendChild(svg);
    layerComponentSymbol(el, `${component.id}:${item.id}`, `${item.typeId}|overlay|${svg.getAttribute("viewBox") ?? ""}`, false);
    // Qualquer item cujo desenho dependa de telemetria precisa do `<svg>` registrado aqui -- é o que
    // permite o patch PONTUAL a cada tick (`patchBoardOverlayRuntimeVisuals`) em vez de um
    // `render()` do esquemático inteiro.
    if (item.typeId === "outputs.led" || item.typeId === "outputs.led_bar" || isGraphicalTypeId(item.typeId)
        || catalogEntryFor(item.typeId)?.package?.runtimeState || catalogEntryFor(item.typeId)?.boardPackage?.runtimeState) {
      boardOverlaySvgByKey.set(`${component.id}:${item.id}`, svg);
    }

    const isPushButton = interactionKindFor(item.typeId) === "momentary";

    // Operar é permitido aqui; EDITAR não. Mover o item deixou de acontecer no canvas principal:
    // reposicionar o que aparece no símbolo é autoria e pertence a "Abrir Subcircuito" -> Modo
    // Símbolo (`renderExposedComponentProjections`). Antes, arrastar aqui reescrevia
    // `exposedComponents[].x/y` do `.lssubcircuit` direto, sem o usuário ter entrado em modo de
    // edição nenhum -- com um sinótico inteiro exposto, isso vira edição acidental do arquivo.
    if (overlayInteractive && sourceId) {
      const items = boardOverlayDataByComponentId.get(component.id) ?? [];
      const isHmiOperator = isGraphicalActionTypeId(item.typeId);
      const actionConfig = isHmiOperator ? graphicalActionConfig(item.properties) : undefined;

      el.addEventListener("pointerdown", (event) => {
        if (!(event instanceof PointerEvent) || event.button !== 0) return;
        event.preventDefault();
        event.stopPropagation();
        el.classList.add("component--operator-active");

        // Slider/setpoint: o valor sai da posição do ponteiro dentro da caixa do controle, igual
        // ao caminho do canvas -- a diferença é só para ONDE a escrita vai.
        if (actionConfig && (item.typeId === "graphics.slider" || item.typeId === "graphics.setpoint")) {
          el.setPointerCapture(event.pointerId);
          const applyPointer = (pointer: PointerEvent): void => {
            const rect = el.getBoundingClientRect();
            const ratio = Math.max(0, Math.min(1, (pointer.clientX - rect.left) / Math.max(1, rect.width)));
            const minimum = actionConfig.minimum ?? 0;
            const maximum = actionConfig.maximum ?? 100;
            applyBoardOverlayOperatorAction(component.id, items, item, "input", minimum + ratio * (maximum - minimum));
          };
          applyPointer(event);
          const onMove = (moveEvent: PointerEvent): void => applyPointer(moveEvent);
          const finish = (upEvent: PointerEvent): void => {
            el.removeEventListener("pointermove", onMove);
            el.removeEventListener("pointerup", finish);
            el.removeEventListener("pointercancel", finish);
            el.classList.remove("component--operator-active");
            applyPointer(upEvent);
          };
          el.addEventListener("pointermove", onMove);
          el.addEventListener("pointerup", finish);
          el.addEventListener("pointercancel", finish);
          return;
        }

        if (actionConfig) {
          if (actionConfig.mode === "momentary") applyBoardOverlayOperatorAction(component.id, items, item, "press");
          const finishAction = (): void => {
            el.removeEventListener("pointerup", finishAction);
            el.removeEventListener("pointercancel", finishAction);
            el.classList.remove("component--operator-active");
            applyBoardOverlayOperatorAction(component.id, items, item, actionConfig.mode === "momentary" ? "release" : "activate");
          };
          el.addEventListener("pointerup", finishAction);
          el.addEventListener("pointercancel", finishAction);
          return;
        }

        // Botão/chave nativos do catálogo (`switches.push`): aperta a propriedade `closed`.
        const setPressed = (value: boolean) => {
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateBoardOverlayProperty", outerComponentId: component.id, innerComponentId: item.id, name: "closed", value });
        };
        if (isPushButton) setPressed(true);
        const finish = () => {
          window.removeEventListener("pointerup", finish);
          window.removeEventListener("pointercancel", finish);
          el.classList.remove("component--operator-active");
          if (isPushButton) setPressed(false);
        };
        window.addEventListener("pointerup", finish);
        window.addEventListener("pointercancel", finish);
      });

      // Duplo clique num campo numérico/setpoint: digitar o valor, como no canvas.
      if (actionConfig && (item.typeId === "graphics.numeric_input" || item.typeId === "graphics.setpoint")) {
        el.addEventListener("dblclick", (event) => {
          event.preventDefault();
          event.stopPropagation();
          const answer = window.prompt(item.typeId === "graphics.setpoint" ? "Novo setpoint:" : "Novo valor:", String(item.properties.value ?? ""));
          if (answer === null) return;
          const numeric = Number(answer.replace(",", "."));
          if (!Number.isFinite(numeric)) return;
          applyBoardOverlayOperatorAction(component.id, items, item, "input", numeric);
        });
      }
    }

    elements.push(el);

    // Fix "labels expostos não apareciam, não podiam ser movidos" (2026-07-18) -- este overlay antes
    // só desenhava o corpo/símbolo do item exposto, nunca seu rótulo id/value (Tier 1); o pedido
    // evoluiu pra também poder arrastar/editar cor+tamanho igual a um rótulo comum, sem precisar
    // abrir o subcircuito pra cada ajuste -- mesma sensação de "uma coisa só" (bloco+rótulo) do
    // SimulIDE real. Reaproveita os MESMOS resolvers do rótulo externo "de verdade"
    // (`externalLabelText`/`externalLabelOffset`/`externalLabelRotation`/`resolveExternalLabelColor`/
    // `genericExternalLabelFontSize`) contra um modelo sintético -- nenhum deles precisa de mudança,
    // já são dirigidos só por typeId/properties/label/showId/showValue, nunca por `state`/DOM. A
    // ÚNICA parte que difere de um rótulo comum é a PERSISTÊNCIA: grava em `item.properties` (cache
    // local, refletido no próximo render) + `requestUpdateExposedComponentProperty` (escreve no
    // `.lssubcircuit`, nunca `requestUpdateProperty`/Core -- ver
    // `mcuCommands.ts::updateExposedComponentPropertyCommand`).
    const anchor = { x: component.x + boardOffsetX + boardVisual.x, y: component.y + boardOffsetY + boardVisual.y };
    const syntheticModel: WebviewComponentModel = {
      id: `${component.id}:${item.id}`,
      typeId: item.typeId,
      label: item.label,
      showId: item.showId,
      showValue: item.showValue,
      showDialValue: item.showDialValue,
      valueLabelPropertyKey: item.valueLabelPropertyKey,
      x: anchor.x,
      y: anchor.y,
      rotation: 0,
      pins: [],
      properties,
    };
    for (const kind of ["id", "value", "dial"] as const) {
      const text = externalLabelText(syntheticModel, kind);
      if (!text) continue;
      const offset = externalLabelOffset(syntheticModel, kind);
      const rotation = externalLabelRotation(syntheticModel, kind);
      const labelEl = document.createElement("div");
      labelEl.className = `component-floating-label component-floating-label--${kind} component-floating-label--board-overlay`;
      labelEl.textContent = text;
      labelEl.style.left = `${syntheticModel.x + offset.x}px`;
      labelEl.style.top = `${syntheticModel.y + offset.y}px`;
      labelEl.style.transform = rotation === 0 ? "" : `rotate(${rotation}deg)`;
      labelEl.style.fontSize = `${genericExternalLabelFontSize(kind, properties)}px`;
      labelEl.style.color = resolveExternalLabelColor(kind, properties);
      registerBoardOverlayChild(labelEl);

      if (sourceId) {
        let labelDragStartX = 0;
        let labelDragStartY = 0;
        let labelDragStartLeft = 0;
        let labelDragStartTop = 0;
        labelEl.addEventListener("pointerdown", (event) => {
          if (event.button !== 0) return;
          event.preventDefault();
          event.stopPropagation();
          labelDragStartX = event.clientX;
          labelDragStartY = event.clientY;
          labelDragStartLeft = parseFloat(labelEl.style.left) || 0;
          labelDragStartTop = parseFloat(labelEl.style.top) || 0;
          labelEl.setPointerCapture(event.pointerId);
          isDraggingComponent = true;
          const onLabelMove = (moveEvent: PointerEvent): void => {
            const zoom = state.viewport.zoom || 1;
            const dx = (moveEvent.clientX - labelDragStartX) / zoom;
            const dy = (moveEvent.clientY - labelDragStartY) / zoom;
            labelEl.style.left = `${labelDragStartLeft + dx}px`;
            labelEl.style.top = `${labelDragStartTop + dy}px`;
          };
          const onLabelUp = (upEvent: PointerEvent): void => {
            labelEl.removeEventListener("pointermove", onLabelMove);
            labelEl.removeEventListener("pointerup", onLabelUp);
            labelEl.removeEventListener("pointercancel", onLabelUp);
            isDraggingComponent = false;
            const moved = Math.hypot(upEvent.clientX - labelDragStartX, upEvent.clientY - labelDragStartY) >= 1;
            if (!moved) return;
            const zoom = state.viewport.zoom || 1;
            const dx = (upEvent.clientX - labelDragStartX) / zoom;
            const dy = (upEvent.clientY - labelDragStartY) / zoom;
            const newOffsetX = Math.round(offset.x + dx);
            const newOffsetY = Math.round(offset.y + dy);
            item.properties[labelPropertyKey(kind, "x")] = newOffsetX;
            item.properties[labelPropertyKey(kind, "y")] = newOffsetY;
            send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateExposedComponentProperty", outerComponentId: component.id, sourceId, innerComponentId: item.id, name: labelPropertyKey(kind, "x"), value: newOffsetX });
            send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateExposedComponentProperty", outerComponentId: component.id, sourceId, innerComponentId: item.id, name: labelPropertyKey(kind, "y"), value: newOffsetY });
            render();
          };
          labelEl.addEventListener("pointermove", onLabelMove);
          labelEl.addEventListener("pointerup", onLabelUp);
          labelEl.addEventListener("pointercancel", onLabelUp);
        });
        labelEl.addEventListener("contextmenu", (event) => {
          // NUNCA stopPropagation() -- ver comentário equivalente no handler de componente (esconde
          // `defaultPrevented` do host da Webview, troca o menu customizado pelo nativo do VSCode).
          event.preventDefault();
          showContextMenu(event, [
            { label: t("properties"), icon: "properties", onClick: () => openExposedLabelPropertyDialog(component.id, sourceId, item, kind) },
          ]);
        });
      }
      elements.push(labelEl);
    }
  }
  return elements;
}

/** Atualiza SÓ o preenchimento do LED de cada item exposto no overlay de Modo Placa -- NUNCA chama
 * `render()` (fix real 2026-07-18: chamar `render()`, que reconstrói o esquemático INTEIRO, a cada
 * tick de telemetria (~50 ms com o padrão de 20 Hz) enquanto a simulação roda deixava a Webview tão ocupada reconstruindo
 * DOM que o clique em "Parar" demorava a ser processado -- o mesmo motivo pelo qual
 * `componentReadout`/`wireVoltages` já faziam patch pontual em vez de `render()` incondicional, ver
 * os comentários deles; este handler violava esse princípio já estabelecido). Encontra o `<svg>` já
 * existente (`boardOverlaySvgByKey`, populado em `renderBoardOverlaysFor`) e regenera só o
 * innerHTML dele -- mesma técnica que `setPressed` já usa pro clique de um push button no overlay,
 * só disparada por telemetria em vez de clique. */
/** Última marcação aplicada por `patchBoardOverlayRuntimeVisuals` em cada `<svg>` de overlay (um
 * overlay redesenhado por `render()` é um elemento novo, sem entrada aqui). */
const boardOverlayPatchedMarkup = new WeakMap<Element, string>();

function patchBoardOverlayRuntimeVisuals(): void {
  for (const [outerComponentId, items] of boardOverlayDataByComponentId) {
    for (const item of items) {
      const isLed = item.typeId === "outputs.led" || item.typeId === "outputs.led_bar";
      const isGraphical = isGraphicalTypeId(item.typeId);
      const runtimeState = boardOverlayRuntimeState(outerComponentId, item);
      if (!isLed && !isGraphical && Object.keys(runtimeState).length === 0) continue;
      const key = `${outerComponentId}:${item.id}`;
      const svg = boardOverlaySvgByKey.get(key);
      if (!svg) continue;
      let properties: Record<string, string | number | boolean> = { closed: false, ...item.properties };
      if (isLed) {
        const readout = boardOverlayReadoutsByKey[key];
        const colorName = typeof item.properties.color === "string" ? item.properties.color : "Yellow";
        properties = { ...properties, __led_fill: ledFillForReadout(colorName, typeof readout === "number" ? readout : undefined) };
      } else {
        // Mesma resolução do primeiro desenho (`renderBoardOverlaysFor`) -- a fonte do binding é um
        // componente INTERNO, logo a chave leva o id da instância externa junto.
        properties = {
          ...properties,
          ...graphicalRuntimeProperties(properties, (sourceId) => boardOverlayReadoutsByKey[`${outerComponentId}:${sourceId}`], boardOverlayTransportStatus, hmiTelemetryStale, boardOverlaySampleTimestampNs),
        } as Record<string, string | number | boolean>;
      }
      properties = { ...properties, ...runtimeState };
      const markup = packageSymbolSvg(item.typeId, properties, item.id, "board") ?? componentSymbolSvg(item.typeId, properties);
      // A cada pacote de telemetria quase todo LED/elemento sai igual: só troca o que mudou.
      if (boardOverlayPatchedMarkup.get(svg) === markup) continue;
      boardOverlayPatchedMarkup.set(svg, markup);
      svg.innerHTML = `<g class="component__symbol-body">${markup}</g>`;
      const overlayElement = svg.parentElement;
      if (overlayElement) layerComponentSymbol(overlayElement, key, `${item.typeId}|overlay|${svg.getAttribute("viewBox") ?? ""}`, true);
    }
  }
}

/** Gira UMA exposição (Modo Símbolo) em passos de 90° -- mesmo espírito de `rotateSelectedComponents`,
 * mas escrito direto em `exposedComponents[]` (nunca no componente interno real). */
function rotateExposedComponent(componentId: string, steps: 1 | -1 | 2): void {
  state = {
    ...state,
    exposedComponents: state.exposedComponents.map((entry) =>
      entry.componentId === componentId ? { ...entry, rotation: (((entry.rotation + steps * 90) % 360) + 360) % 360 as 0 | 90 | 180 | 270 } : entry
    ),
  };
  persistState();
  render();
}

/** Desenha a projeção de cada componente interno exposto (`state.exposedComponents[]`) dentro do
 * CANVAS do Símbolo -- só em Modo Símbolo (o conceito não existe em Modo Subcircuito/Ícone). Lê
 * `typeId`/`properties` do componente interno REAL (`state.components`, ao vivo) a cada render --
 * NUNCA uma cópia congelada; se o componente interno mudar (cor, estado, propriedade), a projeção
 * reflete na hora, sem nenhuma sincronização própria. Arrastar a projeção move SÓ a entrada de
 * apresentação (`entry.x/y`) -- nunca o componente interno em si (posição/rotação/estado
 * FUNCIONAL continuam pertencendo exclusivamente a ele, ver `catalog/subcircuitDocument.ts::
 * ExposedComponentEntry`). */
function renderExposedComponentProjections(canvasContent: HTMLElement): void {
  if (subcircuitEditorMode !== "symbol") return;
  for (const entry of state.exposedComponents) {
    const source = state.components.find((component) => component.id === entry.componentId);
    if (!source) continue; // referência órfã -- nunca deveria sobreviver a um save (validação no host), mas nunca quebra o render
    const box = componentBox(source.typeId, source.properties);
    const width = box.width * entry.scale;
    const height = box.height * entry.scale;
    const el = document.createElement("div");
    el.className = "component component--exposed-projection";
    el.style.left = `${entry.x}px`;
    el.style.top = `${entry.y}px`;
    el.style.width = `${width}px`;
    el.style.height = `${height}px`;
    el.style.transform = `rotate(${entry.rotation}deg)${entry.flipH ? " scaleX(-1)" : ""}${entry.flipV ? " scaleY(-1)" : ""}`;
    el.title = source.label;

    const svg = document.createElementNS(SVG_NS, "svg");
    svg.setAttribute("viewBox", `0 0 ${box.width} ${box.height}`);
    svg.classList.add("component__symbol");
    // Variante "board": mesmo corpo/aparência do esquemático (SimulIDE real não tem NENHUM `paint()`
    // alternativo pra Board -- verificado em `push.cpp`/`custombutton.cpp`/`component.cpp`), só sem
    // leads/rótulos de pino (`Component::setHidden(true,true,true)` real esconde TODO `Pin` -- lead
    // inteiro, não só o terminal -- e os dois rótulos). Sem isto, a projeção mostrava o traço do lead
    // (e o rótulo do pino) saindo pra fora da caixa tracejada, junto de 2+ botões idênticos -- achado
    // real relatado (pedido original: "os pinos e rótulos aqui estão aparecendo").
    svg.innerHTML = packageSymbolSvg(source.typeId, source.properties, source.id, "board") ?? componentSymbolSvg(source.typeId, source.properties);
    keepSvgReadoutsUpright(svg, Boolean(entry.flipH), Boolean(entry.flipV));
    el.appendChild(svg);

    let dragStartX = 0;
    let dragStartY = 0;
    let startX = entry.x;
    let startY = entry.y;
    el.addEventListener("pointerdown", (event) => {
      if (event.button !== 0) return;
      event.preventDefault();
      event.stopPropagation();
      dragStartX = event.clientX;
      dragStartY = event.clientY;
      startX = entry.x;
      startY = entry.y;
      el.setPointerCapture(event.pointerId);
      isDraggingComponent = true;

      const onMove = (moveEvent: PointerEvent): void => {
        const zoom = state.viewport.zoom || 1;
        const dx = (moveEvent.clientX - dragStartX) / zoom;
        const dy = (moveEvent.clientY - dragStartY) / zoom;
        el.style.left = `${startX + dx}px`;
        el.style.top = `${startY + dy}px`;
      };
      const onUp = (upEvent: PointerEvent): void => {
        el.removeEventListener("pointermove", onMove);
        el.removeEventListener("pointerup", onUp);
        el.removeEventListener("pointercancel", onUp);
        isDraggingComponent = false;
        const zoom = state.viewport.zoom || 1;
        const dx = (upEvent.clientX - dragStartX) / zoom;
        const dy = (upEvent.clientY - dragStartY) / zoom;
        state = {
          ...state,
          exposedComponents: state.exposedComponents.map((e) =>
            e.componentId === entry.componentId ? { ...e, x: startX + dx, y: startY + dy } : e
          ),
        };
        persistState();
        render();
      };
      el.addEventListener("pointermove", onMove);
      el.addEventListener("pointerup", onUp, { once: true });
      el.addEventListener("pointercancel", onUp, { once: true });
    });

    el.addEventListener("contextmenu", (event) => {
      event.preventDefault();
      showContextMenu(event, [
        { label: t("rotateCw"), icon: "rotateCw", onClick: () => rotateExposedComponent(entry.componentId, 1) },
        { label: t("rotateCcw"), icon: "rotateCcw", onClick: () => rotateExposedComponent(entry.componentId, -1) },
        { label: t("rotate180"), icon: "rotate180", onClick: () => rotateExposedComponent(entry.componentId, 2) },
        { kind: "separator" },
        { label: t("unexposeComponent"), onClick: () => toggleExposedComponentCommand(entry.componentId) },
      ]);
    });

    canvasContent.appendChild(el);
  }
}

// ────────────────────────────────────────────────────────────────────────────────────────────────
// Undo/Redo (Ctrl+Z/Ctrl+Y) -- 100% client-side, sem verbo IPC dedicado. `state.components`/`wires`
// são mutados livremente pelo resto do arquivo (às vezes por reatribuição imutável, às vezes campo a
// campo direto, ex. `component.x = ...` durante um drag) -- não há como diferenciar "ação distinta"
// por identidade de referência. Em vez disso, aproveita `persistState()` como o funil ÚNICO por onde
// toda mutação relevante já passa (~40 call sites no arquivo, sempre no fim de uma ação discreta ou
// no fim de um drag -- nunca a cada `pointermove` intermediário, ver `onUp` dos handlers de arrasto)
// e compara o conteúdo ANTES/DEPOIS a cada chamada: só empilha um snapshot de undo quando
// `components`/`wires` realmente mudaram desde o último commit (mudança só de seleção não conta,
// senão clicar pra selecionar algo viraria uma ação desfazível).
interface UndoSnapshot {
  components: WebviewComponentModel[];
  topology: CanonicalTopologyDocument;
  selectedComponentIds: string[];
  selectedWireIds: string[];
  symbolMode?: WebviewProjectState["symbolMode"];
  symbolCanvas?: WebviewProjectState["symbolCanvas"];
  hmiApplication?: HmiApplication;
  selectedHmiPageId?: string;
  /** Tabela de definições internas: criar/colar/duplicar/excluir/editar subsistema é desfazível. */
  subsystems?: SubsystemDefinition[];
}

interface UndoHistory {
  undoStack: UndoSnapshot[];
  redoStack: UndoSnapshot[];
  /** Serialização (`components`+`wires`, NUNCA seleção) do último snapshot commitado -- comparado a
   * cada `persistState()` pra decidir se algo que importa mudou. `undefined` até a 1ª chamada. */
  baselineKey: string | undefined;
  baselineSnapshot: UndoSnapshot | undefined;
}

const UNDO_HISTORY_LIMIT = 200;

function createUndoHistory(): UndoHistory {
  return { undoStack: [], redoStack: [], baselineKey: undefined, baselineSnapshot: undefined };
}

function activeUndoHistory(): UndoHistory {
  return mainUndoHistory;
}

function snapshotOfProjectState(project: Pick<WebviewProjectState, "components" | "topology" | "selectedComponentIds" | "selectedWireIds" | "symbolMode" | "symbolCanvas" | "hmiApplication" | "subsystems">): UndoSnapshot {
  return {
    subsystems: project.subsystems ? structuredClone(project.subsystems) : undefined,
    components: structuredClone(project.components),
    topology: structuredClone(project.topology),
    selectedComponentIds: [...project.selectedComponentIds],
    selectedWireIds: [...project.selectedWireIds],
    symbolMode: project.symbolMode,
    symbolCanvas: project.symbolCanvas ? structuredClone(project.symbolCanvas) : undefined,
    hmiApplication: project.hmiApplication ? structuredClone(project.hmiApplication) : undefined,
    selectedHmiPageId: project.hmiApplication?.pages.some((page) => page.id === selectedHmiPageId)
      ? selectedHmiPageId
      : project.hmiApplication?.startPageId,
  };
}

function captureUndoSnapshot(): UndoSnapshot {
  return snapshotOfProjectState({ ...state, components: activeSceneComponents() });
}

/** Chave de comparação -- conteúdo da cena + política/canvas do símbolo (nunca seleção). */
function undoContentKey(snapshot: { components: WebviewComponentModel[]; topology: CanonicalTopologyDocument; symbolMode?: WebviewProjectState["symbolMode"]; symbolCanvas?: WebviewProjectState["symbolCanvas"]; hmiApplication?: HmiApplication; subsystems?: SubsystemDefinition[] }): string {
  const hmiForUndo = snapshot.hmiApplication ? { ...snapshot.hmiApplication, auditExceptions: undefined } : undefined;
  // `topology.revision` fica de fora: é um contador do Host, não conteúdo. Com ele na chave, cada
  // revisão nova virava uma entrada de desfazer idêntica à anterior (Ctrl+Z "sem efeito").
  return JSON.stringify([snapshot.components, snapshot.topology.nodes, snapshot.topology.conductors, snapshot.symbolMode, snapshot.symbolCanvas, hmiForUndo, snapshot.subsystems ?? []]);
}

/** Reseta o histórico (undo E redo) pro estado ATUAL de `state` -- chamado ao entrar/sair da sessão
 * de autoria e na carga inicial, nunca durante edição normal (isso apagaria o histórico do usuário). */
function resetUndoHistory(history: UndoHistory): void {
  history.undoStack = [];
  history.redoStack = [];
  const snapshot = captureUndoSnapshot();
  history.baselineSnapshot = snapshot;
  history.baselineKey = undoContentKey(snapshot);
}

/** Núcleo do commit de undo: `currentKey` é a chave de conteúdo "de agora" (depois da mutação que já
 * aconteceu), comparada contra o último commit (`baselineKey`) -- só empilha (e só CLONA via
 * `captureCurrent`, ver UI-5) se o CONTEÚDO (`components`/`wires`) realmente mudou. `captureCurrent`
 * só é chamada quando precisa MESMO de um snapshot independente (1ª chamada da história, ou
 * conteúdo confirmadamente diferente) -- `currentKey` sozinho (comparação de string, sem clonar
 * nada) já resolve o caso comum de "chamada seguiu só uma troca de seleção, nada mudou de verdade".
 * Compartilhado por dois chamadores: `recordUndoSnapshotIfChanged` (mutação local, ex. `component.x
 * =` num drag, `persistState()` já chamada em seguida) e o handler de `"syncState"` (mutação
 * aplicada pelo HOST, ex. `deleteSelectedItems` fora de autoria só manda
 * `requestRemoveComponent`/`Wire` e espera a Extension devolver o estado já sem o item removido --
 * `state` local nunca muda antes disso, então sem este 2º caminho a remoção nunca viraria uma
 * entrada de undo). */
function recordUndoTransition(currentKey: string, captureCurrent: () => UndoSnapshot): void {
  // Painel Visual: o desfazer da tela é do Host (sobrevive à recriação da Webview, ADR 0018).
  if (isApplyingUndoSnapshot || visualRole) return;
  const history = activeUndoHistory();
  if (history.baselineKey === undefined) {
    // 1ª chamada desta história (ver `resetUndoHistory` -- normalmente já cobre isto, mas cobre
    // também o caso de uma história nunca inicializada explicitamente).
    history.baselineSnapshot = captureCurrent();
    history.baselineKey = currentKey;
    return;
  }
  if (currentKey === history.baselineKey) return; // só seleção mudou (ou nada) -- não é undoable, nunca clona
  history.undoStack.push(history.baselineSnapshot!);
  if (history.undoStack.length > UNDO_HISTORY_LIMIT) history.undoStack.shift();
  history.redoStack = []; // qualquer ação nova invalida o redo, igual a qualquer editor de verdade
  history.baselineSnapshot = captureCurrent();
  history.baselineKey = currentKey;
}

/** UI-5: computa a chave de comparação DIRETO do `state` vivo (`JSON.stringify`, sem
 * `structuredClone` primeiro) -- só paga o clone caro (`captureUndoSnapshot`) se a chave realmente
 * diferir da última commitada. A maioria das ~49 chamadas de `persistState()` no arquivo segue uma
 * mudança de SELEÇÃO apenas (nunca vira entrada de undo, ver `undoContentKey`) -- antes clonava
 * `components`/`wires` inteiros só pra descobrir isso a cada uma. */
function recordUndoSnapshotIfChanged(): void {
  const currentKey = undoContentKey({ components: activeSceneComponents(), topology: state.topology, symbolMode: state.symbolMode, symbolCanvas: state.symbolCanvas, hmiApplication: state.hmiApplication, subsystems: state.subsystems });
  recordUndoTransition(currentKey, captureUndoSnapshot);
}

/** Aplica um snapshot (de undo OU redo) como o novo `state.components`/`wires`/seleção -- mesmo
 * princípio do handler de `"init"`/`"syncState"` (`state = message.project; render();`), só que sem
 * round-trip pela Extension. Cancela qualquer fio em desenho/seleção de segmento-de-fio em curso
 * (índices/ids ali podem não corresponder mais aos fios restaurados). */
function applyUndoSnapshot(snapshot: UndoSnapshot): void {
  isApplyingUndoSnapshot = true;
  try {
    const currentAuditExceptions = state.hmiApplication?.auditExceptions ?? [];
    const restoredHmi = snapshot.hmiApplication ? structuredClone(snapshot.hmiApplication) : undefined;
    if (restoredHmi && currentAuditExceptions.length > 0) restoredHmi.auditExceptions = currentAuditExceptions;
    state = { ...state, hmiApplication: restoredHmi };
    selectedHmiPageId = snapshot.hmiApplication?.pages.some((page) => page.id === snapshot.selectedHmiPageId)
      ? snapshot.selectedHmiPageId
      : snapshot.hmiApplication?.startPageId;
    const restoredHmiPage = snapshot.hmiApplication?.pages.find((page) => page.id === selectedHmiPageId);
    // O snapshot continua guardado nas pilhas de desfazer/refazer: o estado vivo recebe CÓPIAS.
    // Sem isso, toda edição feita depois de um Ctrl+Z (arrastes mexem em `component.x`/`wire.points`
    // no lugar) alterava também o snapshot guardado, e os passos seguintes de desfazer/refazer
    // voltavam para estados errados. O antigo eco do Host mascarava isso ao trocar `state` logo em
    // seguida por uma cópia vinda de fora.
    const restoredComponents = structuredClone(snapshot.components);
    hmiSceneCache = subcircuitEditorMode === "hmi" && restoredHmiPage
      ? {
          pageId: restoredHmiPage.id,
          elements: restoredComponents,
          sourceByElementId: new Map(restoredHmiPage.elements.flatMap((element) =>
            element.componentId ? [[element.id, element.componentId] as const] : [])),
        }
      : undefined;
    setActiveSceneComponents(restoredComponents);
    // A revisão é um contador do Host: desfazer restaura o conteúdo, nunca volta o número.
    state.topology = { ...structuredClone(snapshot.topology), revision: state.topology.revision };
    state.selectedComponentIds = [...snapshot.selectedComponentIds];
    state.selectedWireIds = [...snapshot.selectedWireIds];
    state.symbolMode = snapshot.symbolMode;
    state.symbolCanvas = snapshot.symbolCanvas ? structuredClone(snapshot.symbolCanvas) : undefined;
    // Restaura a tabela junto: o host reconcilia catálogo/Core ao receber o projeto (`projectChanged`).
    state.subsystems = snapshot.subsystems ? structuredClone(snapshot.subsystems) : [];
    clearPendingWire();
    selectedWireSegment = undefined;
    selectedWireCorner = undefined;
    selectedTextLabels = [];
    hideContextMenu();
    persistState();
    render();
  } finally {
    isApplyingUndoSnapshot = false;
  }
}

/** Profundidade do nível em edição: 0 == documento principal. */
function editingDepth(context: WebviewProjectState["subcircuitEditingContext"]): number {
  return context ? Math.max(1, (context.path?.length ?? 2) - 1) : 0;
}

/** Um histórico de desfazer POR NÍVEL: entrar num subsistema guarda o histórico do nível de fora e
 * começa um novo; voltar restaura o de fora e registra a mudança da tabela (definição editada/criada
 * lá dentro) como UM passo desfazível deste nível. */
const outerUndoHistories: UndoHistory[] = [];
function switchUndoHistoryLevel(previousDepth: number, nextDepth: number): void {
  if (nextDepth > previousDepth) {
    outerUndoHistories.push(mainUndoHistory);
    mainUndoHistory = createUndoHistory();
    resetUndoHistory(mainUndoHistory);
    return;
  }
  const restored = nextDepth < previousDepth ? outerUndoHistories.pop() : undefined;
  if (!restored) {
    resetUndoHistory(mainUndoHistory);
    return;
  }
  mainUndoHistory = restored;
  recordUndoSnapshotIfChanged();
}

function undo(): void {
  if (visualRole) {
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestVisualUndo", documentId: visualRole.documentId });
    return;
  }
  const history = activeUndoHistory();
  if (history.undoStack.length === 0) return;
  const previous = history.undoStack.pop()!;
  history.redoStack.push(history.baselineSnapshot ?? captureUndoSnapshot());
  history.baselineSnapshot = previous;
  history.baselineKey = undoContentKey(previous);
  applyUndoSnapshot(previous);
}

function redo(): void {
  if (visualRole) {
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestVisualRedo", documentId: visualRole.documentId });
    return;
  }
  const history = activeUndoHistory();
  if (history.redoStack.length === 0) return;
  const next = history.redoStack.pop()!;
  history.undoStack.push(history.baselineSnapshot ?? captureUndoSnapshot());
  history.baselineSnapshot = next;
  history.baselineKey = undoContentKey(next);
  applyUndoSnapshot(next);
}
// ────────────────────────────────────────────────────────────────────────────────────────────────

/** Painel Visual: a tela inteira vai ao Host só quando o CONTEÚDO mudou (seleção/zoom não). */
function persistVisualDocument(): void {
  normalizeMathActivities();
  commitHmiSceneToPage();
  storeWebviewState();
  const doc = state.hmiApplication as VisualDocument | undefined;
  if (!doc || !visualRole) return;
  const key = JSON.stringify(doc);
  if (key === lastSentVisualDocumentKey) return;
  lastSentVisualDocumentKey = key;
  visualStats.documentSends += 1;
  vscode?.postMessage({ version: WEBVIEW_MESSAGE_VERSION, type: "visualDocumentChanged", documentId: visualRole.documentId, document: doc });
}

/** Painel Visual: página, zoom/pan, edição/operação e contexto -- o Host devolve isto quando a
 * Webview renasce numa janela nova e quando a tela é reaberta. */
function sendVisualSession(): void {
  if (!visualRole) return;
  const session: VisualSession = { pageId: selectedHmiPageId, viewport: state.viewport, editing: !hmiPresentationMode, context: visualContext, labPresentation };
  vscode?.postMessage({ version: WEBVIEW_MESSAGE_VERSION, type: "visualSessionChanged", documentId: visualRole.documentId, session });
}

function requestVisualWindow(action: "dock" | "undock" | "fullscreen" | "exitFullscreen" | "toggleContext"): void {
  if (!visualRole) return;
  hideContextMenu();
  vscode?.postMessage({ version: WEBVIEW_MESSAGE_VERSION, type: "visualWindowRequest", documentId: visualRole.documentId, action });
}

function persistState(): void {
  if (visualRole) {
    persistVisualDocument();
    return;
  }
  commitHmiSceneToPage();
  // Qualquer edição geométrica/visual direta sobre o resultado automático passa a ser uma edição
  // personalizada. Operações semânticas de pino regeneram antes de chegar aqui e continuam generic.
  if (state.symbolMode === "generic" && subcircuitEditorMode === "symbol") {
    const expected = regenerateGenericSubcircuitState(state, newComponentId);
    if (JSON.stringify([state.symbolElements, state.symbolCanvas]) !== JSON.stringify([expected.symbolElements, expected.symbolCanvas])) {
      state = { ...state, symbolMode: "custom" };
    }
  }
  recordUndoSnapshotIfChanged();
  storeWebviewState();
  const outbound: WebviewToHostMessage = {
    version: WEBVIEW_MESSAGE_VERSION,
    type: "projectChanged",
    project: state.pendingConnection ? { ...state, pendingConnection: undefined } : state,
  };
  vscode?.postMessage(outbound);
}

/** Só o enquadramento mudou: mensagem pequena em vez de `persistState()` (que tira a chave de desfazer
 * do projeto inteiro, grava o estado com o catálogo no `setState` e manda tudo ao Host -- ~110 ms no
 * II2P13 a cada pausa do zoom, docs/70). O `setState` fica para a próxima edição de verdade: o painel
 * mantém o contexto quando escondido e, recriado, recebe o viewport atual do Host. */
function persistViewport(): void {
  // O enquadramento assentou: os símbolos à vista ganham bitmap no degrau de escala novo.
  refreshSymbolLayersAfterViewportChange();
  if (visualRole) {
    sendVisualSession();
    return;
  }
  const { x, y, zoom } = state.viewport;
  vscode?.postMessage({ version: WEBVIEW_MESSAGE_VERSION, type: "viewportChanged", viewport: { x, y, zoom } } satisfies WebviewToHostMessage);
}

function storeWebviewState(): void {
  // Faceplate: a instância vai junto, para o VS Code restaurar a vista no contexto certo ao recarregar.
  vscode?.setState(visualRole?.faceplate ? { ...state, __visualInstanceId: visualRole.faceplate.instanceId } : state);
}

function send(message: WebviewToHostMessage): void {
  if (subcircuitEditorMode === "hmi" && (message.type === "requestUpdateProperty" || message.type === "requestPreviewProperty") &&
      hmiSceneCache?.elements.some((component) => component.id === message.componentId)) return;
  vscode?.postMessage(message);
}

let pidDialogOverlay: HTMLElement | undefined;
let pidDialogIframe: HTMLIFrameElement | undefined;
let pidDialogComponentId: string | undefined;

function closePidDialog(notifyHost = true): void {
  pidDialogOverlay?.remove();
  pidDialogOverlay = undefined;
  pidDialogIframe = undefined;
  pidDialogComponentId = undefined;
  if (notifyHost) send({ version: WEBVIEW_MESSAGE_VERSION, type: "pidDialogClosed" });
}

function showPidDialog(componentId: string, html: string): void {
  closePidDialog(false);
  const overlay = document.createElement("div");
  overlay.className = "pid-dialog-overlay";
  Object.assign(overlay.style, { position: "fixed", inset: "0", zIndex: "10000", background: "rgba(12, 20, 30, .62)" });
  const dialog = document.createElement("section");
  Object.assign(dialog.style, { position: "fixed", left: "50%", top: "50%", transform: "translate(-50%, -50%)", width: "min(1440px, 96vw)", height: "min(940px, 96vh)", background: "#fff", border: "1px solid #697586", borderRadius: "6px", boxShadow: "0 18px 60px rgba(0,0,0,.45)", overflow: "hidden" });
  const titlebar = document.createElement("div");
  titlebar.textContent = "Sintonia FOPDT";
  Object.assign(titlebar.style, { height: "34px", boxSizing: "border-box", display: "flex", alignItems: "center", padding: "0 44px 0 12px", background: "#263746", color: "#f1f5f9", font: "600 13px/34px sans-serif", cursor: "move", userSelect: "none" });
  const close = document.createElement("button");
  close.type = "button";
  close.textContent = "×";
  close.title = "Fechar Sintonia FOPDT";
  Object.assign(close.style, { position: "absolute", top: "2px", right: "5px", zIndex: "2", width: "28px", height: "28px", border: "1px solid #8a929c", borderRadius: "4px", background: "#fff", color: "#263544", font: "22px/24px sans-serif", cursor: "pointer" });
  close.addEventListener("pointerdown", (event) => event.stopPropagation());
  close.addEventListener("click", () => closePidDialog());
  titlebar.appendChild(close);
  const frame = document.createElement("iframe");
  frame.title = "Sintonia FOPDT";
  frame.style.cssText = "display:block;width:100%;height:calc(100% - 34px);border:0;background:#fff";
  frame.srcdoc = html;
  dialog.append(titlebar, frame);
  titlebar.addEventListener("pointerdown", (event) => {
    if (event.button !== 0 || event.target === close) return;
    const rect = dialog.getBoundingClientRect();
    const offsetX = event.clientX - rect.left;
    const offsetY = event.clientY - rect.top;
    dialog.style.transform = "none";
    dialog.style.left = `${rect.left}px`;
    dialog.style.top = `${rect.top}px`;
    titlebar.setPointerCapture(event.pointerId);
    const move = (moveEvent: PointerEvent) => {
      const left = Math.max(0, Math.min(window.innerWidth - dialog.offsetWidth, moveEvent.clientX - offsetX));
      const top = Math.max(0, Math.min(window.innerHeight - dialog.offsetHeight, moveEvent.clientY - offsetY));
      dialog.style.left = `${left}px`;
      dialog.style.top = `${top}px`;
    };
    const finish = () => {
      titlebar.removeEventListener("pointermove", move);
      titlebar.removeEventListener("pointerup", finish);
      titlebar.removeEventListener("pointercancel", finish);
    };
    titlebar.addEventListener("pointermove", move);
    titlebar.addEventListener("pointerup", finish, { once: true });
    titlebar.addEventListener("pointercancel", finish, { once: true });
    event.preventDefault();
  });
  overlay.appendChild(dialog);
  overlay.addEventListener("click", (event) => { if (event.target === overlay) closePidDialog(); });
  document.body.appendChild(overlay);
  pidDialogOverlay = overlay;
  pidDialogIframe = frame;
  pidDialogComponentId = componentId;
}

window.addEventListener("message", (event: MessageEvent) => {
  if (event.source !== pidDialogIframe?.contentWindow || !event.data || event.data.type !== "pidDialogPropertyChanged") return;
  const message = event.data.message as { type?: string; name?: string; value?: unknown } | undefined;
  if (!message || (message.type !== "pidPropertyChanged" && message.type !== "pidSetpointChanged") || typeof message.name !== "string") return;
  if (typeof message.value !== "boolean" && (typeof message.value !== "number" || !Number.isFinite(message.value))) return;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "pidPropertyChanged", componentId: pidDialogComponentId!, name: message.name, value: message.value });
});

document.addEventListener("keydown", (event) => {
  if (event.key === "Escape" && pidDialogOverlay) closePidDialog();
});

/** F1 abre a referência pelo typeId persistente do componente selecionado. */
window.addEventListener("keydown", (event) => {
  if (event.key !== "F1" || hmiPresentationMode) return;
  event.preventDefault();
  event.stopPropagation();
  const id = state.selectedComponentIds.length ? state.components.find((item) => item.id === state.selectedComponentIds[0])?.typeId : undefined;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenExternal", url: helpCenterUrl(id) });
}, { capture: true });

/** Webviews do VS Code bloqueiam window.prompt/alert (sandbox sem allow-modals); este diálogo os substitui. */
function askText(message: string, initial?: string): Promise<string | null> {
  return new Promise((resolve) => {
    const dialog = document.createElement("dialog");
    dialog.style.cssText = "padding:16px;min-width:320px;max-width:520px;";
    const form = document.createElement("form");
    form.method = "dialog";
    const label = document.createElement("p");
    label.style.whiteSpace = "pre-wrap";
    label.textContent = message;
    form.appendChild(label);
    let input: HTMLInputElement | undefined;
    if (initial !== undefined) {
      input = document.createElement("input");
      input.type = "text";
      input.value = initial;
      input.style.width = "100%";
      form.appendChild(input);
    }
    const actions = document.createElement("div");
    actions.style.cssText = "display:flex;gap:8px;justify-content:flex-end;margin-top:12px;";
    const ok = document.createElement("button");
    ok.type = "submit";
    ok.textContent = "OK";
    actions.appendChild(ok);
    if (input) {
      const cancel = document.createElement("button");
      cancel.type = "button";
      cancel.textContent = currentLocale() === "pt-BR" ? "Cancelar" : "Cancel";
      cancel.addEventListener("click", () => dialog.close());
      actions.appendChild(cancel);
    }
    form.appendChild(actions);
    dialog.appendChild(form);
    let submitted = false;
    form.addEventListener("submit", () => { submitted = true; });
    dialog.addEventListener("close", () => {
      const value = submitted ? (input?.value ?? "") : null;
      dialog.remove();
      resolve(value);
    });
    document.body.appendChild(dialog);
    dialog.showModal();
    input?.focus();
    input?.select();
  });
}

async function createHmiPageFromSelection(): Promise<void> {
  if (subcircuitEditorMode === "hmi") commitHmiSceneToPage();
  const selectedItems = activeSceneComponents().filter((component) =>
    state.selectedComponentIds.includes(component.id) && component.typeId !== TUNNEL_TYPE_ID && component.typeId !== "connectors.signal_tunnel");
  const name = (await askText(currentLocale() === "pt-BR" ? "Nome da página HMI:" : "HMI page name:",
    `${currentLocale() === "pt-BR" ? "Página" : "Page"} ${(state.hmiApplication?.pages.length ?? 0) + 1}`))?.trim();
  if (!name) return;
  const pageId = `hmi-page-${Date.now()}-${Math.floor(Math.random() * 1_000_000)}`;
  const page = {
    id: pageId,
    name,
    width: 1920,
    height: 1080,
    elements: selectedItems.map((component) => {
      const box = componentBox(component.typeId, component.properties);
      const sourceComponentId = hmiSceneCache?.sourceByElementId.get(component.id) ??
        (state.components.some((entry) => entry.id === component.id) ? component.id : undefined);
      const properties = { ...component.properties };
      delete properties.__simulideSceneScaleX; delete properties.__simulideSceneScaleY;
      const source = sourceComponentId ? state.components.find((entry) => entry.id === sourceComponentId) : undefined;
      const overrides = !source ? properties : JSON.stringify(properties) !== JSON.stringify(source.properties) ? properties : undefined;
      return {
        id: `hmi-element-${Date.now()}-${Math.floor(Math.random() * 1_000_000)}-${component.id}`,
        ...(sourceComponentId ? { componentId: sourceComponentId } : { typeId: component.typeId, label: component.label }),
        ...(overrides ? { properties: overrides } : {}),
        visual: { x: component.x, y: component.y, width: box.width, height: box.height, rotation: component.rotation },
      };
    }),
    navigation: [],
  };
  const pages = [...(state.hmiApplication?.pages ?? []), page];
  // Espalha o que já existia (STALE, auditoria e, numa Tela HMI, identidade/título/apresentação).
  state = { ...state, hmiApplication: { ...state.hmiApplication, startPageId: state.hmiApplication?.startPageId ?? pageId, pages } };
  persistState();
  render();
  openHmiDesigner(pageId);
}

function openHmiDesigner(initialPageId?: string): void {
  if (initialPageId && initialPageId !== selectedHmiPageId) {
    if (subcircuitEditorMode === "hmi") commitHmiSceneToPage();
    selectedHmiPageId = initialPageId;
    hmiSceneCache = undefined;
    clearSelection();
  }
  if (!state.hmiApplication?.pages.length) return;
  if (subcircuitEditorMode === "hmi") { render(); zoomToFitAllDeferred(); }
  else setSubcircuitEditorMode("hmi");
}

function setHmiStartPage(): void {
  const page = hmiPageForEditing();
  if (!page || !state.hmiApplication) return;
  state = { ...state, hmiApplication: { ...state.hmiApplication, startPageId: page.id } };
  persistState(); render();
}

async function setHmiPageDimensions(): Promise<void> {
  const page = hmiPageForEditing();
  if (!page || !state.hmiApplication) return;
  const widthText = (await askText(currentLocale() === "pt-BR" ? "Largura da página HMI:" : "HMI page width:", String(page.width)))?.trim();
  if (!widthText) return;
  const heightText = (await askText(currentLocale() === "pt-BR" ? "Altura da página HMI:" : "HMI page height:", String(page.height)))?.trim();
  if (!heightText) return;
  const width = Number(widthText);
  const height = Number(heightText);
  if (!Number.isFinite(width) || width <= 0 || !Number.isFinite(height) || height <= 0) {
    await askText(currentLocale() === "pt-BR" ? "As dimensões devem ser números maiores que zero." : "Dimensions must be numbers greater than zero.");
    return;
  }
  if (!state.hmiApplication) return;
  commitHmiSceneToPage();
  state = { ...state, hmiApplication: { ...state.hmiApplication, pages: state.hmiApplication.pages.map((entry) =>
    entry.id === page.id ? {
      ...entry,
      width,
      height,
      navigation: entry.navigation?.map((item) => {
        const visualWidth = Math.min(item.visual.width, width);
        const visualHeight = Math.min(item.visual.height, height);
        return { ...item, visual: {
          ...item.visual,
          x: Math.max(0, Math.min(width - visualWidth, item.visual.x)),
          y: Math.max(0, Math.min(height - visualHeight, item.visual.y)),
          width: visualWidth,
          height: visualHeight,
        } };
      }),
    } : entry) } };
  persistState();
  render();
  zoomToFitAllDeferred();
}

async function setHmiStaleTimeout(): Promise<void> {
  const app = state.hmiApplication;
  if (!app) return;
  const response = await askText(
    currentLocale() === "pt-BR"
      ? "Marcar bindings como STALE apos quantos ms sem novo frame? Use 0 para desativar."
      : "Mark bindings STALE after how many ms without a new frame? Use 0 to disable.",
    String(app.staleAfterMs ?? 0),
  );
  if (response === null) return;
  const value = Number(response.trim());
  if (!Number.isFinite(value) || value < 0) {
    await askText(currentLocale() === "pt-BR" ? "Informe um numero finito nao negativo." : "Enter a finite non-negative number.");
    return;
  }
  const { staleAfterMs: _staleAfterMs, ...rest } = app;
  state = { ...state, hmiApplication: { ...rest, ...(value > 0 ? { staleAfterMs: value } : {}) } };
  persistState();
  updateTelemetryStaleness();
  render();
}

function verifyHmiDesign(): void {
  const app = state.hmiApplication;
  if (!app) return;
  const writablePropertiesByComponentId = Object.fromEntries(
    state.components.map((component) => [component.id, graphicalActionPropertyNames(component).map((property) => property.id)]),
  );
  const { issues, warnings, profile } = auditHmiApplication(
    app,
    state.components,
    state.catalog,
    writablePropertiesByComponentId,
    currentLocale(),
    Date.now(),
  );
  propertyDialog.innerHTML = "";
  propertyDialog.className = "property-dialog property-dialog--hmi-audit";
  const sheet = document.createElement("section");
  sheet.className = "property-sheet hmi-audit-results";
  const title = document.createElement("div");
  title.className = "property-sheet__titlebar";
  const heading = document.createElement("div");
  heading.className = "property-sheet__uid";
  heading.textContent = currentLocale() === "pt-BR" ? "Resultado da verificação HMI" : "HMI verification results";
  const close = document.createElement("button");
  close.type = "button";
  close.className = "property-sheet__window-close";
  close.textContent = "×";
  close.addEventListener("click", () => propertyDialog.close());
  title.append(heading, close);
  sheet.appendChild(title);
  const summary = document.createElement("p");
  summary.textContent = currentLocale() === "pt-BR"
    ? `${issues.length} problema(s); ${warnings.length} aviso(s). Selecione um item para abrir sua página.`
    : `${issues.length} issue(s); ${warnings.length} warning(s). Select a finding to open its page.`;
  sheet.appendChild(summary);
  const exportAuditReport = async (format: "json" | "html"): Promise<void> => {
    try {
      const includeProjectText = window.confirm(currentLocale() === "pt-BR"
        ? "Incluir nomes de páginas/componentes, mensagens originais e justificativas de exceção? OK inclui esses textos. Cancel exporta a versão redigida, mantendo IDs e caminhos de evidência."
        : "Include page/component names, original messages, and exception rationales? OK includes this project text. Cancel exports the redacted version, keeping IDs and evidence paths.");
      const evidence = await fingerprintHmiAuditInputs(app, state.components, state.catalog);
      const report = createHmiAuditReport({ issues, warnings, profile }, currentLocale(), new Date().toISOString(), profile, evidence, includeProjectText ? "full" : "redacted");
      if (format === "json") downloadHmiAuditArtifact(JSON.stringify(report, null, 2), "application/json;charset=utf-8", "lasecsimul-hmi-audit.json");
      else downloadHmiAuditArtifact(createHmiAuditHtml(report), "text/html;charset=utf-8", "lasecsimul-hmi-audit.html");
    } catch {
      window.alert(currentLocale() === "pt-BR" ? "Não foi possível calcular os fingerprints SHA-256 do relatório." : "Could not calculate the report SHA-256 fingerprints.");
    }
  };
  const exportButton = document.createElement("button");
  exportButton.type = "button";
  exportButton.className = "hmi-audit-results__export";
  exportButton.textContent = currentLocale() === "pt-BR" ? "Exportar relatório JSON" : "Export JSON report";
  exportButton.addEventListener("click", () => { void exportAuditReport("json"); });
  sheet.appendChild(exportButton);
  const exportHtmlButton = document.createElement("button");
  exportHtmlButton.type = "button";
  exportHtmlButton.className = "hmi-audit-results__export";
  exportHtmlButton.textContent = currentLocale() === "pt-BR" ? "Exportar relatório HTML" : "Export HTML report";
  exportHtmlButton.addEventListener("click", () => { void exportAuditReport("html"); });
  sheet.appendChild(exportHtmlButton);
  const profileDetails = document.createElement("details");
  profileDetails.className = "hmi-audit-results__profile";
  const profileSummary = document.createElement("summary");
  profileSummary.textContent = currentLocale() === "pt-BR" ? `Perfil ${profile?.name ?? "Padrão"} v${profile?.version ?? 1} · Configurar regras` : `Profile ${profile?.name ?? "Default"} v${profile?.version ?? 1} · Configure rules`;
  profileDetails.appendChild(profileSummary);
  const profileHelp = document.createElement("p");
  profileHelp.textContent = currentLocale() === "pt-BR" ? "Desmarque apenas regras cuja análise não se aplica. Regras desativadas ficam registradas nas exportações." : "Disable only rules that do not apply. Disabled rules are recorded in report exports.";
  profileDetails.appendChild(profileHelp);
  const disabledRuleIds = new Set(profile?.disabledRuleIds ?? []);
  const ruleChecks: Array<{ id: string; input: HTMLInputElement }> = [];
  const profileRuleList = document.createElement("div");
  profileRuleList.className = "hmi-audit-results__profile-rules";
  const registeredRuleIds = new Set<string>(HMI_AUDIT_RULE_IDS);
  for (const ruleId of HMI_AUDIT_RULE_IDS) {
    const label = document.createElement("label");
    const input = document.createElement("input");
    input.type = "checkbox";
    input.checked = !disabledRuleIds.has(ruleId);
    label.append(input, document.createTextNode(ruleId));
    profileRuleList.appendChild(label);
    ruleChecks.push({ id: ruleId, input });
  }
  const unknownDisabledRuleIds = [...disabledRuleIds].filter((ruleId) => !registeredRuleIds.has(ruleId));
  if (unknownDisabledRuleIds.length > 0) {
    const unknown = document.createElement("p");
    unknown.textContent = `${currentLocale() === "pt-BR" ? "IDs de regras de plugins/perfis preservados:" : "Plugin/profile rule IDs preserved:"} ${unknownDisabledRuleIds.join(", ")}`;
    profileDetails.appendChild(unknown);
  }
  profileDetails.appendChild(profileRuleList);
  const saveProfile = document.createElement("button");
  saveProfile.type = "button";
  saveProfile.className = "hmi-audit-results__export";
  saveProfile.textContent = currentLocale() === "pt-BR" ? "Salvar perfil" : "Save profile";
  saveProfile.addEventListener("click", () => {
    const nextDisabled = [...unknownDisabledRuleIds, ...ruleChecks.filter(({ input }) => !input.checked).map(({ id }) => id)];
    const currentProfile = app.auditRuleProfile ?? defaultHmiAuditRuleProfile(currentLocale());
    if (JSON.stringify([...currentProfile.disabledRuleIds].sort()) === JSON.stringify([...nextDisabled].sort())) return;
    const nextProfile = { ...currentProfile, version: currentProfile.version + 1, disabledRuleIds: [...nextDisabled] };
    state = { ...state, hmiApplication: { ...app, auditRuleProfile: nextProfile } };
    persistState();
    verifyHmiDesign();
  });
  profileDetails.appendChild(saveProfile);
  sheet.appendChild(profileDetails);
  if (issues.length === 0 && warnings.length === 0) {
    const clean = document.createElement("p");
    clean.textContent = currentLocale() === "pt-BR"
      ? "Nenhum achado nas regras habilitadas. Isto nao declara conformidade normativa."
      : "No findings for the enabled rules. This does not declare normative compliance.";
    sheet.appendChild(clean);
  }
  const allFindings = [
    ...issues.map((finding) => ({ ...finding, severity: "issue" as const })),
    ...warnings.map((finding) => ({ ...finding, severity: "warning" as const })),
  ];
  const filters = document.createElement("div");
  filters.className = "hmi-audit-results__filters";
  const makeFilter = (label: string, allLabel: string): HTMLSelectElement => {
    const select = document.createElement("select");
    select.setAttribute("aria-label", label);
    const allOption = document.createElement("option");
    allOption.value = "";
    allOption.textContent = allLabel;
    select.appendChild(allOption);
    filters.appendChild(select);
    return select;
  };
  const severityFilter = makeFilter(currentLocale() === "pt-BR" ? "Filtrar por severidade" : "Filter by severity", currentLocale() === "pt-BR" ? "Todas as severidades" : "All severities");
  for (const [value, label] of [["issue", currentLocale() === "pt-BR" ? "Problemas" : "Issues"], ["warning", currentLocale() === "pt-BR" ? "Avisos" : "Warnings"]] as const) {
    const option = document.createElement("option"); option.value = value; option.textContent = label; severityFilter.appendChild(option);
  }
  const pageFilter = makeFilter(currentLocale() === "pt-BR" ? "Filtrar por página" : "Filter by page", currentLocale() === "pt-BR" ? "Todas as páginas" : "All pages");
  const pagesById = new Map(allFindings.map((finding) => [finding.pageId, finding.pageName]));
  for (const [id, name] of pagesById) {
    const option = document.createElement("option"); option.value = id; option.textContent = `${name} (${id})`; pageFilter.appendChild(option);
  }
  const componentFilter = makeFilter(currentLocale() === "pt-BR" ? "Filtrar por componente" : "Filter by component", currentLocale() === "pt-BR" ? "Todos os componentes" : "All components");
  const componentsById = new Map(allFindings.flatMap((finding) => finding.componentId
    ? [[finding.componentId, finding.componentLabel ?? finding.componentId] as const]
    : []));
  for (const [id, label] of componentsById) {
    const option = document.createElement("option"); option.value = id; option.textContent = `${label} (${id})`; componentFilter.appendChild(option);
  }
  const ruleFilter = makeFilter(currentLocale() === "pt-BR" ? "Filtrar por regra" : "Filter by rule", currentLocale() === "pt-BR" ? "Todas as regras" : "All rules");
  for (const ruleId of new Set(allFindings.map((finding) => finding.ruleId))) {
    const option = document.createElement("option"); option.value = ruleId; option.textContent = ruleId; ruleFilter.appendChild(option);
  }
  const statusFilter = makeFilter(currentLocale() === "pt-BR" ? "Filtrar por status" : "Filter by status", currentLocale() === "pt-BR" ? "Todos os status" : "All statuses");
  for (const [value, label] of [["open", currentLocale() === "pt-BR" ? "Em aberto" : "Open"], ["excepted", currentLocale() === "pt-BR" ? "Com exceção" : "Excepted"], ["expired", currentLocale() === "pt-BR" ? "Exceção vencida" : "Exception expired"], ["revoked", currentLocale() === "pt-BR" ? "Exceção revogada" : "Exception revoked"]] as const) {
    const option = document.createElement("option"); option.value = value; option.textContent = label; statusFilter.appendChild(option);
  }
  sheet.appendChild(filters);
  const list = document.createElement("div");
  list.className = "hmi-audit-results__list";
  if (allFindings.length === 0) {
    filters.hidden = true;
    list.hidden = true;
  }
  const renderFindings = (): void => {
    list.innerHTML = "";
    const filtered = filterHmiAuditFindings(allFindings, {
      severity: (severityFilter.value || undefined) as "issue" | "warning" | undefined,
      pageId: pageFilter.value || undefined,
      ruleId: ruleFilter.value || undefined,
      componentId: componentFilter.value || undefined,
      status: (statusFilter.value || undefined) as import("./hmiAudit.js").HmiAuditStatus | undefined,
    });
    if (filtered.length === 0) {
      const empty = document.createElement("p");
      empty.textContent = currentLocale() === "pt-BR" ? "Nenhum achado corresponde aos filtros." : "No findings match these filters.";
      list.appendChild(empty);
      return;
    }
    for (const kind of ["issue", "warning"] as const) {
      const findings = filtered.filter((finding) => finding.severity === kind);
      if (findings.length === 0) continue;
      const groupTitle = document.createElement("h3");
      groupTitle.textContent = kind === "issue"
        ? (currentLocale() === "pt-BR" ? "Problemas" : "Issues")
        : (currentLocale() === "pt-BR" ? "Avisos" : "Warnings");
      list.appendChild(groupTitle);
      for (const finding of findings.slice(0, 100)) {
        const row = document.createElement("div");
        row.className = "hmi-audit-results__finding-row";
        const findingCopy = document.createElement("div");
        findingCopy.className = "hmi-audit-results__finding-copy";
        const button = document.createElement("button");
        button.type = "button";
        button.className = `hmi-audit-results__finding hmi-audit-results__finding--${kind}`;
        const status = finding.status ?? "open";
        const statusLabel = currentLocale() === "pt-BR"
          ? ({ open: "Em aberto", excepted: "Com exceção", expired: "Exceção vencida", revoked: "Exceção revogada" } as const)[status]
          : ({ open: "Open", excepted: "Excepted", expired: "Exception expired", revoked: "Exception revoked" } as const)[status];
        button.textContent = `[${statusLabel}] ${finding.pageName} · ${finding.message}${finding.exception ? ` — ${finding.exception.reviewer}: ${finding.exception.reason}` : ""}`;
        button.addEventListener("click", () => {
          propertyDialog.close();
          selectedHmiPageId = finding.pageId;
          hmiSceneCache = undefined;
          state.selectedComponentIds = finding.elementId ? [finding.elementId] : [];
          state.selectedWireIds = [];
          render();
          zoomToFitAllDeferred();
        });
        findingCopy.appendChild(button);
        const recommendation = document.createElement("p");
        recommendation.className = "hmi-audit-results__recommendation";
        recommendation.textContent = `${currentLocale() === "pt-BR" ? "Próximo passo" : "Recommendation"}: ${finding.recommendation ?? ""}`;
        findingCopy.appendChild(recommendation);
        row.appendChild(findingCopy);
        const decision = document.createElement("button");
        decision.type = "button";
        decision.className = "hmi-audit-results__decision";
        decision.textContent = status === "excepted" ? (currentLocale() === "pt-BR" ? "Revogar exceção" : "Revoke exception") : (currentLocale() === "pt-BR" ? "Registrar exceção" : "Record exception");
        decision.addEventListener("click", () => {
          const reviewer = window.prompt(currentLocale() === "pt-BR" ? "Responsável pela revisão:" : "Reviewer:")?.trim();
          if (!reviewer) return;
          const reason = window.prompt(currentLocale() === "pt-BR" ? "Justificativa obrigatória:" : "Required rationale:")?.trim();
          if (!reason) return;
          let expiresAt: string | undefined;
          const action = status === "excepted" ? "revoked" as const : "accepted" as const;
          if (action === "accepted") {
            const expiry = window.prompt(currentLocale() === "pt-BR" ? "Validade opcional (AAAA-MM-DD); deixe vazio para sem vencimento:" : "Optional expiry (YYYY-MM-DD); leave empty for no expiry:")?.trim();
            if (expiry) {
              const parsed = new Date(`${expiry}T23:59:59.999Z`);
              if (!/^\d{4}-\d{2}-\d{2}$/.test(expiry) || Number.isNaN(parsed.getTime()) || parsed.toISOString().slice(0, 10) !== expiry) {
                window.alert(currentLocale() === "pt-BR" ? "Data inválida. Use AAAA-MM-DD." : "Invalid date. Use YYYY-MM-DD."); return;
              }
              expiresAt = parsed.toISOString();
            }
          }
          const event = { id: `hmi-audit-${Date.now()}-${Math.random().toString(36).slice(2, 9)}`, findingKey: hmiAuditFindingKey(finding), ruleId: finding.ruleId, pageId: finding.pageId, ...(finding.elementId ? { elementId: finding.elementId } : {}), ...(finding.componentId ? { componentId: finding.componentId } : {}), action, reviewer, reason, recordedAt: new Date().toISOString(), ...(expiresAt ? { expiresAt } : {}) };
          state = { ...state, hmiApplication: { ...app, auditExceptions: [...(app.auditExceptions ?? []), event] } };
          persistState();
          verifyHmiDesign();
        });
        row.appendChild(decision);
        list.appendChild(row);
      }
      if (findings.length > 100) {
        const more = document.createElement("p");
        more.textContent = currentLocale() === "pt-BR" ? `Mais ${findings.length - 100} item(ns) nesta seção.` : `${findings.length - 100} more item(s) in this section.`;
        list.appendChild(more);
      }
    }
  };
  for (const filter of [severityFilter, pageFilter, componentFilter, ruleFilter, statusFilter]) filter.addEventListener("change", renderFindings);
  renderFindings();
  sheet.appendChild(list);
  propertyDialog.appendChild(sheet);
  if (!propertyDialog.open) propertyDialog.showModal();
}

function downloadHmiAuditArtifact(content: string, mimeType: string, fileName: string): void {
  const blob = new Blob([content], { type: mimeType });
  const url = URL.createObjectURL(blob);
  const link = document.createElement("a");
  link.href = url;
  link.download = fileName;
  document.body.appendChild(link);
  link.click();
  link.remove();
  window.setTimeout(() => URL.revokeObjectURL(url), 1000);
}

async function renameHmiPage(): Promise<void> {
  const page = hmiPageForEditing();
  if (!page || !state.hmiApplication) return;
  const name = (await askText(currentLocale() === "pt-BR" ? "Nome da página HMI:" : "HMI page name:", page.name))?.trim();
  if (!name || !state.hmiApplication) return;
  state = { ...state, hmiApplication: { ...state.hmiApplication, pages: state.hmiApplication.pages.map((entry) => entry.id === page.id ? { ...entry, name } : entry) } };
  persistState(); render();
}

async function addHmiPageNavigation(): Promise<void> {
  const page = hmiPageForEditing();
  const app = state.hmiApplication;
  if (!page || !app) return;
  const choices = app.pages.filter((entry) => entry.id !== page.id);
  if (!choices.length) return;
  const choiceList = choices.map((entry, index) => `${index + 1}. ${entry.name}`).join("\n");
  const targetIndexText = (await askText(currentLocale() === "pt-BR"
    ? `Número da página de destino:\n${choiceList}`
    : `Destination page number:\n${choiceList}`, ""))?.trim();
  if (!targetIndexText) return;
  const targetIndex = Number(targetIndexText);
  const target = Number.isInteger(targetIndex) && targetIndex >= 1 ? choices[targetIndex - 1] : undefined;
  if (!target) {
    await askText(currentLocale() === "pt-BR" ? "Número de página inválido." : "Invalid page number.");
    return;
  }
  const label = (await askText(currentLocale() === "pt-BR" ? "Texto do atalho:" : "Shortcut label:", target.name))?.trim();
  if (!label) return;
  const navigation = [...(page.navigation ?? []).filter((item) => item.targetPageId !== target.id), {
    id: `hmi-nav-${Date.now()}-${Math.floor(Math.random() * 1_000_000)}`, label, targetPageId: target.id,
    visual: defaultHmiNavigationVisual(page.width, page.height, [
      ...page.elements.map((element) => element.visual),
      ...(page.navigation ?? []).map((item) => item.visual),
    ]),
  }];
  state = { ...state, hmiApplication: { ...app, pages: app.pages.map((entry) => entry.id === page.id ? { ...entry, navigation } : entry) } };
  persistState(); render();
}

function navigateHmiPage(targetPageId: string): void {
  if (!state.hmiApplication?.pages.some((page) => page.id === targetPageId)) return;
  if (subcircuitEditorMode === "hmi") commitHmiSceneToPage();
  selectedHmiPageId = targetPageId;
  hmiSceneCache = undefined;
  clearSelection();
  render();
  zoomToFitAllDeferred();
  sendVisualSession();
}

function setHmiPresentationMode(enabled: boolean): void {
  if (subcircuitEditorMode !== "hmi" || hmiPresentationMode === enabled) return;
  if (enabled) {
    commitHmiSceneToPage();
    if (state.hmiApplication?.pages.some((page) => page.id === state.hmiApplication!.startPageId)) {
      selectedHmiPageId = state.hmiApplication.startPageId;
      hmiSceneCache = undefined;
    }
    cancelActiveTool();
    clearSelection();
  }
  hmiPresentationMode = enabled;
  if (enabled) { mathParameterValuesByPage.clear(); activityEditingId = undefined; }
  render();
  if (enabled) zoomToFitAllDeferred();
  sendVisualSession();
}

function removeHmiPageNavigation(navigationId: string): void {
  const page = hmiPageForEditing();
  const app = state.hmiApplication;
  if (!page || !app) return;
  state = { ...state, hmiApplication: { ...app, pages: app.pages.map((entry) => entry.id === page.id
    ? { ...entry, navigation: entry.navigation?.filter((item) => item.id !== navigationId) }
    : entry) } };
  persistState(); render();
}

function deleteHmiPage(): void {
  const appState = state.hmiApplication;
  const page = hmiPageForEditing();
  if (!appState || !page) return;
  if (appState.pages.length <= 1) {
    window.alert(currentLocale() === "pt-BR" ? "O projeto precisa manter ao menos uma página HMI." : "The project must keep at least one HMI page.");
    return;
  }
  commitHmiSceneToPage();
  const pages = state.hmiApplication!.pages.filter((entry) => entry.id !== page.id).map((entry) => ({
    ...entry,
    navigation: entry.navigation?.filter((item) => item.targetPageId !== page.id),
  }));
  const startPageId = state.hmiApplication!.startPageId === page.id ? pages[0]!.id : state.hmiApplication!.startPageId;
  selectedHmiPageId = pages[0]!.id;
  hmiSceneCache = undefined;
  state = { ...state, hmiApplication: { ...state.hmiApplication!, startPageId, pages } };
  clearSelection(); persistState(); render(); zoomToFitAllDeferred();
}

function isComponentSelected(componentId: string): boolean {
  return state.selectedComponentIds.includes(componentId);
}

function isWireSelected(wireId: string): boolean {
  return state.selectedWireIds.includes(wireId);
}

function isWireSegmentSelected(wireId: string, segmentIndex: number): boolean {
  return selectedWireSegment?.wireId === wireId && selectedWireSegment.segmentIndex === segmentIndex;
}

function isWireCornerSelected(wireId: string, pointIndex: number): boolean {
  return selectedWireCorner?.wireId === wireId && selectedWireCorner.pointIndex === pointIndex;
}

function textLabelSelectionKey(componentId: string, kind: ExternalLabelKind): string {
  return `${componentId}::${kind}`;
}

function isTextLabelSelected(componentId: string, kind: ExternalLabelKind): boolean {
  return selectedTextLabels.some((entry) => entry.componentId === componentId && entry.kind === kind);
}

/** Ctrl+clique (pedido real, literal) num rótulo: alterna dentro/fora da seleção de rótulos JÁ
 * existente -- preserva `state.selectedComponentIds` (mistura rótulo+componente, ver comentário de
 * `selectedTextLabels`), diferente de `selectOnlyTextLabel` (substitui tudo). */
function toggleTextLabelSelection(componentId: string, kind: ExternalLabelKind): void {
  activeDialComponentId = undefined;
  selectedWireSegment = undefined;
  selectedWireCorner = undefined;
  selectedTextLabels = isTextLabelSelected(componentId, kind)
    ? selectedTextLabels.filter((entry) => !(entry.componentId === componentId && entry.kind === kind))
    : [...selectedTextLabels, { componentId, kind }];
}

/** Resolve `selectedTextLabels` pros componentes VIVOS (mesmo cuidado de sempre -- um id pode ter
 * sido apagado por fora), na MESMA ordem de seleção do array. */
function getSelectedTextLabels(): { component: WebviewComponentModel; kind: ExternalLabelKind }[] {
  const scene = activeSceneComponents();
  return selectedTextLabels
    .map((entry) => {
      const component = scene.find((candidate) => candidate.id === entry.componentId);
      return component ? { component, kind: entry.kind } : undefined;
    })
    .filter((entry): entry is { component: WebviewComponentModel; kind: ExternalLabelKind } => entry !== undefined);
}

function getSelectedComponents(): WebviewComponentModel[] {
  return activeSceneComponents().filter((component) => state.selectedComponentIds.includes(component.id));
}

/** Primeiro componente selecionado — usado por operações que só fazem sentido pra UM (atalho `r` sem
 * Ctrl, herdado de quando a seleção era singular; abrir o diálogo de propriedades por `Enter`/`P`). */
function getSelectedComponent(): WebviewComponentModel | undefined {
  return getSelectedComponents()[0];
}

/**
 * Agrupamento: `properties.__group` guarda o id do grupo. É propriedade normal do componente, então
 * já sobrevive a salvar/reabrir, copiar/colar e undo/redo sem nenhum campo novo no modelo nem no
 * formato de arquivo -- e um projeto salvo por uma versão anterior simplesmente não tem a chave.
 *
 * O grupo é de SELEÇÃO: mover/girar/apagar já operam sobre a seleção inteira, então expandir a
 * seleção é a implementação completa -- nada vira "um componente composto" (isso é subcircuito,
 * que já existe e tem semântica elétrica própria).
 */
// Prefixo `__ui_`: contrato JÁ existente de "propriedade que nunca vai ao Core"
// (`coreLifecycle.ts::isUiOnlyRuntimeProperty`) -- agrupar componentes ELÉTRICOS não pode tentar
// gravar uma propriedade desconhecida no Core e gerar aviso.
const GROUP_PROPERTY = "__ui_group";

function groupIdOf(component: WebviewComponentModel): string | undefined {
  const raw = component.properties[GROUP_PROPERTY];
  return typeof raw === "string" && raw.length > 0 ? raw : undefined;
}

/** Ids de `componentIds` mais todo companheiro de grupo, sem duplicar e preservando a ordem. */
function expandSelectionToGroups(componentIds: string[]): string[] {
  const components = activeSceneComponents();
  const groups = new Set<string>();
  for (const id of componentIds) {
    const groupId = groupIdOf(components.find((candidate) => candidate.id === id) ?? ({ properties: {} } as WebviewComponentModel));
    if (groupId) groups.add(groupId);
  }
  if (groups.size === 0) return componentIds;
  const out = [...componentIds];
  for (const component of components) {
    const groupId = groupIdOf(component);
    if (groupId && groups.has(groupId) && !out.includes(component.id)) out.push(component.id);
  }
  return out;
}

function groupSelectedComponents(): void {
  const selected = getSelectedComponents();
  if (selected.length < 2) return;
  const groupId = `g-${Date.now().toString(36)}-${Math.floor(Math.random() * 1e6).toString(36)}`;
  for (const component of selected) {
    component.properties[GROUP_PROPERTY] = groupId;
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: GROUP_PROPERTY, value: groupId });
  }
  persistState();
  render();
}

function ungroupSelectedComponents(): void {
  const selected = getSelectedComponents().filter((component) => groupIdOf(component));
  if (selected.length === 0) return;
  for (const component of selected) {
    delete component.properties[GROUP_PROPERTY];
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: GROUP_PROPERTY, value: "" });
  }
  persistState();
  render();
}

function selectOnlyComponent(componentId: string): void {
  activeDialComponentId = undefined;
  state.selectedComponentIds = expandSelectionToGroups([componentId]);
  state.selectedWireIds = [];
  selectedWireSegment = undefined;
  selectedWireCorner = undefined;
  selectedTextLabels = [];
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "selectionChanged", componentId, selectedComponentIds: [...state.selectedComponentIds] });
}

/** Keeps the persistent sidebar in sync with every selection gesture.  The
 * inspector represents one concrete component, so a wire, label, empty, or
 * multi-selection deliberately clears it instead of showing stale values. */
function syncPropertyInspectorSelection(): void {
  const componentId = state.selectedComponentIds.length === 1 ? state.selectedComponentIds[0]! : null;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "selectionChanged", componentId, selectedComponentIds: [...state.selectedComponentIds] });
  renderPropertyDock();
}

function selectOnlyWire(wireId: string, segmentIndex?: number): void {
  activeDialComponentId = undefined;
  state.selectedComponentIds = [];
  state.selectedWireIds = [wireId];
  selectedWireSegment = segmentIndex === undefined ? undefined : { wireId, segmentIndex };
  selectedWireCorner = undefined;
  selectedTextLabels = [];
  syncPropertyInspectorSelection();
}

function selectOnlyWireCorner(wireId: string, pointIndex: number): void {
  activeDialComponentId = undefined;
  state.selectedComponentIds = [];
  state.selectedWireIds = [wireId];
  selectedWireSegment = undefined;
  selectedWireCorner = { wireId, pointIndex };
  selectedTextLabels = [];
  syncPropertyInspectorSelection();
}

function selectOnlyTextLabel(componentId: string, kind: ExternalLabelKind): void {
  activeDialComponentId = undefined;
  state.selectedComponentIds = [];
  state.selectedWireIds = [];
  selectedWireSegment = undefined;
  selectedWireCorner = undefined;
  selectedTextLabels = [{ componentId, kind }];
  syncPropertyInspectorSelection();
}

/** Shift+click: alterna um componente dentro/fora de uma seleção múltipla já existente — convenção
 * comum de desktop, não verificada item-a-item contra o SimulIDE (ver `.spec` seção 13.4). Preserva
 * `selectedTextLabels` (pedido real: "rótulos + componentes juntos" -- alternar um componente nunca
 * derruba rótulos já selecionados). */
function toggleComponentSelection(componentId: string): void {
  activeDialComponentId = undefined;
  selectedWireSegment = undefined;
  selectedWireCorner = undefined;
  const groupIds = expandSelectionToGroups([componentId]);
  state.selectedComponentIds = isComponentSelected(componentId)
    ? state.selectedComponentIds.filter((id) => !groupIds.includes(id))
    : [...state.selectedComponentIds, ...groupIds.filter((id) => !state.selectedComponentIds.includes(id))];
  syncPropertyInspectorSelection();
}

/** Shift/Ctrl+click em fio preserva componentes já selecionados, permitindo mover uma seleção
 * heterogênea como um grupo. Segmento/canto individual deixa de ser o modelo de seleção neste
 * gesto; o condutor inteiro entra ou sai da seleção. Preserva `selectedTextLabels` (mesmo princípio
 * de `toggleComponentSelection`). */
function toggleWireSelection(wireId: string): void {
  activeDialComponentId = undefined;
  selectedWireSegment = undefined;
  selectedWireCorner = undefined;
  state.selectedWireIds = isWireSelected(wireId)
    ? state.selectedWireIds.filter((id) => id !== wireId)
    : [...state.selectedWireIds, wireId];
  syncPropertyInspectorSelection();
}

/** "" (nada) parado/sem amostra; senão "(0.9x)"/"(120%)" -- mesmo espírito de `InfoWidget::setRate()`
 * real do SimulIDE (percentual da velocidade real), achado de auditoria de UI 2026-07-09. */
function simulationRateText(): string {
  if (simulationRate === undefined || simulationStatus !== "running") return "";
  return ` (${Math.round(simulationRate * 100)}%)`;
}

/** Atualização pontual do número de taxa SEM `render()` completo -- chega a cada ~50 ms com o padrão de 20 Hz enquanto
 * roda, um `render()` inteiro nessa cadência seria desperdício (mesmo raciocínio de
 * `updateWiresTouchingComponent` em vez de reconstruir tudo). */
function updateSimulationRateLabel(): void {
  const rateLabel = appBarElement?.querySelector<HTMLElement>(".appbar__status-rate");
  if (rateLabel) rateLabel.textContent = simulationRateText();
}

/** "" (nada) sem MCU no circuito/sem amostra ainda; senão "MCU 62%" -- número SEPARADO do solver
 * elétrico acima (ver comentário de `mcuRealTimeRatio`), achado 2026-07-22. */
function mcuRealTimeRatioText(): string {
  if (mcuRealTimeRatio === undefined || simulationStatus !== "running") return "";
  return `MCU ${Math.round(mcuRealTimeRatio * 100)}%`;
}

/** Abaixo de ~85% do tempo real, o MCU está perceptivelmente atrasado (ex.: `millis()`/UART/timers
 * do firmware não acompanham o relógio de parede) -- destaca visualmente em vez de deixar o número
 * baixo passar despercebido no meio da barra de status. */
function mcuRealTimeRatioIsLow(): boolean {
  return mcuRealTimeRatio !== undefined && simulationStatus === "running" && mcuRealTimeRatio < 0.85;
}

function updateMcuRealTimeRatioLabel(): void {
  const label = appBarElement?.querySelector<HTMLElement>(".appbar__status-mcu-rate");
  if (!label) return;
  label.textContent = mcuRealTimeRatioText();
  label.classList.toggle("appbar__status-mcu-rate--low", mcuRealTimeRatioIsLow());
  label.hidden = mcuRealTimeRatio === undefined || simulationStatus !== "running";
}

function selectionLabel(): string {
  const labels = getSelectedTextLabels();
  const components = getSelectedComponents();
  const wires = state.selectedWireIds;
  const total = components.length + wires.length + labels.length;
  if (total === 0) return t("nothingSelected");
  if (total === 1 && labels.length === 1) {
    const { component, kind } = labels[0]!;
    const suffix = kind === "id" ? "name" : "value";
    return `${component.label} (${suffix})`;
  }
  if (total === 1) return components[0]?.label ?? `${t("wireLabel")} ${wires[0]}`;
  return `${total} itens selecionados`;
}

function clearSelection(): void {
  activeDialComponentId = undefined;
  state.selectedComponentIds = [];
  state.selectedWireIds = [];
  selectedWireSegment = undefined;
  selectedWireCorner = undefined;
  selectedTextLabels = [];
  syncPropertyInspectorSelection();
}

function clearPendingWire(): void {
  state.pendingConnection = undefined;
  wireDraft = undefined;
  pendingWireDockTarget = undefined;
  pendingWireWireTarget = undefined;
  pendingWireDockIndex = undefined;
  syncPendingWireDockVisuals();
  refreshPendingWirePreview();
}

/** Ponto único de cancelamento da ferramenta ativa (derivação de fio EM ANDAMENTO ou posicionamento
 * de componente) -- Esc/botão direito/troca de ferramenta chamam SÓ isto, nunca mexem nas duas flags
 * na mão. As duas ferramentas são MUTUAMENTE EXCLUSIVAS por construção: nenhum caminho de entrada em
 * uma delas (`beginWireDraft`/`beginPlacementMode` abaixo) deixa a outra ativa (ver
 * `docs/27-analise-critica-fios-vs-auditoria-2026-07-11.md`, seção "Análise da FSM"). */
function cancelActiveTool(): void {
  clearPendingWire();
  exitPlacementMode();
}

/** Único ponto de entrada em "derivar fio" (clique num pino, num nó ou em cima de outro fio).
 * Não seleciona nada, não persiste nada e não reconstrói o canvas: começar um fio é instantâneo e
 * só liga o rascunho + o realce dos alvos (mesmo comportamento do SimulIDE, onde apertar num pino
 * apenas cria o conector que passa a seguir o cursor). */
function beginWireDraft(origin: NonNullable<WebviewProjectState["pendingConnection"]>): void {
  if (placingTypeId) exitPlacementMode();
  state.pendingConnection = origin;
  const start = pendingConnectionPosition();
  wireDraft = start ? startWireDraft(start) : undefined;
  pendingWireDockTarget = undefined;
  pendingWireWireTarget = undefined;
  rebuildPendingWireDockIndex();
  syncPendingWireDockVisuals();
  refreshPendingWirePreview();
}

function pendingWireSourcePort(): Pick<DockPort, "ownerId" | "portId" | "kind"> | undefined {
  const pending = state.pendingConnection;
  return pending && pending.kind !== "wire"
    ? { ownerId: pending.componentId, portId: pending.pinId, kind: "electrical" }
    : undefined;
}

/** Resolve all visible real ports once when a gesture starts. Pointermove then
 * searches a compact spatial hash instead of rescanning every component. */
function rebuildPendingWireDockIndex(): void {
  const ports: DockPort[] = [];
  for (const component of activeSceneComponents()) {
    if (component.hidden || component.hiddenByUser) continue;
    for (const pin of component.pins) {
      if (!hasRealPinPosition(component.typeId, pin.id, component.properties)) continue;
      const point = pinScenePosition(component, pin.id);
      if (point) ports.push({ ownerId: component.id, portId: pin.id, point, kind: "electrical" });
    }
  }
  pendingWireDockIndex = buildPortDockIndex(ports);
}

function pinTerminalElement(port: Pick<DockPort, "ownerId" | "portId"> | undefined): SVGCircleElement | null {
  if (!port) return null;
  return document.querySelector<SVGCircleElement>(
    `.pin-terminal[data-component-id="${CSS.escape(port.ownerId)}"][data-pin-id="${CSS.escape(port.portId)}"]`
  );
}

/** Varredura COMPLETA dos realces de pino -- só ao começar/terminar um rascunho e a cada `render()`
 * (que recria os pinos). O alvo magnético do momento é trocado por `setPendingWireTargets`, que
 * toca só os dois pinos envolvidos em vez de todos a cada movimento do mouse. */
function syncPendingWireDockVisuals(): void {
  const canvas = canvasElement ?? document.querySelector<HTMLElement>(".canvas");
  const active = Boolean(state.pendingConnection);
  canvas?.classList.toggle("wire-docking", active);
  const source = pendingWireSourcePort();
  for (const element of Array.from(document.querySelectorAll<SVGCircleElement>(".pin-terminal"))) {
    const ownerId = element.dataset.componentId;
    const isSource = ownerId === source?.ownerId && element.dataset.pinId === source?.portId;
    element.classList.toggle("pin-terminal--active", active && isSource);
    element.classList.toggle("pin-terminal--compatible", active && ownerId !== source?.ownerId);
    element.classList.toggle(
      "pin-terminal--dock-target",
      active && ownerId === pendingWireDockTarget?.ownerId && element.dataset.pinId === pendingWireDockTarget?.portId
    );
  }
  refreshWireDockMarker();
}

function setPendingWireTargets(dock: DockPort | undefined, wireTarget: { wireId: string; point: Point } | undefined): void {
  const previous = pendingWireDockTarget;
  pendingWireDockTarget = dock;
  pendingWireWireTarget = wireTarget;
  if (previous?.ownerId !== dock?.ownerId || previous?.portId !== dock?.portId) {
    pinTerminalElement(previous)?.classList.remove("pin-terminal--dock-target");
    pinTerminalElement(dock)?.classList.add("pin-terminal--dock-target");
  }
  refreshWireDockMarker();
}

/** Marca verde no ponto do fio/nó onde o rascunho vai se ligar -- o usuário vê a junção antes de
 * criá-la. */
function refreshWireDockMarker(): void {
  const wireLayer = wireLayerElement ?? document.querySelector<SVGSVGElement>(".wire-layer");
  if (!wireLayer) return;
  let marker = wireLayer.querySelector<SVGCircleElement>("circle.wire-layer__dock-marker");
  const target = state.pendingConnection ? pendingWireWireTarget : undefined;
  if (!target) {
    marker?.remove();
    return;
  }
  if (!marker) {
    marker = document.createElementNS(SVG_NS, "circle");
    marker.setAttribute("class", "wire-layer__dock-marker");
    marker.setAttribute("r", "4.5");
  }
  marker.setAttribute("cx", String(target.point.x));
  marker.setAttribute("cy", String(target.point.y));
  wireLayer.appendChild(marker);
}

/** Nó ou segmento de fio ao alcance do cursor, com o ponto de ligação já encaixado. Nó tem
 * prioridade (é um alvo pontual, como um pino). Sobre um segmento, o ponto fica na grade do
 * rascunho ao longo do eixo do segmento -- a última perna chega reta -- e, a menos de um passo de
 * grade de um canto do fio, usa o próprio canto (mesma regra de `ConnectorLine::connectToWire` do
 * SimulIDE: nunca cria um nó colado num canto). */
function findWireDockTarget(raw: Point): { wireId: string; point: Point } | undefined {
  if (!wireDraft || subcircuitEditorMode !== "circuit") return undefined;
  const zoom = state.viewport.zoom || 1;
  const origin = wireDraft.anchors[0]!;

  const nodeReach = magneticDockRadius(zoom) * 0.7;
  let bestNode: { distance: number; nodeId: string; point: Point } | undefined;
  for (const node of state.topology.nodes) {
    const distance = Math.hypot(node.position.x - raw.x, node.position.y - raw.y);
    if (distance > nodeReach || (bestNode && distance >= bestNode.distance)) continue;
    bestNode = { distance, nodeId: node.id, point: { x: node.position.x, y: node.position.y } };
  }
  if (bestNode && !samePoint(bestNode.point, origin)) {
    const wireId = wiresByComponentId().get(bestNode.nodeId)?.[0]?.id;
    if (wireId) return { wireId, point: bestNode.point };
  }

  const reach = Math.min(16, Math.max(3, WIRE_DOCK_SCREEN_PX / zoom));
  const lattice = snapToDraftGrid(wireDraft, raw);
  let best: { distance: number; wireId: string; segmentIndex: number; point: Point } | undefined;
  for (const segment of wireSpatialIndex.queryPoint(raw, reach)) {
    const horizontal = Math.abs(segment.from.y - segment.to.y) < 0.5;
    const vertical = Math.abs(segment.from.x - segment.to.x) < 0.5;
    if (!horizontal && !vertical) continue;
    const nearest = nearestPointOnOrthogonalSegment(raw, segment.from, segment.to);
    const distance = Math.hypot(nearest.x - raw.x, nearest.y - raw.y);
    if (distance > reach || (best && distance >= best.distance)) continue;
    const point = horizontal
      ? { x: Math.max(Math.min(lattice.x, Math.max(segment.from.x, segment.to.x)), Math.min(segment.from.x, segment.to.x)), y: segment.from.y }
      : { x: segment.from.x, y: Math.max(Math.min(lattice.y, Math.max(segment.from.y, segment.to.y)), Math.min(segment.from.y, segment.to.y)) };
    best = { distance, wireId: segment.wireId, segmentIndex: segment.segmentIndex, point };
  }
  if (!best) return undefined;
  const wire = state.topology.conductors.find((entry) => entry.id === best!.wireId);
  if (!wire || wire.hidden) return undefined;
  const full = wirePolylinePoints(wire);
  const cornerIndex = wireConnectCornerIndexLikeSimulIDE(full, best.segmentIndex, best.point);
  const point = cornerIndex !== undefined ? { ...full[cornerIndex]! } : best.point;
  if (samePoint(point, origin)) return undefined;
  return { wireId: best.wireId, point };
}

/** Um movimento do mouse com um fio em desenho: acha o alvo magnético (pino > nó > fio), encaixa
 * a ponta livre e redesenha SÓ a pré-visualização. O que aparece aqui é exatamente o fio que um
 * clique criaria. */
function updatePendingWireDock(rawPoint: Point): void {
  if (!state.pendingConnection) return;
  if (!wireDraft) {
    const start = pendingConnectionPosition();
    if (!start) return;
    wireDraft = startWireDraft(start);
  }
  if (!pendingWireDockIndex) rebuildPendingWireDockIndex();
  const dock = pendingWireDockIndex
    ? findMagneticDock(rawPoint, pendingWireDockIndex, magneticDockRadius(state.viewport.zoom || 1), pendingWireSourcePort())
    : undefined;
  const wireTarget = dock ? undefined : findWireDockTarget(rawPoint);
  setPendingWireTargets(dock?.port, wireTarget);
  wireDraft = moveWireDraft(wireDraft, dock?.port.point ?? wireTarget?.point ?? snapToDraftGrid(wireDraft, rawPoint));
  refreshPendingWirePreview();
}

type WireGestureOrigin =
  | { kind: "pin"; componentId: string; pinId: string; point: Point }
  | { kind: "wire"; wireId: string; point: Point };

function newJunctionId(): string {
  return `junction-${Date.now()}-${Math.floor(Math.random() * 1_000_000)}`;
}

/** Aplica uma conexão NA HORA, na própria Webview: divide o(s) fio(s) tocado(s), cria o(s) nó(s) e
 * o fio novo numa única mutação de `state`. O Host recebe o resultado pelo `"projectChanged"` de
 * sempre (`persistState`), que já sincroniza qualquer mudança de topologia com o Core -- não existe
 * mais ida e volta antes de o fio aparecer, nem pedido que possa ser descartado em silêncio.
 * Devolve `false` (sem alterar nada) se o alvo não formar uma conexão válida. */
function applyLocalConnection(from: ConnectionEndpoint, to: ConnectionEndpoint, routePoints: Point[]): boolean {
  let connected;
  try {
    connected = connectEndpointToNode(
      { components: state.components, wires: state.topology.conductors, nodes: state.topology.nodes },
      from,
      to,
      routePoints.length > 0 ? routePoints : undefined,
      { newWireId: newWireId(), nextJunctionId: newJunctionId, nextWireId: newWireId }
    );
  } catch (error) {
    console.warn("LasecSimul: conexão recusada", error);
    return false;
  }
  const created = connected.newWires[connected.newWires.length - 1];
  if (!created) return false;
  if (endpointId(created.from) === endpointId(created.to) && endpointPinId(created.from) === endpointPinId(created.to)) return false;
  const replaced = new Set(connected.replacedWireIds);
  const topology = {
    ...state.topology,
    nodes: [...state.topology.nodes, ...connected.newNodes],
    conductors: [...state.topology.conductors.filter((wire) => !replaced.has(wire.id)), ...connected.newWires],
  };
  try {
    assertTopologyInvariants(topology, new Set(state.components.map((component) => component.id)));
  } catch (error) {
    console.warn("LasecSimul: topologia resultante inválida, conexão descartada", error);
    return false;
  }
  state = { ...state, topology };
  return true;
}

/** Fecha o rascunho em `target`. A rota gravada é a da pré-visualização com a ponta no alvo. */
function commitWireDraft(target: WireGestureOrigin): void {
  const pending = state.pendingConnection;
  const start = pendingConnectionPosition();
  if (!pending || !start) {
    clearPendingWire();
    return;
  }
  const full = finishWireDraft(wireDraft ?? startWireDraft(start), target.point);
  const from: ConnectionEndpoint = pending.kind === "wire"
    ? { kind: "wire", wireId: pending.wireId, point: pending.point }
    : { kind: "pin", componentId: pending.componentId, pinId: pending.pinId };
  const to: ConnectionEndpoint = target.kind === "pin"
    ? { kind: "pin", componentId: target.componentId, pinId: target.pinId }
    : { kind: "wire", wireId: target.wireId, point: target.point };
  // Alvo inválido (ex.: a própria origem): o rascunho continua vivo, o usuário só escolhe outro ponto.
  if (!applyLocalConnection(from, to, full.slice(1, -1))) return;
  clearSelection();
  clearPendingWire();
  persistState();
  render();
}

/** Ponto único de decisão pra clicar num alvo de conexão JÁ EXISTENTE (pino, meio-de-segmento,
 * canto, ou junção): sem rascunho, começa um daqui; com rascunho, termina aqui. Clicar de novo no
 * pino de origem cancela. */
function handleWireGestureClick(target: WireGestureOrigin): void {
  if (placingTypeId) return;
  if (suppressNextWireInteractionClick) {
    suppressNextWireInteractionClick = false;
    return;
  }

  const pending = state.pendingConnection;
  if (!pending) {
    beginWireDraft(target.kind === "pin"
      ? { kind: "pin", componentId: target.componentId, pinId: target.pinId }
      : { kind: "wire", wireId: target.wireId, point: target.point });
    return;
  }

  if (target.kind === "pin" && pending.kind !== "wire" && pending.componentId === target.componentId && pending.pinId === target.pinId) {
    clearPendingWire();
    return;
  }
  // Sobre um fio/nó, o ponto de ligação é o que a pré-visualização já está mostrando.
  commitWireDraft(target.kind === "wire" && pendingWireWireTarget ? { kind: "wire", ...pendingWireWireTarget } : target);
}

/** Com um fio em desenho, um clique sobre uma alça de fio/canto/nó é resolvido como qualquer
 * outro clique no canvas: vale o alvo que a pré-visualização está mostrando (marca verde), nunca
 * um ponto recalculado por outro caminho. `true` se o clique foi consumido aqui. */
function routePendingWireClick(event: MouseEvent, handle: Element): boolean {
  if (!state.pendingConnection || placingTypeId) return false;
  const canvasEl = handle.closest<HTMLElement>(".canvas");
  if (!canvasEl) return false;
  handlePendingWireCanvasClick(eventToCanvasPoint(event, canvasEl));
  return true;
}

/** Clique com um fio em desenho num lugar que não é uma alça: termina no alvo magnético se houver
 * um; senão fixa o canto atual e o fio continua seguindo o cursor a partir dele. */
function handlePendingWireCanvasClick(rawPoint: Point): void {
  if (suppressNextWireInteractionClick) {
    suppressNextWireInteractionClick = false;
    return;
  }
  updatePendingWireDock(rawPoint);
  if (pendingWireDockTarget) {
    const dock = pendingWireDockTarget;
    commitWireDraft({ kind: "pin", componentId: dock.ownerId, pinId: dock.portId, point: dock.point });
    return;
  }
  if (pendingWireWireTarget) {
    commitWireDraft({ kind: "wire", ...pendingWireWireTarget });
    return;
  }
  if (!wireDraft) return;
  wireDraft = fixWireDraftCorner(wireDraft);
  refreshPendingWirePreview();
}

/** Desfaz o último canto fixado do rascunho; `false` se não havia nenhum (só a origem). */
function undoPendingWireCorner(): boolean {
  const previous = wireDraft ? undoWireDraftCorner(wireDraft) : undefined;
  if (!previous) return false;
  wireDraft = previous;
  refreshPendingWirePreview();
  return true;
}

/** Apertar num pino e arrastar: o fio nasce no primeiro movimento e segue o cursor. Soltar sobre
 * um pino, nó ou fio conecta ali; soltar no vazio fixa o canto e o fio CONTINUA em desenho (como no
 * SimulIDE) -- nunca é descartado só porque o botão foi solto fora de um alvo. */
function startPinConnectionDrag(event: PointerEvent, component: WebviewComponentModel, pinId: string): void {
  if (event.button !== 0 || placingTypeId || state.pendingConnection) return;
  event.stopPropagation();
  const startClientX = event.clientX;
  const startClientY = event.clientY;
  let dragging = false;

  const onMove = (moveEvent: PointerEvent): void => {
    if (!dragging && Math.hypot(moveEvent.clientX - startClientX, moveEvent.clientY - startClientY) < 4) return;
    const canvas = canvasElement ?? document.querySelector<HTMLDivElement>(".canvas");
    if (!canvas) return;
    if (!dragging) {
      dragging = true;
      beginWireDraft({ kind: "pin", componentId: component.id, pinId });
    }
    updatePendingWireDock(eventToCanvasPoint(moveEvent, canvas));
  };

  const detach = (): void => {
    window.removeEventListener("pointermove", onMove);
    window.removeEventListener("pointerup", finish);
    window.removeEventListener("pointercancel", cancel);
  };
  const finish = (): void => {
    detach();
    if (!dragging) return;
    // O `click` que o navegador dispara depois deste solte pertence ao arrasto, não é um novo comando.
    suppressNextWireInteractionClick = true;
    if (pendingWireDockTarget) {
      const dock = pendingWireDockTarget;
      commitWireDraft({ kind: "pin", componentId: dock.ownerId, pinId: dock.portId, point: dock.point });
    } else if (pendingWireWireTarget) {
      commitWireDraft({ kind: "wire", ...pendingWireWireTarget });
    } else if (wireDraft) {
      wireDraft = fixWireDraftCorner(wireDraft);
      refreshPendingWirePreview();
    }
  };
  const cancel = (): void => {
    detach();
    if (!dragging) return;
    suppressNextWireInteractionClick = true;
    clearPendingWire();
  };
  window.addEventListener("pointermove", onMove);
  window.addEventListener("pointerup", finish, { once: true });
  window.addEventListener("pointercancel", cancel, { once: true });
}

function openSelectedProperties(): void {
  propertyDockVisible = true;
  renderPropertyDock();
}

function openPropertyDialog(component: WebviewComponentModel): void {
  // Compatibility entry point: component properties are edited in the persistent right inspector.
  selectOnlyComponent(component.id);
}

function renderBatchDialogContents(components: WebviewComponentModel[]): void {
  propertyDialog.innerHTML = "";
  propertyDialog.append(renderBatchPropertySheet(components));
  if (!propertyDialog.open) propertyDialog.showModal();
}

/** Edição em lote (rule 1-11): 2+ componentes selecionados, mesmo tipo ou não. Só guarda o
 * conjunto de ids -- `refreshOpenPropertyDialog` sempre relê os componentes VIVOS de `state.components`
 * por id, nunca guarda os objetos (mesmo cuidado do caso `"project"` de sempre). Reseta o erro de
 * validação da tentativa anterior (só faz sentido dentro da MESMA sessão de diálogo aberto) -- ver
 * `applyBatchChange`, que re-renderiza SEM passar por aqui quando quer preservar o erro. */
function openBatchPropertyDialog(components: WebviewComponentModel[]): void {
  if (components.length === 1) return selectOnlyComponent(components[0]!.id);
  state.selectedComponentIds = components.map((component) => component.id);
  state.selectedWireIds = [];
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "selectionChanged", componentId: null, selectedComponentIds: [] });
  render();
}

function snapshotToDialogComponent(snapshot: InternalComponentSnapshot): WebviewComponentModel {
  return {
    id: snapshot.id,
    typeId: snapshot.typeId,
    label: snapshot.label,
    x: 0,
    y: 0,
    rotation: 0,
    pins: [],
    properties: { ...snapshot.properties },
  };
}

function openExposedInternalPropertyDialog(outerComponentId: string, sourceId: string, snapshot: InternalComponentSnapshot): void {
  const model = snapshotToDialogComponent(snapshot);
  // Propriedade exportada é da INSTÂNCIA (ver `childPropertyOverrides.ts`): o valor mostrado é o do
  // modelo com o da instância por cima, e a edição vai para a instância, nunca para o `.lssubcircuit`.
  // O MCU interno de uma placa segue pelo caminho próprio (firmware/QEMU resolvidos pela extensão).
  const outer = state.components.find((entry) => entry.id === outerComponentId);
  const perInstance = outer !== undefined && !isMcuHostTypeId(snapshot.typeId);
  if (perInstance) model.properties = effectiveChildProperties(snapshot.properties, outer.properties, snapshot.id);
  activePropertyTarget = { kind: "exposed-internal", outerComponentId, sourceId, snapshot, model };
  propertyDialog.innerHTML = "";
  propertyDialog.append(
    renderPropertySheet(model, {
      titleText: `Propriedades de ${snapshot.label}`,
      allowTitleEdit: false,
      showVisibilityToggle: false,
      onPropertyChange: (key, value) => {
        model.properties[key] = value;
        if (perInstance) {
          const name = childPropertyKey(snapshot.id, key);
          outer.properties[name] = value;
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: outerComponentId, name, value });
          return;
        }
        snapshot.properties[key] = value;
        send({
          version: WEBVIEW_MESSAGE_VERSION,
          type: "requestUpdateExposedComponentProperty",
          outerComponentId,
          sourceId,
          innerComponentId: snapshot.id,
          name: key,
          value,
        });
      },
    }),
  );
  if (!propertyDialog.open) propertyDialog.showModal();
}

/** Diálogo de propriedades (cor/tamanho) do rótulo id/value de um componente EXPOSTO (Modo Placa) --
 * MESMO princípio de `openExposedInternalPropertyDialog` (persiste no `.lssubcircuit` via
 * `requestUpdateExposedComponentProperty`, nunca `requestUpdateProperty`/Core), só que pro RÓTULO em
 * vez das propriedades do componente inteiro. Aberto pelo menu de contexto do rótulo desenhado em
 * `renderBoardOverlaysFor` (fix "não consigo mover os labels expostos", 2026-07-18). */
function openExposedLabelPropertyDialog(outerComponentId: string, sourceId: string, snapshot: InternalComponentSnapshot, labelKind: ExternalLabelKind): void {
  const model = snapshotToDialogComponent(snapshot);
  activePropertyTarget = { kind: "exposed-label", outerComponentId, sourceId, innerComponentId: snapshot.id, labelKind };
  propertyDialog.innerHTML = "";
  propertyDialog.append(
    renderExternalLabelPropertySheet(model, labelKind, {
      titleText: `${t("properties")}: ${snapshot.label}`,
      onPropertyChange: (key, value) => {
        snapshot.properties[key] = value;
        model.properties[key] = value;
        send({
          version: WEBVIEW_MESSAGE_VERSION,
          type: "requestUpdateExposedComponentProperty",
          outerComponentId,
          sourceId,
          innerComponentId: snapshot.id,
          name: key,
          value,
        });
      },
    }),
  );
  if (!propertyDialog.open) propertyDialog.showModal();
}

/** Só `true` quando o typeId tem ALGUM campo `editor:"display"`/`showOnSymbol` no `propertySchema`
 * (leitura ao vivo dentro do próprio diálogo, ver `formatLiveReadout`/`isLiveReadout` em
 * `renderPropertyField`) -- a maioria dos typeIds (ex: LasecPlot) não tem NENHUM. */
function propertyDialogHasLiveReadoutField(componentTypeId: string): boolean {
  const schema = catalogEntryFor(componentTypeId)?.propertySchema;
  return Boolean(schema?.some((entry) => propertyFieldKindFromEditor(entry.editor) === "readonly" && entry.showOnSymbol));
}

/** Bug real corrigido 2026-07-18 ("Abrir do LasecPlot nunca reage a clique NENHUM enquanto a
 * simulação roda"): `componentReadout` chega a cada ~50 ms com o padrão de 20 Hz durante a simulação e chamava
 * `refreshOpenPropertyDialog` incondicionalmente pra QUALQUER diálogo aberto -- que reconstrói
 * `propertyDialog.innerHTML` inteiro (`openPropertyDialog` -> `renderPropertySheet`), destruindo e
 * recriando TODOS os elementos, inclusive o alvo de um clique em andamento. Se o `mousedown` e o
 * `mouseup` do usuário caíssem em reconstruções diferentes (bem provável numa janela de ~50 ms com o padrão de 20 Hz
 * repetida sem parar), o evento `click` nunca chegava a disparar em NENHUM botão do diálogo --
 * indistinguível de "o botão não funciona". LasecPlot não tem nenhum campo `showOnSymbol`+"display"
 * (não mostra leitura ao vivo nenhuma no painel de Propriedades), então essa reconstrução nunca
 * teve propósito ali, só risco -- mesmo raciocínio provavelmente vale pra maioria dos outros
 * typeIds. Só os poucos com leitura ao vivo de verdade (voltímetro/amperímetro/etc, mostrador
 * "editor:display" no schema) precisam do refresh; os demais mantêm o diálogo intocado até o
 * usuário fazer alguma ação de verdade nele. */
function activePropertyDialogNeedsReadoutRefresh(): boolean {
  const target = activePropertyTarget;
  if (!target) return false;
  if (target.kind === "project") {
    const component = activeSceneComponents().find((entry) => entry.id === target.componentId);
    return component ? propertyDialogHasLiveReadoutField(component.typeId) : false;
  }
  if (target.kind === "project-batch") {
    return target.componentIds.some((id) => {
      const component = activeSceneComponents().find((entry) => entry.id === id);
      return component ? propertyDialogHasLiveReadoutField(component.typeId) : false;
    });
  }
  return false;
}

function refreshOpenPropertyDialog(): void {
  if (!propertyDialog.open || !activePropertyTarget) return;
  const target = activePropertyTarget;
  if (target.kind === "project") {
    const component = activeSceneComponents().find((entry) => entry.id === target.componentId);
    if (!component) {
      propertyDialog.close();
      return;
    }
    openPropertyDialog(component);
    return;
  }
  if (target.kind === "project-batch") {
    // Relê os componentes VIVOS por id -- um deles pode ter sido apagado por fora do diálogo (ex:
    // Delete enquanto o diálogo estava aberto); menos de 2 restantes não é mais "lote", fecha.
    const components = target.componentIds
      .map((id) => activeSceneComponents().find((entry) => entry.id === id))
      .filter((component): component is WebviewComponentModel => component !== undefined);
    if (components.length < 2) {
      propertyDialog.close();
      return;
    }
    openBatchPropertyDialog(components);
    return;
  }
  if (target.kind === "text-label") {
    const component = activeSceneComponents().find((entry) => entry.id === target.componentId);
    if (!component || !externalLabelText(component, target.labelKind)) {
      propertyDialog.close();
      return;
    }
    openExternalLabelPropertyDialog(component, target.labelKind);
    return;
  }
  if (target.kind === "text-label-batch") {
    const scene = activeSceneComponents();
    const labels = target.labels
      .map((entry) => {
        const component = scene.find((candidate) => candidate.id === entry.componentId);
        return component && externalLabelText(component, entry.labelKind) ? { component, kind: entry.labelKind } : undefined;
      })
      .filter((entry): entry is LabelRef => entry !== undefined);
    if (labels.length < 2) {
      propertyDialog.close();
      return;
    }
    openTextLabelBatchPropertyDialog(labels);
    return;
  }
  if (target.kind === "exposed-label") {
    const items = boardOverlayDataByComponentId.get(target.outerComponentId);
    const snapshot = items?.find((entry) => entry.id === target.innerComponentId);
    if (!snapshot) {
      propertyDialog.close();
      return;
    }
    openExposedLabelPropertyDialog(target.outerComponentId, target.sourceId, snapshot, target.labelKind);
    return;
  }
  openExposedInternalPropertyDialog(
    target.outerComponentId,
    target.sourceId,
    target.snapshot,
  );
}

type ContextMenuIconKind = "copy" | "cut" | "remove" | "properties" | "rotateCw" | "rotateCcw" | "rotate180" | "flipHorizontal" | "flipVertical"
  | "bringToFront" | "bringForward" | "sendBackward" | "sendToBack";

type ContextMenuItem =
  | { kind: "separator" }
  | { label: string; onClick: () => void; disabled?: boolean; icon?: ContextMenuIconKind; shortcut?: string; checked?: boolean }
  /** Submenu (ex: um item por componente exposto da instância, cada um com suas próprias ações --
   * ver `buildExposedComponentMenuItems`) -- aberto ao passar o mouse, mesmo princípio de qualquer
   * menu nativo de SO. `icon`/`disabled` reaproveitados do item de ação pra não duplicar campos. */
  | { label: string; items: ContextMenuItem[]; icon?: ContextMenuIconKind; disabled?: boolean };

function renderContextMenuIcon(kind?: ContextMenuIconKind): HTMLSpanElement {
  const wrapper = document.createElement("span");
  wrapper.className = "context-menu__icon";
  if (!kind) return wrapper;

  const svg = document.createElementNS(SVG_NS, "svg");
  svg.setAttribute("viewBox", "0 0 24 24");
  svg.setAttribute("aria-hidden", "true");

  switch (kind) {
    case "copy":
      svg.innerHTML = '<rect x="8" y="7" width="10" height="13" rx="1.5"></rect><path d="M6 17H5.5A1.5 1.5 0 0 1 4 15.5v-10A1.5 1.5 0 0 1 5.5 4h8A1.5 1.5 0 0 1 15 5.5V6"></path>';
      break;
    case "cut":
      svg.innerHTML = '<circle cx="6.5" cy="6.5" r="2"></circle><circle cx="6.5" cy="17.5" r="2"></circle><path d="M8.2 7.7 19 18"></path><path d="M8.2 16.3 19 6"></path>';
      break;
    case "remove":
      svg.innerHTML = '<path d="M7 7l10 10"></path><path d="M17 7 7 17"></path>';
      break;
    case "properties":
      svg.innerHTML = '<circle cx="12" cy="12" r="3"></circle><path d="M12 3v3"></path><path d="M12 18v3"></path><path d="M3 12h3"></path><path d="M18 12h3"></path><path d="m5.6 5.6 2.1 2.1"></path><path d="m16.3 16.3 2.1 2.1"></path><path d="m18.4 5.6-2.1 2.1"></path><path d="m7.7 16.3-2.1 2.1"></path>';
      break;
    case "rotateCw":
      svg.innerHTML = '<path d="M17 7h4V3"></path><path d="M20 7a8 8 0 1 0 1 5"></path>';
      break;
    case "rotateCcw":
      svg.innerHTML = '<path d="M7 7H3V3"></path><path d="M4 7a8 8 0 1 1-1 5"></path>';
      break;
    case "rotate180":
      svg.innerHTML = '<path d="M17 8a5 5 0 0 0-10 0v7"></path><path d="m4 12 3 3 3-3"></path><path d="M14 17h6"></path>';
      break;
    case "flipHorizontal":
      svg.innerHTML = '<path d="M12 4v16"></path><path d="M4 12h16"></path><path d="m8 8-4 4 4 4"></path><path d="m16 8 4 4-4 4"></path>';
      break;
    case "flipVertical":
      svg.innerHTML = '<path d="M4 12h16"></path><path d="M12 4v16"></path><path d="m8 8 4-4 4 4"></path><path d="m8 16 4 4 4-4"></path>';
      break;
    case "bringToFront":
      svg.innerHTML = '<rect x="3" y="3" width="11" height="11" rx="1.5" stroke-dasharray="2.5 2"></rect><rect x="10" y="10" width="11" height="11" rx="1.5" fill="currentColor" fill-opacity="0.25"></rect><path d="M16 8V3"></path><path d="m13.5 5.5 2.5-2.5 2.5 2.5"></path>';
      break;
    case "bringForward":
      svg.innerHTML = '<rect x="3" y="3" width="11" height="11" rx="1.5" stroke-dasharray="2.5 2"></rect><rect x="10" y="10" width="11" height="11" rx="1.5" fill="currentColor" fill-opacity="0.25"></rect><path d="M17 8V4"></path><path d="m15.2 5.8 1.8-1.8 1.8 1.8"></path>';
      break;
    case "sendBackward":
      svg.innerHTML = '<rect x="10" y="10" width="11" height="11" rx="1.5" stroke-dasharray="2.5 2"></rect><rect x="3" y="3" width="11" height="11" rx="1.5" fill="currentColor" fill-opacity="0.25"></rect><path d="M17 16v4"></path><path d="m15.2 18.2 1.8 1.8 1.8-1.8"></path>';
      break;
    case "sendToBack":
      svg.innerHTML = '<rect x="10" y="10" width="11" height="11" rx="1.5" stroke-dasharray="2.5 2"></rect><rect x="3" y="3" width="11" height="11" rx="1.5" fill="currentColor" fill-opacity="0.25"></rect><path d="M16 16v5"></path><path d="m13.5 18.5 2.5 2.5 2.5-2.5"></path>';
      break;
  }

  wrapper.appendChild(svg);
  return wrapper;
}

function isSubmenuItem(item: ContextMenuItem): item is Extract<ContextMenuItem, { items: ContextMenuItem[] }> {
  return "items" in item;
}

/** Preenche `container` (menu de topo OU um popup de submenu) com `items` -- recursivo: um item
 * `items` (sem `onClick`) vira um submenu aberto ao passar o mouse, com seu PRÓPRIO popup
 * `context-menu--submenu` anexado a `document.body` (não dentro do pai, pra não ficar limitado pela
 * largura/altura dele) e posicionado no lado do botão que tiver espaço no viewport. */
function renderContextMenuItems(container: HTMLElement, items: ContextMenuItem[]): void {
  container.innerHTML = "";
  for (const item of items) {
    if ("kind" in item && item.kind === "separator") {
      const separator = document.createElement("div");
      separator.className = "context-menu__separator";
      container.appendChild(separator);
      continue;
    }
    if (isSubmenuItem(item)) {
      const button = document.createElement("button");
      button.type = "button";
      button.className = "context-menu__item";
      button.disabled = item.disabled ?? false;
      button.appendChild(renderContextMenuIcon(item.icon));
      const label = document.createElement("span");
      label.className = "context-menu__label";
      label.textContent = item.label;
      const arrow = document.createElement("span");
      arrow.className = "context-menu__submenu-arrow";
      arrow.textContent = "▶";
      button.append(label, arrow);

      const submenu = document.createElement("div");
      submenu.className = "context-menu context-menu--submenu";
      submenu.hidden = true;
      document.body.appendChild(submenu);
      openSubmenuPopups.push(submenu);
      submenuParentMenus.set(submenu, container);
      renderContextMenuItems(submenu, item.items);

      const openSubmenu = (): void => {
        forEachSubmenuInPath(submenu, clearSubmenuCloseTimer);
        for (const other of openSubmenuPopups) {
          if (other !== submenu && !isSubmenuAncestor(other, submenu)) hideSubmenuBranch(other);
        }
        placeSubmenu(submenu, button, arrow);
      };
      const scheduleClose = (): void => {
        clearSubmenuCloseTimer(submenu);
        submenuCloseTimers.set(submenu, setTimeout(() => hideSubmenuBranch(submenu), 250));
      };
      const scheduleClosePath = (): void => {
        forEachSubmenuInPath(submenu, (entry) => {
          clearSubmenuCloseTimer(entry);
          submenuCloseTimers.set(entry, setTimeout(() => hideSubmenuBranch(entry), 250));
        });
      };
      button.addEventListener("mouseenter", openSubmenu);
      button.addEventListener("mouseleave", scheduleClose);
      submenu.addEventListener("mouseenter", () => forEachSubmenuInPath(submenu, clearSubmenuCloseTimer));
      submenu.addEventListener("mouseleave", scheduleClosePath);
      container.addEventListener("scroll", () => hideSubmenuBranch(submenu), { passive: true });
      container.appendChild(button);
      continue;
    }
    const action = item as Extract<ContextMenuItem, { label: string; onClick: () => void }>;
    const button = document.createElement("button");
    button.type = "button";
    button.className = `context-menu__item${action.checked !== undefined ? " context-menu__item--checkable" : ""}${action.checked ? " context-menu__item--checked" : ""}`;
    button.disabled = action.disabled ?? false;
    const icon = action.checked !== undefined
      ? (() => { const check = document.createElement("span"); check.className = "context-menu__check"; check.textContent = action.checked ? "✓" : ""; return check; })()
      : renderContextMenuIcon(action.icon);
    const label = document.createElement("span");
    label.className = "context-menu__label";
    label.textContent = action.label;
    const shortcut = document.createElement("span");
    shortcut.className = "context-menu__shortcut";
    shortcut.textContent = action.shortcut ?? "";
    button.append(icon, label, shortcut);
    button.addEventListener("click", () => {
      hideContextMenu();
      action.onClick();
    });
    container.appendChild(button);
  }
}

/** NUNCA chamar `event.stopPropagation()` aqui -- o host da Webview do VS Code também escuta
 * `contextmenu` em `window`/`document` (fora do nosso controle) pra decidir se abre o menu NATIVO
 * (Cortar/Copiar/Colar) checando `event.defaultPrevented`; se a propagação for cortada antes de
 * chegar lá, o host nunca vê que o evento já foi tratado e abre o menu nativo por cima do nosso
 * (chega um instante depois, por ser round-trip nativo/IPC -- exatamente o "menu certo aparece e
 * some" relatado). `preventDefault()` sozinho já basta pra suprimir o menu nativo do navegador E
 * sinalizar pro host que o evento foi tratado; quem precisa evitar abrir um SEGUNDO menu nosso por
 * cima (ex: `canvas` no fundo vazio) deve checar `event.defaultPrevented`, nunca depender de
 * propagação cortada. */
function showContextMenu(event: MouseEvent, items: ContextMenuItem[]): void {
  event.preventDefault();
  if (items.length === 0 || items.every((item) => "kind" in item && item.kind === "separator")) {
    hideContextMenu();
    return;
  }
  renderContextMenuItems(contextMenu, items);

  const viewport = viewportDimensions();
  const size = measureContextMenu(contextMenu);
  const position = positionRootContextMenu({ x: event.clientX, y: event.clientY }, size, viewport);
  contextMenu.style.left = `${position.left}px`;
  contextMenu.style.top = `${position.top}px`;
}

function renderToolbarButton(kind: ToolbarIconKind, title: string, onClick: () => void, disabled = false, label?: string): HTMLButtonElement {
  const button = document.createElement("button");
  button.type = "button";
  button.className = `appbar__button appbar__button--${kind}`;
  button.title = title;
  button.setAttribute("aria-label", title);
  button.disabled = disabled;
  button.appendChild(renderIcon(kind));
  if (label) {
    const labelElement = document.createElement("span");
    labelElement.className = "appbar__button-label";
    labelElement.textContent = label;
    button.appendChild(labelElement);
  }
  button.addEventListener("click", onClick);
  return button;
}

function renderAppBar(): HTMLElement {
  if (visualRole) return renderVisualAppBar();
  const bar = document.createElement("div");
  bar.className = "appbar";

  // Abrir/Salvar Projeto usam o formato `.lsproj`, incompatível com o circuito INTERNO de um
  // `.lssubcircuit` em edição (ver `subcircuitEditingContext`/`extension.ts::
  // warnIfEditingSubcircuit`) -- desabilitados aqui só reforça visualmente o que o host já recusa.
  const editingSubcircuit = Boolean(state.subcircuitEditingContext);

  const fileGroup = document.createElement("div");
  fileGroup.className = "appbar__group";
  fileGroup.append(
    renderToolbarButton("open", t("openProject"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenProject" }), editingSubcircuit),
    renderToolbarButton("save", t("saveProject"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestSaveProject" }), editingSubcircuit),
    renderToolbarButton("saveProjectAs", t("saveProjectAs"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestSaveProjectAs" }), editingSubcircuit),
  );

  const subcircuitGroup = document.createElement("div");
  subcircuitGroup.className = "appbar__group appbar__group--subcircuit";
  if (state.subcircuitEditingContext) {
    const label = document.createElement("span");
    label.className = "appbar__subcircuit-label";
    // "Editando:" fixo (pedido real) -- não mais o NOME do subcircuito aqui, o combobox ao lado já
    // deixa claro qual sessão/modo está ativo; nome completo continua disponível como `title` do
    // grupo pra quem quiser conferir sem abrir o combobox.
    // Caminho hierárquico ("Projeto › Planta › Sensor"); voltar sobe UM nível.
    const navigationPath = state.subcircuitEditingContext.path ?? [state.subcircuitEditingContext.name];
    label.textContent = `${t("editingSubcircuit")} ${navigationPath.join(" › ")}`;
    subcircuitGroup.title = `${navigationPath.join(" › ")}${state.subcircuitEditingContext.internal === false ? (currentLocale() === "pt-BR" ? " (sistema externo)" : " (external system)") : ""}`;
    subcircuitGroup.hidden = hmiPresentationMode;

    // ComboBox Subcircuito/Símbolo/Ícone -- substitui o texto estático "Editando subcircuito:"
    // (pedido original). Troca SÓ a cena que o motor genérico enxerga (`setSubcircuitEditorMode`);
    // nunca salva, nunca recarrega o documento, nunca fecha/reabre este painel.
    const modeSelect = document.createElement("select");
    modeSelect.className = "appbar__subcircuit-mode-select";
    const modeOptions: Array<{ value: SubcircuitEditorMode; label: string }> = [
      { value: "circuit", label: t("subcircuitEditorModeCircuit") },
      { value: "symbol", label: t("subcircuitEditorModeSymbol") },
      { value: "icon", label: t("subcircuitEditorModeIcon") },
      // Subsistema INTERNO: o painel de operação é o Faceplate (motor das Telas HMI, docs/62 §8) --
      // botão "Faceplate" abaixo; as páginas HMI antigas da definição viram o Faceplate na 1ª abertura.
      ...(state.hmiApplication?.pages.length && state.subcircuitEditingContext.internal !== true ? [{ value: "hmi" as const, label: "HMI" }] : []),
    ];
    for (const modeOption of modeOptions) {
      const option = document.createElement("option");
      option.value = modeOption.value;
      option.textContent = modeOption.label;
      modeSelect.appendChild(option);
    }
    modeSelect.value = subcircuitEditorMode;
    modeSelect.addEventListener("change", () => {
      setSubcircuitEditorMode(modeSelect.value as SubcircuitEditorMode);
    });

    subcircuitGroup.append(label, modeSelect);
    if (state.subcircuitEditingContext.internal === true) {
      const typeId = state.subcircuitEditingContext.typeId;
      subcircuitGroup.appendChild(renderToolbarButton("properties",
        currentLocale() === "pt-BR" ? "Faceplate: painel de operação do subsistema (abre no contexto de uma instância do projeto)" : "Faceplate: the subsystem's operation panel (opens for a project instance)",
        () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenDefinitionFaceplate", typeId }), false, "Faceplate"));
    }

    // Todo botão depois do combobox é SÓ ÍCONE (pedido real: "todos os botões seguintes devem
    // exibir apenas ícones... ao passar o mouse, mostre o nome/descrição num tooltip") -- puramente
    // visual, mesmo `onClick`/condição de cada um de antes, só trocando `appbar__text-button` por
    // `renderToolbarButton` (mesmo padrão de "Voltar" logo abaixo, que já era ícone-só).
    //
    // "Criar Pino" -- ação dedicada, só em Modo Símbolo (pedido original: nenhum typeId de pino na
    // paleta geral).
    if (subcircuitEditorMode === "symbol") {
      const encapsulationSelect = document.createElement("select");
      encapsulationSelect.className = "appbar__subcircuit-mode-select";
      for (const optionModel of [
        { value: "generic", label: t("genericEncapsulation") },
        { value: "custom", label: t("customEncapsulation") },
      ] as const) {
        const option = document.createElement("option");
        option.value = optionModel.value;
        option.textContent = optionModel.label;
        encapsulationSelect.appendChild(option);
      }
      encapsulationSelect.value = state.symbolMode ?? "custom";
      encapsulationSelect.title = encapsulationSelect.value === "generic" ? t("genericEncapsulation") : t("customEncapsulation");
      encapsulationSelect.addEventListener("change", () => setSubcircuitSymbolMode(encapsulationSelect.value as "generic" | "custom"));
      subcircuitGroup.appendChild(encapsulationSelect);

      subcircuitGroup.appendChild(renderToolbarButton("createPin", t("createPin"), () => createSymbolPinCommand()));

      // "Selecionar Componentes Expostos" -- pedido explícito do usuário: precisa existir DENTRO do
      // Modo Símbolo (não só o toggle por-componente no menu de contexto do Modo Subcircuito), pra
      // escolher/revisar de uma vez quais componentes internos aparecem como projeção aqui.
      subcircuitGroup.appendChild(renderToolbarButton("selectExposedComponents", t("selectExposedComponents"), () => openExposedComponentsDialog()));
    }

    // "Selecionar Propriedades Exportadas" -- pedido real: "o selecionar propriedades exportadas é
    // no subcircuito e não no símbolo" -- ao contrário de "Componentes Expostos" (conceito do
    // Símbolo/apresentação), "propriedades exportadas" é sobre o CIRCUITO INTERNO (mesmo escopo do
    // toggle de contexto `exportPropertyMenuItems`, só em Modo Subcircuito).
    if (subcircuitEditorMode === "circuit") {
      subcircuitGroup.appendChild(renderToolbarButton("selectExportedProperties", t("selectExportedProperties"), () => openExportedPropertiesDialog()));
    }

    subcircuitGroup.appendChild(
      renderToolbarButton("back", t("backToMainCircuit"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestCloseSubcircuitEditor" })),
    );
  }

  const simGroup = document.createElement("div");
  simGroup.className = "appbar__group";
  const simulationControls = simulationControlModel(simulationStatus);
  simGroup.append(
    renderToolbarButton(
      simulationControls.primaryIcon,
      t(simulationControls.primaryLabelKey),
      () => send({
        version: WEBVIEW_MESSAGE_VERSION,
        type: simulationControls.primaryAction === "run" ? "requestRunSimulation" : "requestPauseSimulation",
      }),
    ),
    renderToolbarButton(
      "stop",
      t("stopSimulation"),
      () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestStopSimulation" }),
      simulationControls.stopDisabled,
    ),
  );

  const editGroup = document.createElement("div");
  editGroup.className = "appbar__group";
  const hmiNavigationButtons: HTMLButtonElement[] = [];
  const hmiModeButtons: HTMLButtonElement[] = [];
  const createPageButton = renderToolbarButton("createHmiPage", t("createHmiPage"), () => createHmiPageFromSelection());
  // No projeto, a HMI nasce do botão "Tela HMI" (Controle › Ferramentas) e abre no Painel Visual;
  // esta criação só continua valendo dentro de um subsistema aberto (páginas do próprio subsistema).
  createPageButton.hidden = hmiPresentationMode || !state.subcircuitEditingContext || state.subcircuitEditingContext.internal === true;
  editGroup.appendChild(createPageButton);
  if (state.hmiApplication?.pages.length) {
    const activeHmiPageId = hmiPageForEditing()?.id ?? state.hmiApplication.startPageId;
    const pageSelect = document.createElement("select");
    pageSelect.className = "appbar__subcircuit-mode-select";
    pageSelect.title = currentLocale() === "pt-BR" ? "Página HMI editada no canvas" : "HMI page edited on canvas";
    for (const page of state.hmiApplication.pages) {
      const option = document.createElement("option"); option.value = page.id; option.textContent = page.name; option.selected = page.id === activeHmiPageId; pageSelect.appendChild(option);
    }
    pageSelect.value = activeHmiPageId;
    pageSelect.hidden = subcircuitEditorMode !== "hmi" || hmiPresentationMode;
    pageSelect.addEventListener("change", () => {
      if (subcircuitEditorMode === "hmi") commitHmiSceneToPage();
      selectedHmiPageId = pageSelect.value; hmiSceneCache = undefined; clearSelection(); render(); zoomToFitAllDeferred();
      sendVisualSession();
    });
    editGroup.appendChild(pageSelect);
    if (subcircuitEditorMode === "hmi") {
      editGroup.append(
        renderToolbarButton("save", currentLocale() === "pt-BR" ? "Definir página inicial" : "Set start page", () => setHmiStartPage()),
        renderToolbarButton("properties", currentLocale() === "pt-BR" ? "Renomear página" : "Rename page", () => renameHmiPage()),
        renderToolbarButton("createHmiPage", currentLocale() === "pt-BR" ? "Adicionar atalho de navegação" : "Add navigation shortcut", () => addHmiPageNavigation()),
        renderToolbarButton("delete", currentLocale() === "pt-BR" ? "Excluir página" : "Delete page", () => deleteHmiPage(), state.hmiApplication.pages.length <= 1),
      );
      editGroup.appendChild(renderToolbarButton("properties", currentLocale() === "pt-BR" ? "Definir dimensões da página" : "Set page dimensions", () => setHmiPageDimensions()));
      editGroup.appendChild(renderToolbarButton("properties", currentLocale() === "pt-BR" ? "Configurar indicação STALE" : "Configure STALE indication", () => setHmiStaleTimeout()));
      if (!hmiPresentationMode) {
        editGroup.appendChild(renderToolbarButton("properties", currentLocale() === "pt-BR" ? "Verificar HMI" : "Verify HMI", () => verifyHmiDesign()));
      }
      const currentPage = state.hmiApplication.pages.find((page) => page.id === activeHmiPageId);
      for (const item of currentPage?.navigation ?? []) {
        if (!state.hmiApplication.pages.some((page) => page.id === item.targetPageId)) continue;
        const navigateButton = renderToolbarButton("forward", item.label, () => navigateHmiPage(item.targetPageId));
        hmiNavigationButtons.push(navigateButton);
        editGroup.appendChild(navigateButton);
        const removeButton = renderToolbarButton("delete", currentLocale() === "pt-BR" ? `Remover atalho: ${item.label}` : `Remove shortcut: ${item.label}`, () => removeHmiPageNavigation(item.id));
        removeButton.dataset.hmiNavigationEdit = "true";
        editGroup.appendChild(removeButton);
      }
      const modeButton = hmiPresentationMode
        ? renderToolbarButton("properties", currentLocale() === "pt-BR" ? "Voltar à edição HMI" : "Return to HMI editing", () => setHmiPresentationMode(false))
        : renderToolbarButton("start", currentLocale() === "pt-BR" ? "Operar HMI" : "Operate HMI", () => setHmiPresentationMode(true));
      hmiModeButtons.push(modeButton);
      editGroup.appendChild(modeButton);
      if (hmiPresentationMode) {
        const pageName = document.createElement("span");
        pageName.className = "appbar__hmi-page-name";
        pageName.textContent = currentPage?.name ?? "HMI";
        editGroup.appendChild(pageName);
      }
      if (hmiPresentationMode) {
        const exitButton = renderToolbarButton("back", currentLocale() === "pt-BR" ? "Sair da tela HMI" : "Exit HMI screen", () => {
          hmiPresentationMode = false;
          setSubcircuitEditorMode("circuit");
        });
        hmiModeButtons.push(exitButton);
        editGroup.appendChild(exitButton);
      }
    }
    if (subcircuitEditorMode !== "hmi") {
      editGroup.appendChild(renderToolbarButton("createHmiPage", currentLocale() === "pt-BR" ? "Editar HMI no canvas" : "Edit HMI on canvas", () => openHmiDesigner()));
    } else if (!editingSubcircuit) {
      editGroup.appendChild(renderToolbarButton("back", currentLocale() === "pt-BR" ? "Voltar ao esquemático" : "Back to schematic", () => setSubcircuitEditorMode("circuit")));
    }
  }
  editGroup.append(
    renderToolbarButton("blocksToDsl", t("blocksToDsl"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenDslEditor" }), false, "DSL"),
    renderToolbarButton("properties", t("componentProperties"), () => openSelectedProperties(), !getSelectedComponent()),
    renderToolbarButton(
      "delete",
      state.selectedWireIds.length > 0 ? t("deleteSelectedItems") : t("deleteSelectedComponent"),
      () => deleteSelectedItems(),
      state.selectedWireIds.length === 0 && state.selectedComponentIds.length === 0,
    ),
  );
  if (hmiPresentationMode) {
    editGroup.querySelectorAll<HTMLButtonElement>("button").forEach((button) => { button.hidden = true; });
    hmiNavigationButtons.forEach((button) => { button.hidden = true; });
    hmiModeButtons.forEach((button) => { button.hidden = false; });
  }

  const viewGroup = document.createElement("div");
  viewGroup.className = "appbar__group";
  viewGroup.append(
    renderToolbarButton("zoomFitSelection", t("zoomFitSelection"), () => zoomToFitSelection(), state.selectedComponentIds.length === 0),
    renderToolbarButton("zoomFitAll", t("zoomFitAll"), () => zoomToFitAll(), !activeSceneFitBoundingBox()),
    renderToolbarButton("zoomReset", t("zoomReset"), () => zoomReset()),
  );

  const meta = document.createElement("div");
  meta.className = "appbar__meta";

  const selection = document.createElement("div");
  selection.className = "appbar__selection";
  selection.textContent = selectionLabel();

  const status = document.createElement("div");
  status.className = `appbar__status appbar__status--${simulationStatus}`;
  status.textContent = simulationStatus === "running" ? t("running") : simulationStatus === "paused" ? t("paused") : t("stopped");
  const rateLabel = document.createElement("span");
  rateLabel.className = "appbar__status-rate";
  rateLabel.textContent = simulationRateText();
  status.appendChild(rateLabel);

  // Indicador SEPARADO do relógio elétrico acima -- ver comentário de `mcuRealTimeRatio` (achado
  // 2026-07-22: "100%" do solver elétrico não garante que o MCU/QEMU acompanha tempo real).
  const mcuRateLabel = document.createElement("span");
  mcuRateLabel.className = "appbar__status-mcu-rate";
  mcuRateLabel.title = t("mcuRealTimeRatioTooltip");
  mcuRateLabel.textContent = mcuRealTimeRatioText();
  mcuRateLabel.classList.toggle("appbar__status-mcu-rate--low", mcuRealTimeRatioIsLow());
  mcuRateLabel.hidden = mcuRealTimeRatio === undefined || simulationStatus !== "running";
  status.appendChild(mcuRateLabel);

  meta.append(selection, status);
  bar.append(fileGroup, simGroup, editGroup, viewGroup, subcircuitGroup, meta);
  return bar;
}

type ToolbarIconKind = "open" | "save" | "saveProjectAs" | "start" | "pause" | "stop" | "properties" | "delete" | "zoomFitSelection" | "zoomFitAll" | "zoomReset" | "blocksToDsl" | "dslToBlocks" | "back" | "forward" | "createPin" | "createHmiPage" | "selectExposedComponents" | "selectExportedProperties";

function renderIcon(kind: ToolbarIconKind): SVGSVGElement {
  const svg = document.createElementNS(SVG_NS, "svg");
  svg.setAttribute("viewBox", "0 0 24 24");
  svg.setAttribute("aria-hidden", "true");
  svg.classList.add("appbar__icon");

  switch (kind) {
    case "open":
      svg.innerHTML = '<path d="M4 18h16"></path><path d="M5 18V7h5l2 2h7v9"></path><path d="M12 12l3 3"></path><path d="M12 12l-3 3"></path><path d="M12 6v9"></path>';
      break;
    case "save":
      svg.innerHTML = '<path d="M5 4h11l3 3v13H5z"></path><path d="M8 4v6h8V4"></path><path d="M9 18h6"></path>';
      break;
    case "saveProjectAs":
      // Mesmo disquete de "save", com um asterisco no canto -- convenção comum pra "Salvar Como"
      // (grava sempre num arquivo novo/escolhido, ao contrário de "Salvar" que grava direto).
      svg.innerHTML = '<path d="M5 4h9l3 3v13H5z"></path><path d="M8 4v5h6V4"></path><path d="M9 18h4"></path><path d="M18.5 8.5v4"></path><path d="M16.7 9.5l3.6 2"></path><path d="M20.3 9.5l-3.6 2"></path>';
      break;
    case "start":
      svg.innerHTML = '<path d="M8 5.5 18 12 8 18.5z"></path>';
      break;
    case "pause":
      svg.innerHTML = '<rect x="7" y="6" width="3.5" height="12" rx="1"></rect><rect x="13.5" y="6" width="3.5" height="12" rx="1"></rect>';
      break;
    case "stop":
      svg.innerHTML = '<rect x="7" y="7" width="10" height="10"></rect>';
      break;
    case "properties":
      svg.innerHTML = '<path d="M6 7h12"></path><path d="M6 12h12"></path><path d="M6 17h8"></path><circle cx="16.5" cy="17" r="1.75"></circle>';
      break;
    case "blocksToDsl":
      svg.innerHTML = '<path d="M5 5h14v14H5z"></path><path d="m9 9-2 3 2 3"></path><path d="m15 9 2 3-2 3"></path><path d="M11 16h2"></path>';
      break;
    case "dslToBlocks":
      svg.innerHTML = '<path d="M5 5h14v14H5z"></path><path d="m8 12 2.5 2.5L16 9"></path>';
      break;
    case "delete":
      svg.innerHTML = '<path d="M6 7h12"></path><path d="M9 7V5h6v2"></path><path d="M8 7l1 11h6l1-11"></path><path d="M10 10v5"></path><path d="M14 10v5"></path>';
      break;
    case "zoomFitSelection":
      svg.innerHTML = '<rect x="7" y="7" width="10" height="10" rx="1"></rect><path d="M3 8V4h4"></path><path d="M21 8V4h-4"></path><path d="M3 16v4h4"></path><path d="M21 16v4h-4"></path>';
      break;
    case "zoomFitAll":
      svg.innerHTML = '<circle cx="11" cy="11" r="6.5"></circle><line x1="20" y1="20" x2="15.5" y2="15.5"></line><path d="M3 8V4h4"></path><path d="M21 8V4h-4"></path><path d="M3 16v4h4"></path>';
      break;
    case "zoomReset":
      svg.innerHTML = '<circle cx="11" cy="11" r="6.5"></circle><line x1="20" y1="20" x2="15.5" y2="15.5"></line><text x="8" y="14.5" font-size="8" stroke="none" fill="currentColor">1:1</text>';
      break;
    case "back":
      svg.innerHTML = '<path d="M19 12H5"></path><path d="m11 18-6-6 6-6"></path>';
      break;
    case "forward":
      svg.innerHTML = '<path d="M5 12h14"></path><path d="m13 6 6 6-6 6"></path>';
      break;
    case "createPin":
      svg.innerHTML = '<circle cx="8" cy="7" r="2.5"></circle><path d="M8 9.5v7"></path><path d="M8 16.5h6"></path><path d="M17 5v6"></path><path d="M14 8h6"></path>';
      break;
    case "createHmiPage":
      svg.innerHTML = '<rect x="3" y="4" width="18" height="16" rx="2"></rect><path d="M3 9h18M7 13h4v4H7zM14 13h3M14 16h3"></path>';
      break;
    case "selectExposedComponents":
      svg.innerHTML = '<rect x="4" y="5" width="4" height="4" rx="0.5"></rect><path d="M5 7l1 1 2-2"></path><path d="M11 7h9"></path><rect x="4" y="15" width="4" height="4" rx="0.5"></rect><path d="M5 17l1 1 2-2"></path><path d="M11 17h9"></path>';
      break;
    case "selectExportedProperties":
      svg.innerHTML = '<path d="M4 8h9"></path><path d="M4 12h9"></path><path d="M4 16h6"></path><path d="M17 15V6"></path><path d="M14 9l3-3 3 3"></path>';
      break;
  }

  return svg;
}

function installCanvasEventHandlers(canvas: HTMLDivElement, canvasContent: HTMLDivElement): void {
  let marqueeStart: Point | undefined;
  let marqueeStartScreen: Point | undefined;
  let marqueeRectEl: HTMLElement | undefined;
  let marqueeJustFinished = false;
  let keyboardNavigationReleased = false;

  canvas.addEventListener("focus", () => {
    keyboardNavigationReleased = false;
  });
  canvas.addEventListener("keydown", (event) => {
    if (document.activeElement !== canvas) return;
    if (hmiPresentationMode) {
      event.preventDefault();
      if (event.key === "Escape") {
        // Tela HMI: Esc sai da tela cheia (docs/61 §7.3); fora dela, a edição é pelo menu de contexto.
        if (!visualRole) setHmiPresentationMode(false);
        else if (visualWindowInfo.window === "fullscreen") requestVisualWindow("exitFullscreen");
      }
      return;
    }
    if (event.key === "Tab") {
      const hasSelection = state.selectedComponentIds.length + state.selectedWireIds.length > 0;
      if (keyboardNavigationReleased && !hasSelection) return;
      event.preventDefault();
      stepCanvasKeyboardSelection(event.shiftKey ? -1 : 1);
      return;
    }
    if (event.key === "Escape") {
      keyboardNavigationReleased = true;
      canvasKeyboardCurrentId = undefined;
      if (state.selectedComponentIds.length + state.selectedWireIds.length > 0) {
        clearSelection();
        persistState();
        render();
      }
      return;
    }
    // Com nada selecionado, uma seta é a entrada suave usada pelo IPD: escolhe o primeiro objeto;
    // com seleção, o handler global existente continua responsável pelo nudge de 8/0,8 px.
    if (event.key.startsWith("Arrow") && state.selectedComponentIds.length + state.selectedWireIds.length === 0) {
      event.preventDefault();
      stepCanvasKeyboardSelection(1);
    }
  });

  canvas.addEventListener("pointermove", (event) => {
    if (!state.pendingConnection) return;
    updatePendingWireDock(eventToCanvasPoint(event, canvas));
  });
  canvas.addEventListener("click", (event) => {
    hideContextMenu();
    if (hmiPresentationMode) return;
    if (placingTypeId) {
      const pt = eventToCanvasPoint(event, canvas);
      const snappedX = snapCoordinate(pt.x, WIRE_GRID_SIZE);
      const snappedY = snapCoordinate(pt.y, WIRE_GRID_SIZE);
      const newComponents = componentsToAddForTypeId(placingTypeId);
      for (const comp of newComponents) { comp.x = snappedX; comp.y = snappedY; }
      setActiveSceneComponents([...activeSceneComponents(), ...newComponents]);
      storeWebviewState();
      persistState();
      exitPlacementMode();
      render();
      return;
    }
    if (marqueeJustFinished) {
      marqueeJustFinished = false;
      return;
    }
    if (state.pendingConnection) {
      handlePendingWireCanvasClick(eventToCanvasPoint(event, canvas));
      return;
    }
    clearSelection();
    clearPendingWire();
    persistState();
    render();
  });
  canvas.addEventListener("contextmenu", (event) => {
    // Handler mais GENÉRICO (fundo vazio) -- roda DEPOIS de qualquer handler mais específico
    // (componente/fio/handle), já que `canvas` é ancestor deles no DOM e eles não cortam mais a
    // propagação (ver `showContextMenu`). Se algum já tratou (defaultPrevented), não faz nada --
    // nunca substitui um menu mais específico pelo genérico "Selecionar tudo".
    if (event.defaultPrevented) return;
    event.preventDefault();
    if (hmiPresentationMode) {
      // Operação da Tela HMI: o menu existe e mostra só o que se aplica (docs/61 §9).
      if (visualRole) showContextMenu(event, visualRoleMenuItems());
      return;
    }
    if (placingTypeId) {
      // Mesmo padrão de Esc: botão direito cancela a ferramenta ativa, nunca deixa o modo de
      // posicionamento aberto por baixo do menu de contexto genérico.
      exitPlacementMode();
      render();
      return;
    }
    if (state.pendingConnection) {
      // Botão direito recua um canto fixado; sem cantos, cancela o fio (como no SimulIDE).
      if (!undoPendingWireCorner()) clearPendingWire();
      return;
    }
    clearSelection();
    render();
    const history = activeUndoHistory();
    const canUndo = visualRole ? visualHistory.canUndo : history.undoStack.length > 0;
    const canRedo = visualRole ? visualHistory.canRedo : history.redoStack.length > 0;
    showContextMenu(event, [
      { label: t("paste"), onClick: () => pasteClipboardItems(), disabled: !hasPasteableClipboard(), shortcut: "Ctrl+V" },
      { label: t("undo"), onClick: () => undo(), disabled: !canUndo, shortcut: "Ctrl+Z" },
      { label: t("redo"), onClick: () => redo(), disabled: !canRedo, shortcut: "Ctrl+Y" },
      { kind: "separator" },
      { label: t("selectAll"), onClick: () => selectAll() },
      { kind: "separator" },
      { label: t("zoomFitAll"), onClick: () => zoomToFitAll(), disabled: !activeSceneFitBoundingBox() },
      { label: t("zoomReset"), onClick: () => zoomReset() },
      ...(visualRole
        ? [{ kind: "separator" } as ContextMenuItem, ...visualRoleMenuItems()]
        : [{ kind: "separator" } as ContextMenuItem, { label: t("importCircuit"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestImportCircuit" }) }]),
    ]);
  });

  // Marquee (retângulo de arrasto a partir do fundo vazio) -- seleção por interseção, igual ao
  // SimulIDE real (`QGraphicsView::RubberBandDrag` puro, sem distinção de sentido de arrasto, ver
  // `.spec/archive/legacy-v2/lasecsimul.spec` seção 13.4). Só começa se o pointerdown for no fundo (componente/fio/pino
  // já chamam `stopPropagation()` nos próprios listeners, então nunca chegam aqui).
  canvas.addEventListener("pointerdown", (event) => {
    if (event.button !== 0 || state.pendingConnection) return;
    if (hmiPresentationMode) return;
    // Pino/fio não chamam `stopPropagation()` no PRÓPRIO `pointerdown` (só no `click`) -- sem este
    // guard, o evento borbulha até aqui e `setPointerCapture` rouba o pointer do pino, quebrando o
    // clique que inicia um fio (mesma classe de bug já corrigida 2x antes nesta sessão, ver
    // .spec/archive/legacy-v2/lasecsimul.spec — pointerdown de filho sem stopPropagation some o alvo do clique
    // sintetizado quando o `render()` do `onUp` do marquee recria o DOM no meio do gesto).
    if (
      event.target instanceof Element &&
      (event.target.closest(".pin-terminal") || event.target.closest(".component") || event.target.closest(".component-floating-label") || event.target.closest("polyline[data-wire-id]"))
    ) {
      return;
    }
    marqueeStart = eventToCanvasPoint(event, canvas);
    marqueeStartScreen = { x: event.clientX, y: event.clientY };
    canvas.setPointerCapture(event.pointerId);

    const onMove = (moveEvent: PointerEvent): void => {
      const dx = moveEvent.clientX - marqueeStartScreen!.x;
      const dy = moveEvent.clientY - marqueeStartScreen!.y;
      if (!marqueeRectEl) {
        if (Math.hypot(dx, dy) < 4) return; // limiar -- abaixo disso ainda pode ser um clique simples
        marqueeRectEl = document.createElement("div");
        marqueeRectEl.className = "marquee-rect";
        canvas.appendChild(marqueeRectEl);
      }
      const rect = canvas.getBoundingClientRect();
      marqueeRectEl.style.left = `${Math.min(marqueeStartScreen!.x, moveEvent.clientX) - rect.left}px`;
      marqueeRectEl.style.top = `${Math.min(marqueeStartScreen!.y, moveEvent.clientY) - rect.top}px`;
      marqueeRectEl.style.width = `${Math.abs(dx)}px`;
      marqueeRectEl.style.height = `${Math.abs(dy)}px`;
    };

    const finish = (): void => {
      canvas.removeEventListener("pointermove", onMove);
      canvas.removeEventListener("pointerup", onUp);
      canvas.removeEventListener("pointercancel", finish);
      marqueeRectEl?.remove();
      marqueeRectEl = undefined;
      marqueeStart = undefined;
      marqueeStartScreen = undefined;
    };

    const onUp = (upEvent: PointerEvent): void => {
      const hadRect = Boolean(marqueeRectEl);
      if (hadRect) {
        applyMarqueeSelection(marqueeStart!, eventToCanvasPoint(upEvent, canvas), upEvent.shiftKey);
        marqueeJustFinished = true;
        persistState();
      }
      finish();
      if (hadRect) render();
    };

    canvas.addEventListener("pointermove", onMove);
    canvas.addEventListener("pointerup", onUp, { once: true });
    canvas.addEventListener("pointercancel", finish, { once: true });
  });

  // Pan com botão do meio (MiddleButton) -- igual ao SimulIDE (`CircuitView::mousePressEvent` com
  // `Qt::MiddleButton` → `ScrollHandDrag`). Mutação direta de `state.viewport` + transform sem
  // `render()` (mesmo padrão do wheel acima -- evita recriar o DOM a cada pixel arrastado).
  canvas.addEventListener("pointerdown", (event) => {
    if (event.button !== 1) return;
    event.preventDefault(); // impede autoscroll cursor do browser com botão do meio
    const startClientX = event.clientX;
    const startClientY = event.clientY;
    const startViewportX = state.viewport.x;
    const startViewportY = state.viewport.y;
    canvas.setPointerCapture(event.pointerId);
    setViewportPanActive(true);
    const onPanMove = (moveEvent: PointerEvent): void => {
      state.viewport.x = startViewportX + (moveEvent.clientX - startClientX);
      state.viewport.y = startViewportY + (moveEvent.clientY - startClientY);
      canvasContent.style.transform = `translate(${state.viewport.x}px, ${state.viewport.y}px) scale(${state.viewport.zoom})`;
    };
    const finishPan = (): void => {
      canvas.removeEventListener("pointermove", onPanMove);
      canvas.removeEventListener("pointerup", finishPan);
      canvas.removeEventListener("pointercancel", finishPan);
      setViewportPanActive(false);
      persistViewport();
    };
    canvas.addEventListener("pointermove", onPanMove);
    canvas.addEventListener("pointerup", finishPan, { once: true });
    canvas.addEventListener("pointercancel", finishPan, { once: true });
  });

  canvas.addEventListener(
    "wheel",
    (event) => {
      event.preventDefault();
      const rect = canvas.getBoundingClientRect();
      const screenX = event.clientX - rect.left;
      const screenY = event.clientY - rect.top;
      const oldZoom = state.viewport.zoom || 1;
      // Mesma fórmula do SimulIDE (CircuitView::wheelEvent: 2^(deltaY/700)). Teto ERA 4x, decisão do
      // LasecSimul (SimulIDE real não tem limite codificado, ver `.spec` seção 13.4) -- baixo demais
      // pra examinar detalhe fino (ex: rótulo/lead de um `symbol.pin` no Modo Símbolo, pedido real do
      // usuário). Levantado pra 64x (16× o teto antigo, "praticamente ilimitado" na prática) --
      // continua finito, nunca `Infinity`, pra não arriscar imprecisão numérica/CSS em escala
      // extrema.
      const factor = Math.pow(2, -event.deltaY / 700);
      const newZoom = Math.min(64, Math.max(0.2, oldZoom * factor));
      const localX = (screenX - state.viewport.x) / oldZoom;
      const localY = (screenY - state.viewport.y) / oldZoom;
      state.viewport.x = screenX - localX * newZoom;
      state.viewport.y = screenY - localY * newZoom;
      state.viewport.zoom = newZoom;
      canvasContent.style.transform = `translate(${state.viewport.x}px, ${state.viewport.y}px) scale(${newZoom})`;
      noteViewportWheel();
      scheduleViewportPersist();
    },
    { passive: false }
  );
}

/** Persiste o viewport só quando a roda PARA (mesmo princípio do pan com botão do meio, que só
 * persiste no solte) -- `persistState()` serializa o projeto inteiro (chave de undo, `setState`,
 * `"projectChanged"` com catálogo e tudo, e o Host ainda refaz o diff contra o Core), e um mouse de
 * rolagem suave/touchpad dispara dezenas de `wheel` por segundo. Rodar isso a cada evento travava
 * o zoom e, pior, enfileirava snapshots com viewports intermediários que voltavam atrasados no eco
 * (`syncStatePatch`) e faziam a imagem pular (bug relatado 2026-10-13). */
function scheduleViewportPersist(): void {
  if (viewportPersistTimer !== undefined) clearTimeout(viewportPersistTimer);
  viewportPersistTimer = setTimeout(() => {
    viewportPersistTimer = undefined;
    persistViewport();
  }, 200);
}

/** Bounding box REAL (caixa própria de cada componente -- tamanho/rotação/flip via `componentBox`/
 * `rotatedComponentLocalBox`, os MESMOS usados pelo render pra posicionar o `<div>` -- nunca mais um
 * "+-32px" fixo em torno da âncora, que subestimava componentes grandes e superestimava pequenos) em
 * coordenadas de mundo. */
function approximateBoundingBox(components: readonly WebviewComponentModel[]): { minX: number; minY: number; maxX: number; maxY: number } | undefined {
  if (components.length === 0) return undefined;
  let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity;
  for (const c of components) {
    const box = componentBox(c.typeId, c.properties);
    const origin = componentLocalOrigin(c.typeId, c.properties);
    const rotated = rotatedComponentLocalBox(box, c.rotation, Boolean(c.flipH), Boolean(c.flipV), origin);
    minX = Math.min(minX, c.x + rotated.x);
    minY = Math.min(minY, c.y + rotated.y);
    maxX = Math.max(maxX, c.x + rotated.x + rotated.width);
    maxY = Math.max(maxY, c.y + rotated.y + rotated.height);
  }
  return { minX, minY, maxX, maxY };
}

/** Bounding box da cena ATIVA pra "Ajustar zoom a tudo" -- em Modo Símbolo/Ícone, une o retângulo do
 * PRÓPRIO canvas (`state.symbolCanvas`/`iconCanvas`, largura/altura do documento) com a caixa de
 * cada elemento (pinos/formas/projeções de componente exposto podem se estender além do canvas,
 * ver `fallbackExposedComponentPosition`) -- sem isto, "tudo" ignorava o corpo/fundo do Símbolo
 * inteiro sempre que a cena tinha poucos elementos nas bordas. Em Modo Subcircuito, só os
 * componentes reais (sem conceito de "canvas" no circuito interno). */
function activeSceneFitBoundingBox(): { minX: number; minY: number; maxX: number; maxY: number } | undefined {
  const componentsBox = approximateBoundingBox(activeSceneComponents());
  if (subcircuitEditorMode === "circuit") return componentsBox;
  const hmiPage = subcircuitEditorMode === "hmi" ? hmiPageForEditing() : undefined;
  if (hmiPage) {
    const canvasBox = { minX: 0, minY: 0, maxX: hmiPage.width, maxY: hmiPage.height };
    if (!componentsBox) return canvasBox;
    return { minX: Math.min(componentsBox.minX, canvasBox.minX), minY: Math.min(componentsBox.minY, canvasBox.minY), maxX: Math.max(componentsBox.maxX, canvasBox.maxX), maxY: Math.max(componentsBox.maxY, canvasBox.maxY) };
  }
  const canvas = subcircuitEditorMode === "symbol" ? state.symbolCanvas : state.iconCanvas;
  const canvasBox = canvas ? { minX: 0, minY: 0, maxX: canvas.width, maxY: canvas.height } : undefined;
  if (!componentsBox) return canvasBox;
  if (!canvasBox) return componentsBox;
  return {
    minX: Math.min(componentsBox.minX, canvasBox.minX),
    minY: Math.min(componentsBox.minY, canvasBox.minY),
    maxX: Math.max(componentsBox.maxX, canvasBox.maxX),
    maxY: Math.max(componentsBox.maxY, canvasBox.maxY),
  };
}

/** Ajusta `state.viewport` pra enquadrar a bounding box informada dentro da área visível do canvas,
 * com 10% de margem -- mesmos limites de zoom [0.2, 64] do wheel-zoom (`.spec` seção 13.4), pra
 * nunca produzir um zoom fora da faixa que o próprio scroll já respeita. */
function zoomToBoundingBox(box: { minX: number; minY: number; maxX: number; maxY: number }): void {
  if (!canvasElement) return;
  const viewWidth = canvasElement.clientWidth;
  const viewHeight = canvasElement.clientHeight;
  const width = box.maxX - box.minX;
  const height = box.maxY - box.minY;
  if (viewWidth <= 0 || viewHeight <= 0 || width <= 0 || height <= 0) return;
  const zoom = Math.min(64, Math.max(0.2, Math.min(viewWidth / width, viewHeight / height) * 0.9));
  const centerX = (box.minX + box.maxX) / 2;
  const centerY = (box.minY + box.maxY) / 2;
  state.viewport = { zoom, x: viewWidth / 2 - centerX * zoom, y: viewHeight / 2 - centerY * zoom };
  if (canvasContentElement) canvasContentElement.style.transform = `translate(${state.viewport.x}px, ${state.viewport.y}px) scale(${zoom})`;
  positionMathEmbeds();
  persistViewport();
}

function zoomToFitAll(): void {
  if (visualRole && hmiPresentationMode) {
    fitHmiPageForPresentation();
    return;
  }
  const box = activeSceneFitBoundingBox();
  if (box) zoomToBoundingBox(box);
}

/** Operação da Tela HMI (docs/62 §7.3): a página inteira cabe na janela com escala UNIFORME e faixas
 * laterais -- nunca estica, nunca corta, sem a margem de 10% da edição. Refeito a cada mudança de
 * tamanho (janela normal, maximizada, tela cheia, outro monitor). */
function fitHmiPageForPresentation(): void {
  const page = hmiPageForEditing();
  if (!page || !canvasElement || !canvasContentElement) return;
  const viewWidth = canvasElement.clientWidth;
  const viewHeight = canvasElement.clientHeight;
  if (viewWidth <= 0 || viewHeight <= 0 || page.width <= 0 || page.height <= 0) return;
  const zoom = Math.min(viewWidth / page.width, viewHeight / page.height);
  state.viewport = { zoom, x: (viewWidth - page.width * zoom) / 2, y: (viewHeight - page.height * zoom) / 2 };
  canvasContentElement.style.transform = `translate(${state.viewport.x}px, ${state.viewport.y}px) scale(${zoom})`;
  positionMathEmbeds();
}

/** Chama `zoomToFitAll()` só depois que o navegador de fato mediu o layout do canvas (`requestAnimationFrame`)
 * -- `zoomToBoundingBox` lê `canvasElement.clientWidth/Height`, que ainda é 0 se chamado
 * sincronamente logo após criar/trocar de sessão (o `<div>` do canvas acabou de entrar no DOM, sem
 * layout ainda) -- sem isto, "ajustar zoom automaticamente ao abrir Símbolo/Ícone/Subcircuito"
 * (pedido original) silenciosamente não fazia nada na 1ª vez. */
function zoomToFitAllDeferred(): void {
  requestAnimationFrame(() => zoomToFitAll());
}

function zoomToFitSelection(): void {
  const selectedIds = new Set(state.selectedComponentIds);
  const box = approximateBoundingBox(activeSceneComponents().filter((c) => selectedIds.has(c.id)));
  if (box) zoomToBoundingBox(box);
}

/** Zoom 1:1 mantendo o CENTRO da área visível fixo -- mesma técnica de "zoom ancorado num ponto de
 * tela" do wheel-zoom acima, só que ancorado no centro do viewport em vez do cursor. */
function zoomReset(): void {
  if (!canvasElement) return;
  const screenX = canvasElement.clientWidth / 2;
  const screenY = canvasElement.clientHeight / 2;
  const oldZoom = state.viewport.zoom || 1;
  const localX = (screenX - state.viewport.x) / oldZoom;
  const localY = (screenY - state.viewport.y) / oldZoom;
  state.viewport = { zoom: 1, x: screenX - localX, y: screenY - localY };
  if (canvasContentElement) canvasContentElement.style.transform = `translate(${state.viewport.x}px, ${state.viewport.y}px) scale(1)`;
  positionMathEmbeds();
  persistViewport();
}

function canvasKeyboardNavigationItems(): IpdNavigationItem[] {
  const items: IpdNavigationItem[] = activeSceneComponents()
    .filter((component) => !component.hidden && !component.hiddenByUser)
    .map((component) => ({
      id: component.id,
      x: component.x,
      y: component.y,
      kind: "component" as const,
      label: component.label?.trim() || component.typeId,
      rotation: component.rotation,
    }));
  if (subcircuitEditorMode !== "circuit") return items;
  for (const wire of state.topology.conductors) {
    if (wire.hidden) continue;
    const anchor = wirePolylinePoints(wire)[0] ?? { x: 0, y: 0 };
    items.push({ id: wire.id, x: anchor.x, y: anchor.y, kind: "wire", label: `${t("wireLabel")} ${wire.id}` });
  }
  return items;
}

function ensureCanvasKeyboardItemVisible(item: IpdNavigationItem): void {
  if (!canvasElement) return;
  const zoom = state.viewport.zoom || 1;
  const screenX = state.viewport.x + item.x * zoom;
  const screenY = state.viewport.y + item.y * zoom;
  const margin = 48;
  if (
    screenX >= margin && screenX <= canvasElement.clientWidth - margin &&
    screenY >= margin && screenY <= canvasElement.clientHeight - margin
  ) return;
  state.viewport.x = canvasElement.clientWidth / 2 - item.x * zoom;
  state.viewport.y = canvasElement.clientHeight / 2 - item.y * zoom;
}

function stepCanvasKeyboardSelection(direction: 1 | -1): void {
  const items = canvasKeyboardNavigationItems();
  const order = ipdNavigationOrder(items);
  const selectedIds = [...state.selectedComponentIds, ...state.selectedWireIds];
  const selectedCurrent = selectedIds.length === 1 ? selectedIds[0] : undefined;
  const current = canvasKeyboardCurrentId && selectedIds.includes(canvasKeyboardCurrentId)
    ? canvasKeyboardCurrentId
    : selectedCurrent;
  const nextId = stepIpdNavigation(order, current, direction);
  if (!nextId) return;
  const next = items.find((item) => item.id === nextId);
  if (!next) return;
  canvasKeyboardCurrentId = nextId;
  if (next.kind === "component") selectOnlyComponent(nextId);
  else selectOnlyWire(nextId);
  ensureCanvasKeyboardItemVisible(next);
  persistState();
  render();
}

function updateCanvasKeyboardAnnouncement(): void {
  if (!canvasAnnouncerElement) return;
  const items = canvasKeyboardNavigationItems();
  const navigableIds = new Set(items.map((item) => item.id));
  const selection = [...state.selectedComponentIds, ...state.selectedWireIds].filter((id) => navigableIds.has(id));
  const announcement = describeIpdNavigationSelection(items, selection, state.locale === "pt-BR" ? "pt-BR" : "en");
  if (announcement === lastCanvasAnnouncement) return;
  lastCanvasAnnouncement = announcement;
  canvasAnnouncerElement.textContent = announcement;
}

function ensureRenderShell(): { canvas: HTMLDivElement; canvasContent: HTMLDivElement; wireLayer: SVGSVGElement } | undefined {
  if (!app) return undefined;

  const nextAppBar = renderAppBar();
  if (appBarElement) appBarElement.replaceWith(nextAppBar);
  else app.appendChild(nextAppBar);
  appBarElement = nextAppBar;

  if (!canvasElement || !canvasContentElement || !wireLayerElement) {
    canvasElement = document.createElement("div");
    canvasElement.className = "canvas";
    canvasElement.tabIndex = 0;
    canvasElement.setAttribute("role", "application");
    canvasElement.setAttribute("aria-label", t("canvasAriaLabel"));

    canvasAnnouncerElement = document.createElement("p");
    canvasAnnouncerElement.id = "canvas-selection-announcer";
    canvasAnnouncerElement.className = "sr-only";
    canvasAnnouncerElement.setAttribute("role", "status");
    canvasAnnouncerElement.setAttribute("aria-live", "polite");
    canvasElement.setAttribute("aria-describedby", canvasAnnouncerElement.id);
    canvasElement.appendChild(canvasAnnouncerElement);

    canvasContentElement = document.createElement("div");
    canvasContentElement.className = "canvas-content";

    wireLayerElement = document.createElementNS(SVG_NS, "svg");
    wireLayerElement.classList.add("wire-layer");
    canvasContentElement.appendChild(wireLayerElement);
    canvasElement.appendChild(canvasContentElement);
    installCanvasEventHandlers(canvasElement, canvasContentElement);
  }

  if (canvasElement.parentElement !== app) app.appendChild(canvasElement);
  if (appBarElement.nextSibling !== canvasElement) app.insertBefore(canvasElement, appBarElement.nextSibling);

  canvasContentElement.style.transform = `translate(${state.viewport.x}px, ${state.viewport.y}px) scale(${state.viewport.zoom})`;
  if (wireLayerElement.parentElement !== canvasContentElement) canvasContentElement.insertBefore(wireLayerElement, canvasContentElement.firstChild);
  else if (canvasContentElement.firstChild !== wireLayerElement) canvasContentElement.insertBefore(wireLayerElement, canvasContentElement.firstChild);

  return { canvas: canvasElement, canvasContent: canvasContentElement, wireLayer: wireLayerElement };
}

function clearEphemeralCanvasChildren(canvasContent: HTMLDivElement): void {
  for (const child of Array.from(canvasContent.children)) {
    if (!(child instanceof HTMLElement)) continue;
    if (
      child.classList.contains("component--board-overlay") ||
      child.classList.contains("component-floating-label") ||
      child.classList.contains("component--exposed-projection") ||
      child.classList.contains("component--symbol-canvas-background") ||
      child.classList.contains("hmi-page-navigation-control") ||
      // Sem isto as alças acumulavam: `renderResizeHandles` cria um jogo novo a cada `render()` e
      // nada apagava o anterior, então mover um componente selecionado deixava um rastro de
      // quadradinhos nas posições por onde ele passou ("quando eu movimento fica um ruído").
      child.classList.contains("resize-handle")
    ) {
      child.remove();
    }
  }
}

/** Compila os `symbol.pin` da cena ATUAL em `PackagePin[]` -- espelha
 * `catalog/subcircuitSymbolScene.ts::compileSymbolScene` (host, não importável aqui, fronteira de
 * `tsconfig.webview.json`), MESMA fórmula, duplicada por necessidade (mesmo padrão já estabelecido
 * de `packagePinBoxSide`/`labelBoxSize` nos dois lados). Usada SÓ pra prévia ao vivo do canvas de
 * Símbolo/Ícone -- desenhar lead+rótulo pelo MESMO `packagePinLeadSvg` que um dispositivo colocado
 * usa, em vez de tentar aproximar visualmente com CSS (3 divergências reais encontradas nessa
 * tentativa: placeholder de erro, tamanho/posição de fonte, espessura/cor do lead -- decidido migrar
 * pro pipeline real de vez em vez de perseguir cada detalhe via CSS). Alinhamento/visibilidade do
 * rótulo usam `symbolPinLabelPackageFields` (`componentLabels.ts`, importável dos dois lados) em vez
 * de repetir a lógica à mão -- bug real corrigido aqui: antes este preview E `compileSymbolScene`
 * tinham o MESMO hardcode `labelTextAnchor:"middle"` incondicional cada um por conta própria, então
 * corrigir só o lado do arquivo salvo deixaria o preview ao vivo divergente dele. */
function compileLiveSymbolPins(elements: readonly WebviewComponentModel[]): PackagePin[] {
  const pins: PackagePin[] = [];
  const seenPinIds = new Set<string>();
  for (const component of elements) {
    if (component.typeId !== SYMBOL_PIN_TYPE_ID) continue;
    const pinId = typeof component.properties.pinId === "string" ? component.properties.pinId.trim() : "";
    if (!pinId || seenPinIds.has(pinId)) continue;
    seenPinIds.add(pinId);
    const length = typeof component.properties.length === "number" ? component.properties.length : 8;
    const box = Math.max(14, length * 2 + 6);
    const anchorX = component.x + box / 2;
    const anchorY = component.y + box / 2;
    const label = component.label || pinId;
    const labelFontSize = typeof component.properties.labelFontSize === "number" ? component.properties.labelFontSize : 7;
    const pin: PackagePin = {
      id: pinId, x: anchorX, y: anchorY,
      angle: (180 - component.rotation + 360) % 360,
      length, label, labelFontSize,
      ...symbolPinLabelPackageFields(component.properties, component.showId),
    };
    if (typeof component.properties["__ui_idLabelX"] === "number" && typeof component.properties["__ui_idLabelY"] === "number") {
      pin.labelX = component.x + (component.properties["__ui_idLabelX"] as number);
      pin.labelY = component.y + (component.properties["__ui_idLabelY"] as number);
    }
    if (typeof component.properties["__ui_idLabelRotation"] === "number" && component.properties["__ui_idLabelRotation"]) {
      pin.labelRotation = component.properties["__ui_idLabelRotation"] as number;
    }
    if (typeof component.properties["__ui_idLabelColor"] === "string") pin.labelColor = component.properties["__ui_idLabelColor"] as string;
    if (typeof component.properties.kind === "string") pin.kind = component.properties.kind as string;
    pins.push(pin);
  }
  return pins;
}

/** Desenha o corpo/fundo do Símbolo/Ícone (`state.symbolCanvas`/`iconCanvas` -- largura/altura/borda/
 * fundo do PRÓPRIO documento, ver `SubcircuitDocument.symbol`/`icon`) MAIS os pinos ao vivo (Modo
 * Símbolo, `compileLiveSymbolPins`) como uma camada de fundo, atrás de toda forma da cena.
 * Reaproveita `livePackagePreviewSymbolSvg` (MESMO pipeline `resolvePackageLayout`+`packageBodySvg`
 * que desenha qualquer símbolo/ícone real colocado, já usado pelo ícone do catálogo -- ver
 * `registeredSources.ts::iconDescriptorToSvgInline`) -- lead+rótulo de pino são desenhados aqui, NÃO
 * mais pelo componente `symbol.pin` individual nem por um `component-floating-label` -- elimina a
 * divergência de "dois renderizadores pro mesmo pino" pela raiz, igual à unificação já feita pro
 * `other.package` antigo (`.spec` seção 21.5). Sem isto, a cena de autoria nunca mostrava a foto/cor
 * de fundo declarada (bug real: um subcircuito com `symbol.background` de imagem real, ex.
 * `esp32_devkitc_v4.lssubcircuit`, aparecia sem nenhum corpo -- só os pinos soltos). */
function renderSymbolCanvasBackground(canvasContent: HTMLElement): void {
  if (subcircuitEditorMode === "hmi") {
    const page = hmiPageForEditing();
    if (!page) return;
    const el = document.createElement("div");
    el.className = "component--symbol-canvas-background hmi-page-canvas-background";
    el.style.cssText = `position:absolute;left:0;top:0;width:${page.width}px;height:${page.height}px;background:#303840;border:1px solid #6a737b;box-sizing:border-box;pointer-events:none;`;
    canvasContent.insertBefore(el, canvasContent.firstChild);
    return;
  }
  const canvas = subcircuitEditorMode === "symbol" ? state.symbolCanvas : subcircuitEditorMode === "icon" ? state.iconCanvas : undefined;
  if (!canvas) return;
  const pins = subcircuitEditorMode === "symbol" ? compileLiveSymbolPins(activeSceneComponents()) : [];
  const { svg, box, offsetX, offsetY, scaleX, scaleY } = livePackagePreviewSymbolSvg({ width: canvas.width, height: canvas.height, border: canvas.border, background: canvas.background, pins });
  const el = document.createElement("div");
  el.className = "component--symbol-canvas-background";
  el.style.position = "absolute";
  // `resolvePackageLayout` desloca tudo que desenha (`offsetX/offsetY`) pra caber leads/rótulos que
  // protrudem além de `0..width`/`0..height` -- correto pra um dispositivo isolado (auto-contido), mas
  // aqui o MESMO `symbol.pin` também existe como componente de cena de verdade em `component.x/y`, SEM
  // esse deslocamento (arrasto/seleção/hit-test dele usam coordenada nativa direta). Sem compensar
  // aqui, o pino/rótulo DESENHADO (fundo consolidado) ficava deslocado de sua própria caixa de
  // seleção/arrasto invisível por exatamente `offsetX/offsetY` -- bug real relatado (pino "pra fora"
  // da caixa tracejada, rótulo "3V3" não centralizado nela). Desloca o `<div>` pelo NEGATIVO do offset
  // pra cancelar -- `nativeX=0` volta a cair em `left:0px`, igual a qualquer outro elemento da cena.
  el.style.left = `${-offsetX * scaleX}px`;
  el.style.top = `${-offsetY * scaleY}px`;
  el.style.width = `${box.width}px`;
  el.style.height = `${box.height}px`;
  el.style.pointerEvents = "none";
  const svgEl = document.createElementNS(SVG_NS, "svg");
  svgEl.setAttribute("viewBox", `0 0 ${box.width} ${box.height}`);
  svgEl.setAttribute("width", `${box.width}`);
  svgEl.setAttribute("height", `${box.height}`);
  svgEl.innerHTML = svg;
  el.appendChild(svgEl);
  canvasContent.insertBefore(el, canvasContent.firstChild);
}

function renderHmiNavigationControls(canvasContent: HTMLElement): void {
  if (subcircuitEditorMode !== "hmi") return;
  const page = hmiPageForEditing();
  const application = state.hmiApplication;
  if (!page || !application) return;
  for (const item of page.navigation ?? []) {
    const target = application.pages.find((candidate) => candidate.id === item.targetPageId);
    if (!target) continue;
    const button = document.createElement("button");
    button.type = "button";
    button.className = "hmi-page-navigation-control";
    button.textContent = item.label;
    button.title = target.name;
    button.setAttribute("aria-label", `${item.label}: ${target.name}`);
    button.style.left = `${item.visual.x}px`;
    button.style.top = `${item.visual.y}px`;
    button.style.width = `${item.visual.width}px`;
    button.style.height = `${item.visual.height}px`;
    let moved = false;
    button.addEventListener("click", (event) => {
      event.preventDefault();
      event.stopPropagation();
      if (moved) return;
      navigateHmiPage(item.targetPageId);
    });
    button.addEventListener("contextmenu", (event) => { event.preventDefault(); event.stopPropagation(); });
    button.addEventListener("pointerdown", (event) => {
      if (hmiPresentationMode || event.button !== 0) return;
      event.preventDefault();
      event.stopPropagation();
      const canvas = document.querySelector<HTMLElement>(".canvas");
      if (!canvas) return;
      const start = eventToCanvasPoint(event, canvas);
      const startX = item.visual.x;
      const startY = item.visual.y;
      button.setPointerCapture(event.pointerId);
      const move = (moveEvent: PointerEvent): void => {
        const point = eventToCanvasPoint(moveEvent, canvas);
        const dx = point.x - start.x;
        const dy = point.y - start.y;
        if (Math.hypot(dx, dy) > 3) moved = true;
        if (!moved) return;
        const x = Math.max(0, Math.min(page.width - item.visual.width, startX + dx));
        const y = Math.max(0, Math.min(page.height - item.visual.height, startY + dy));
        button.style.left = `${x}px`;
        button.style.top = `${y}px`;
      };
      const finish = (): void => {
        button.removeEventListener("pointermove", move);
        button.removeEventListener("pointerup", finish);
        button.removeEventListener("pointercancel", finish);
        if (!moved) return;
        const x = Number.parseFloat(button.style.left);
        const y = Number.parseFloat(button.style.top);
        commitHmiSceneToPage();
        state = { ...state, hmiApplication: { ...state.hmiApplication!, pages: state.hmiApplication!.pages.map((entry) =>
          entry.id === page.id ? { ...entry, navigation: entry.navigation?.map((nav) => nav.id === item.id
            ? { ...nav, visual: { ...nav.visual, x, y } } : nav) } : entry) } };
        persistState();
        render();
      };
      button.addEventListener("pointermove", move);
      button.addEventListener("pointerup", finish, { once: true });
      button.addEventListener("pointercancel", finish, { once: true });
    });
    canvasContent.appendChild(button);
  }
}

// ── Painel Visual (Tela HMI) ─────────────────────────────────────────────────────────────────────

/** Sessão + janela vindas do Host (depois de todo `init`, inclusive quando o VS Code recriou a Webview
 * ao trocar de janela). As quatro dimensões são independentes (docs/61 §5): edição/operação,
 * acoplada/flutuante, normal/maximizada/tela cheia e contexto HMI/Laboratório. */
function applyVisualState(session: VisualSession, windowInfo: VisualWindowInfo, history: { canUndo: boolean; canRedo: boolean }): void {
  const firstState = !visualStateReceived;
  visualStateReceived = true;
  const windowChanged = windowInfo.window !== visualWindowInfo.window || windowInfo.docking !== visualWindowInfo.docking;
  const contextChanged = session.context !== visualContext;
  visualWindowInfo = windowInfo;
  visualHistory = history;
  visualContext = session.context;
  if (typeof session.labPresentation === "boolean" && session.labPresentation !== labPresentation) setLabPresentation(session.labPresentation, false);
  let pageChanged = false;
  if (session.pageId && session.pageId !== selectedHmiPageId && state.hmiApplication?.pages.some((page) => page.id === session.pageId)) {
    commitHmiSceneToPage();
    selectedHmiPageId = session.pageId;
    hmiSceneCache = undefined;
    pageChanged = true;
  }
  const presentation = !session.editing;
  const modeChanged = presentation !== hmiPresentationMode;
  if (modeChanged) {
    if (presentation) { cancelActiveTool(); clearSelection(); }
    hmiPresentationMode = presentation;
  }
  document.body.classList.toggle("visual-context-lab", visualContext === "lab");
  document.body.classList.toggle("visual-operate", hmiPresentationMode);
  document.body.classList.toggle("visual-fullscreen", visualWindowInfo.window === "fullscreen");
  document.body.classList.toggle("visual-undocked", visualWindowInfo.docking === "undocked");
  // Estado observável (testes e diagnóstico): o que o Host disse por último sobre esta tela.
  Object.assign(document.body.dataset, {
    visualDocking: visualWindowInfo.docking, visualWindow: visualWindowInfo.window, visualContext,
    visualCanUndock: String(visualWindowInfo.canUndock), visualCanFullscreen: String(visualWindowInfo.canFullscreen),
    visualCanUndo: String(visualHistory.canUndo), visualCanRedo: String(visualHistory.canRedo),
  });
  if (!isInteractiveGestureInProgress()) render();
  const keepStoredViewport = firstState && !hmiPresentationMode && Boolean(session.viewport);
  if (!keepStoredViewport && (firstState || pageChanged || windowChanged || contextChanged || modeChanged)) zoomToFitAllDeferred();
}

function setVisualEditing(editing: boolean): void {
  if (!visualRole) return;
  hideContextMenu();
  if (editing === !hmiPresentationMode) return;
  if (!editing) commitHmiSceneToPage();
  setHmiPresentationMode(!editing);
  document.body.classList.toggle("visual-operate", hmiPresentationMode);
}

/** Itens de janela/modo do menu de contexto, por estado (docs/61 §9): o que não se aplica não aparece. */
function visualRoleMenuItems(): ContextMenuItem[] {
  if (!visualRole) return [];
  const pt = currentLocale() === "pt-BR";
  const items: ContextMenuItem[] = [];
  items.push(hmiPresentationMode
    ? { label: pt ? "Entrar em modo de edição" : "Enter Edit Mode", onClick: () => setVisualEditing(true) }
    : { label: pt ? "Sair do modo de edição" : "Exit Edit Mode", onClick: () => setVisualEditing(false) });
  items.push({ kind: "separator" });
  if (visualWindowInfo.docking === "docked" && visualWindowInfo.canUndock) {
    items.push({ label: pt ? "Desacoplar janela" : "Undock Window", onClick: () => requestVisualWindow("undock") });
  }
  if (visualWindowInfo.docking === "undocked" && visualWindowInfo.window !== "fullscreen") {
    items.push({ label: pt ? "Acoplar ao VS Code" : "Dock Window", onClick: () => requestVisualWindow("dock") });
  }
  if (visualWindowInfo.canFullscreen) {
    items.push(visualWindowInfo.window === "fullscreen"
      ? { label: pt ? "Sair da tela cheia" : "Exit Full Screen", shortcut: "Esc", onClick: () => requestVisualWindow("exitFullscreen") }
      : { label: pt ? "Tela cheia" : "Enter Full Screen", shortcut: "F11", onClick: () => requestVisualWindow("fullscreen") });
  }
  items.push({
    label: visualContext === "lab"
      ? (pt ? "Contexto: HMI" : "Context: HMI")
      : (pt ? "Contexto: Laboratório de Cálculo" : "Context: Calculus Lab"),
    onClick: () => requestVisualWindow("toggleContext"),
  });
  const app = state.hmiApplication;
  if (hmiPresentationMode && app && app.pages.length > 1) {
    items.push({ kind: "separator" });
    for (const page of app.pages) {
      items.push({ label: `${pt ? "Ir para" : "Go to"} ${page.name}`, checked: page.id === hmiPageForEditing()?.id, onClick: () => navigateHmiPage(page.id) });
    }
  }
  return items;
}

/** Botão de tela cheia no canto superior direito (docs/61 §7), visível em edição e em operação. */
let visualCornerControls: HTMLElement | undefined;
function renderVisualCornerControls(): void {
  if (!visualRole) return;
  if (!visualCornerControls) {
    visualCornerControls = document.createElement("div");
    visualCornerControls.className = "visual-corner-controls";
    document.body.appendChild(visualCornerControls);
  }
  const pt = currentLocale() === "pt-BR";
  visualCornerControls.replaceChildren();
  if (!visualWindowInfo.canFullscreen) return;
  const fullscreen = visualWindowInfo.window === "fullscreen";
  const button = document.createElement("button");
  button.type = "button";
  button.className = `visual-corner-button visual-corner-button--${fullscreen ? "exit" : "enter"}`;
  button.title = fullscreen ? (pt ? "Sair da tela cheia (Esc)" : "Exit full screen (Esc)") : (pt ? "Tela cheia" : "Full screen");
  button.setAttribute("aria-label", button.title);
  button.innerHTML = fullscreen
    ? '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M9 4v5H4M15 4v5h5M9 20v-5H4M15 20v-5h5"/></svg>'
    : '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5"/></svg>';
  button.addEventListener("click", () => requestVisualWindow(fullscreen ? "exitFullscreen" : "fullscreen"));
  visualCornerControls.appendChild(button);
}

/** Barra do Painel Visual: arquivo, simulação, edição da tela (só em edição), modo, janela e vista. */
function renderVisualAppBar(): HTMLElement {
  if (visualContext === "lab" && hmiPresentationMode) return renderLabShellHeader();
  const pt = currentLocale() === "pt-BR";
  const bar = document.createElement("div");
  bar.className = "appbar appbar--visual";
  const editing = !hmiPresentationMode;

  const fileGroup = document.createElement("div");
  fileGroup.className = "appbar__group";
  fileGroup.append(renderToolbarButton("save", t("saveProject"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestSaveProject" })));

  const simGroup = document.createElement("div");
  simGroup.className = "appbar__group";
  const simulationControls = simulationControlModel(simulationStatus);
  simGroup.append(
    renderToolbarButton(simulationControls.primaryIcon, t(simulationControls.primaryLabelKey), () => send({
      version: WEBVIEW_MESSAGE_VERSION,
      type: simulationControls.primaryAction === "run" ? "requestRunSimulation" : "requestPauseSimulation",
    })),
    renderToolbarButton("stop", t("stopSimulation"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestStopSimulation" }), simulationControls.stopDisabled),
  );

  const pageGroup = document.createElement("div");
  pageGroup.className = "appbar__group";
  const app = state.hmiApplication;
  const activePage = hmiPageForEditing();
  if (app && app.pages.length > 1) {
    const pageSelect = document.createElement("select");
    pageSelect.className = "appbar__subcircuit-mode-select";
    pageSelect.title = pt ? "Página" : "Page";
    for (const page of app.pages) {
      const option = document.createElement("option");
      option.value = page.id;
      option.textContent = page.name;
      option.selected = page.id === activePage?.id;
      pageSelect.appendChild(option);
    }
    pageSelect.addEventListener("change", () => navigateHmiPage(pageSelect.value));
    pageGroup.appendChild(pageSelect);
  } else if (activePage) {
    const pageName = document.createElement("span");
    pageName.className = "appbar__hmi-page-name";
    pageName.textContent = activePage.name;
    pageGroup.appendChild(pageName);
  }

  const editGroup = document.createElement("div");
  editGroup.className = "appbar__group";
  if (editing) {
    editGroup.append(
      renderToolbarButton("createHmiPage", pt ? "Nova página" : "New page", () => void createHmiPageFromSelection()),
      renderToolbarButton("properties", pt ? "Renomear página" : "Rename page", () => void renameHmiPage()),
      renderToolbarButton("save", pt ? "Definir página inicial" : "Set start page", () => setHmiStartPage()),
      renderToolbarButton("forward", pt ? "Adicionar atalho de navegação" : "Add navigation shortcut", () => void addHmiPageNavigation()),
      renderToolbarButton("properties", pt ? "Definir dimensões da página" : "Set page dimensions", () => void setHmiPageDimensions()),
      renderToolbarButton("properties", pt ? "Configurar indicação STALE" : "Configure STALE indication", () => void setHmiStaleTimeout()),
      renderToolbarButton("properties", pt ? "Verificar HMI" : "Verify HMI", () => verifyHmiDesign()),
      renderToolbarButton("delete", pt ? "Excluir página" : "Delete page", () => deleteHmiPage(), (app?.pages.length ?? 0) <= 1),
      renderToolbarButton("properties", t("componentProperties"), () => openSelectedProperties(), !getSelectedComponent()),
      renderToolbarButton("delete", t("deleteSelectedComponent"), () => deleteSelectedItems(), state.selectedComponentIds.length === 0),
    );
    const labPage = document.createElement("select");
    labPage.className = "appbar__subcircuit-mode-select visual-lab-page-select";
    labPage.title = pt ? "Inserir uma página com uma atividade do Laboratório de Cálculo" : "Insert a page with a Calculus Lab activity";
    const placeholder = document.createElement("option");
    placeholder.value = "";
    placeholder.textContent = pt ? "+ Página do Laboratório…" : "+ Calculus Lab page…";
    labPage.appendChild(placeholder);
    for (const [kind, label] of Object.entries(ACTIVITY_KIND_LABEL)) {
      const option = document.createElement("option");
      option.value = kind;
      option.textContent = label;
      labPage.appendChild(option);
    }
    labPage.addEventListener("change", () => {
      const kind = labPage.value as LabActivityKind;
      labPage.value = "";
      if (kind) addLabActivityPage(kind);
    });
    editGroup.appendChild(labPage);
  }

  const modeGroup = document.createElement("div");
  modeGroup.className = "appbar__group";
  modeGroup.appendChild(renderToolbarButton(editing ? "start" : "properties",
    editing ? (pt ? "Sair do modo de edição (operar)" : "Exit edit mode (operate)") : (pt ? "Entrar em modo de edição" : "Enter edit mode"),
    () => setVisualEditing(!editing), false, editing ? (pt ? "Operar" : "Operate") : (pt ? "Editar" : "Edit")));

  const windowGroup = document.createElement("div");
  windowGroup.className = "appbar__group";
  if (visualWindowInfo.canUndock) {
    windowGroup.appendChild(visualWindowInfo.docking === "docked"
      ? renderToolbarButton("forward", pt ? "Desacoplar janela" : "Undock window", () => requestVisualWindow("undock"), false, pt ? "Desacoplar" : "Undock")
      : renderToolbarButton("back", pt ? "Acoplar ao VS Code" : "Dock window", () => requestVisualWindow("dock"), visualWindowInfo.window === "fullscreen", pt ? "Acoplar" : "Dock"));
  }
  const contextLabel = visualContext === "lab" ? (pt ? "Laboratório" : "Lab") : "HMI";
  windowGroup.appendChild(renderToolbarButton("properties", pt ? "Alternar contexto HMI / Laboratório de Cálculo" : "Toggle HMI / Calculus Lab context", () => requestVisualWindow("toggleContext"), false, contextLabel));

  const viewGroup = document.createElement("div");
  viewGroup.className = "appbar__group";
  viewGroup.append(
    renderToolbarButton("zoomFitAll", t("zoomFitAll"), () => zoomToFitAll()),
    renderToolbarButton("zoomReset", t("zoomReset"), () => zoomReset(), hmiPresentationMode),
  );

  const meta = document.createElement("div");
  meta.className = "appbar__meta";
  const title = document.createElement("div");
  title.className = "appbar__selection";
  title.textContent = activityEditingId
    ? (pt ? "Editando a atividade (modo professor) — clique fora dela para voltar à página" : "Editing the activity (teacher mode) — click outside it to return to the page")
    : visualRole?.faceplate
      ? `Faceplate · ${visualRole.faceplate.instanceLabel}`
      : (state.hmiApplication as VisualDocument | undefined)?.title ?? visualRole?.title ?? "";
  const status = document.createElement("div");
  status.className = `appbar__status appbar__status--${simulationStatus}`;
  status.textContent = visualWindowInfo.projectSimulationSuspended
    ? (pt ? "Simulação do projeto suspensa (modelo interno em edição)" : "Project simulation suspended (internal model being edited)")
    : simulationStatus === "running" ? t("running") : simulationStatus === "paused" ? t("paused") : t("stopped");
  const rateLabel = document.createElement("span");
  rateLabel.className = "appbar__status-rate";
  rateLabel.textContent = simulationRateText();
  status.appendChild(rateLabel);
  meta.append(title, status);

  bar.append(fileGroup, simGroup, pageGroup, editGroup, modeGroup, windowGroup, viewGroup, meta);
  return bar;
}


/** Botão "Tela HMI" no esquemático (docs/62 §5): abrir em cada estado de janela, renomear, duplicar. */
function hmiScreenButtonMenuItems(component: WebviewComponentModel, isGroup: boolean): ContextMenuItem[] {
  if (!isGroup && !visualRole && component.typeId === HMI_3D_SCREEN_TYPE_ID) {
    return [{ label: currentLocale() === "en" ? "Open 3D screen" : "Abrir tela 3D", onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenHmi3d", componentId: component.id }) }, { kind: "separator" }];
  }
  if (isGroup || visualRole || component.typeId !== HMI_SCREEN_TYPE_ID) return [];
  const pt = currentLocale() === "pt-BR";
  const open = (mode: "docked" | "floating" | "fullscreen") => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenVisualScreen", componentId: component.id, mode });
  return [
    { label: pt ? "Abrir tela" : "Open screen", onClick: () => open("docked") },
    { label: pt ? "Abrir em janela flutuante" : "Open in floating window", onClick: () => open("floating") },
    { label: pt ? "Abrir em tela cheia" : "Open in full screen", onClick: () => open("fullscreen") },
    { kind: "separator" },
    { label: pt ? "Renomear tela…" : "Rename screen…", onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestScreenAction", componentId: component.id, action: "rename" }) },
    { label: pt ? "Duplicar tela" : "Duplicate screen", onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestScreenAction", componentId: component.id, action: "duplicate" }) },
    { kind: "separator" },
  ];
}

let lastScreenButtonTap: { componentId: string; time: number } | undefined;

/** Botão "Tela HMI": duplo clique abre a tela; com a simulação rodando, um clique basta. Detectado no
 * `pointerup` (não em `click`/`dblclick`): o `render()` do fim do gesto reanexa o elemento e o
 * Chromium descarta o `click` seguinte quando o alvo do `mousedown` sai do DOM. */
function noteScreenButtonTap(component: WebviewComponentModel): void {
  if (visualRole && component.typeId === MATH_ACTIVITY_TYPE_ID && !hmiPresentationMode) {
    const now = performance.now();
    if (lastScreenButtonTap?.componentId === component.id && now - lastScreenButtonTap.time <= 500) {
      lastScreenButtonTap = undefined;
      enterActivityEditing(component.id);
    } else {
      lastScreenButtonTap = { componentId: component.id, time: now };
    }
    return;
  }
  if (!visualRole && component.typeId === HMI_3D_SCREEN_TYPE_ID) {
    const now = performance.now();
    const second = lastScreenButtonTap?.componentId === component.id && now - lastScreenButtonTap.time <= 500;
    if (second || simulationStatus === "running") {
      lastScreenButtonTap = undefined;
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenHmi3d", componentId: component.id });
    } else lastScreenButtonTap = { componentId: component.id, time: now };
    return;
  }
  if (visualRole || component.typeId !== HMI_SCREEN_TYPE_ID) return;
  const now = performance.now();
  const second = lastScreenButtonTap?.componentId === component.id && now - lastScreenButtonTap.time <= 500;
  if (second || simulationStatus === "running") {
    lastScreenButtonTap = undefined;
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenVisualScreen", componentId: component.id, mode: "auto" });
    return;
  }
  lastScreenButtonTap = { componentId: component.id, time: now };
}

/** Id opaco e único de uma tela nova (o Host cria o documento ao ver um `screenId` desconhecido). */
function newScreenUid(): string {
  return `tela-${Date.now().toString(36)}${Math.random().toString(36).slice(2, 6)}`;
}

if (visualRole) {
  // F11 e Esc com o foco na tela: a Webview não depende do repasse de atalhos ao workbench.
  window.addEventListener("keydown", (event) => {
    if (event.key === "F11") {
      event.preventDefault();
      event.stopPropagation();
      requestVisualWindow(visualWindowInfo.window === "fullscreen" ? "exitFullscreen" : "fullscreen");
      return;
    }
    // Esc em tela cheia: primeiro cancela a ferramenta armada; sem ferramenta, sai da tela cheia (edição ou operação).
    if (event.key === "Escape" && visualWindowInfo.window === "fullscreen" && !placingTypeId && !state.pendingConnection) {
      event.preventDefault();
      requestVisualWindow("exitFullscreen");
    }
  }, { capture: true });
  window.addEventListener("resize", () => scheduleOperationFit());
}

/** Operação: a página volta a caber quando o CANVAS muda de tamanho -- janela, mas também o cabeçalho do
 * Laboratório (abas, barra de rolagem) ou a barra do VS Code, que mudam a área sem evento `resize`. */
let operationFitFrame = 0;
let observedCanvas: HTMLElement | undefined;
const canvasResizeObserver = typeof ResizeObserver === "function" ? new ResizeObserver(() => scheduleOperationFit()) : undefined;
function scheduleOperationFit(): void {
  if (!hmiPresentationMode || !visualRole) return;
  cancelAnimationFrame(operationFitFrame);
  operationFitFrame = requestAnimationFrame(() => fitHmiPageForPresentation());
}
function observeCanvasForOperationFit(): void {
  if (!visualRole || !canvasElement || observedCanvas === canvasElement || !canvasResizeObserver) return;
  if (observedCanvas) canvasResizeObserver.unobserve(observedCanvas);
  observedCanvas = canvasElement;
  canvasResizeObserver.observe(canvasElement);
}

// ── Elementos matemáticos de tela (docs/62 §6) ───────────────────────────────────────────────────

/** Parâmetros da página atual: autorados na edição; na operação, os que o operador mexeu. */
function currentMathScope(): Record<string, number> {
  const session = hmiPresentationMode ? mathParameterValuesByPage.get(selectedHmiPageId ?? "") ?? {} : {};
  return mathScopeOf(subcircuitEditorMode === "hmi" ? activeSceneComponents() : state.components, session);
}

function mathRuntimeProperties(component: WebviewComponentModel): Record<string, unknown> {
  const properties: Record<string, unknown> = { ...component.properties, __math_scope: currentMathScope() };
  if (component.typeId === MATH_PARAMETER_TYPE_ID && hmiPresentationMode) {
    const name = typeof component.properties.name === "string" ? component.properties.name : "";
    const value = mathParameterValuesByPage.get(selectedHmiPageId ?? "")?.[name];
    if (typeof value === "number") properties.__math_value = value;
  }
  if (component.typeId === MATH_TREND_TYPE_ID) {
    Object.assign(properties, graphicalRuntimeProperties(component.properties, readoutForBinding, readoutTransportStatus, hmiTelemetryStale, readoutSampleTimestampNs));
    properties.__math_samples = trendSamplesByElement.get(component.id) ?? [];
  }
  if (LAB_WIDGET_TYPE_IDS.includes(component.typeId) || showsPlant(component)) Object.assign(properties, labWidgetRuntimeProperties(component));
  return properties;
}

// ── Plantas do Laboratório nos elementos de tela (docs/65 §3.9) ─────────────────────────────────

/** Série gravada e parâmetros correntes de uma planta (a MESMA gravação das atividades, no Host). */
interface PlantFeed { buffer: SeriesBuffer; parameters: Record<string, number>; error?: string }
const plantFeeds = new Map<string, PlantFeed>();
/** Plantas assinadas pela vista (`undefined`: nenhuma ainda -- o primeiro pedido vai com `fresh`). */
let subscribedPlantFeeds: string | undefined;
/** Cursor, a e b de cada gráfico de série na operação (não vão para o documento). */
const chartStateByElement = new Map<string, ChartState>();
/** Valor do slider de parâmetro da planta enquanto é arrastado (até a planta confirmar). */
const plantParameterDrag = new Map<string, number>();
const plantParameterErrors = new Map<string, { reason: string; until: number }>();
let activePlantDrag: string | undefined;
let plantRepaintFrame = 0;
const plantRepaintIds = new Set<string>();

function plantComponentIdOf(component: { properties: Record<string, unknown> }): string {
  const value = component.properties.plantComponentId;
  return typeof value === "string" ? value.trim() : "";
}

/** Elemento matemático ligado a uma planta (o mesmo critério do Host em `labExperiments.ts`; a atividade tem o seu experimento). */
function showsPlant(component: { typeId: string; properties: Record<string, unknown> }): boolean {
  return component.typeId.startsWith("graphics.math.") && component.typeId !== MATH_ACTIVITY_TYPE_ID && plantComponentIdOf(component) !== "";
}

/** Tipo de planta do Laboratório que o componente do projeto é (`typeId` ou origem do subsistema interno). */
function plantKindOf(componentId: string): string | undefined {
  const component = state.components.find((candidate) => candidate.id === componentId);
  if (!component) return undefined;
  const origin = (state.subsystems ?? []).find((definition) => definition.typeId === component.typeId)?.origin?.typeId;
  return Object.values(PLANTS).find((spec) => spec.typeId === component.typeId || spec.typeId === origin)?.kind;
}

function plantFeedFor(componentId: string): PlantFeed {
  let feed = plantFeeds.get(componentId);
  if (!feed) {
    feed = { buffer: new SeriesBuffer(true), parameters: {} };
    plantFeeds.set(componentId, feed);
  }
  return feed;
}

function labWidgetRuntimeProperties(component: WebviewComponentModel): Record<string, unknown> {
  const runtime: Record<string, unknown> = { __sim_status: simulationStatus };
  const plantId = plantComponentIdOf(component);
  if (plantId) {
    const feed = plantFeeds.get(plantId);
    runtime.__plant_buffer = feed?.buffer;
    runtime.__plant_params = feed?.parameters ?? {};
    if (feed?.error) runtime.__plant_error = feed.error;
    runtime.__plant_kind = plantKindOf(plantId);
  } else if (component.typeId === MATH_PROCESS_TANK_TYPE_ID) {
    Object.assign(runtime, graphicalRuntimeProperties(component.properties, readoutForBinding, readoutTransportStatus, hmiTelemetryStale, readoutSampleTimestampNs));
  }
  const chart = chartStateByElement.get(component.id);
  if (chart) runtime.__chart_state = chart;
  const drag = plantParameterDrag.get(component.id);
  if (drag !== undefined) runtime.__param_drag = drag;
  const error = plantParameterErrors.get(component.id);
  if (error && error.until > Date.now()) runtime.__param_error = error.reason;
  return runtime;
}

/** Plantas que a página mostra: a vista assina no Host (uma vez por conjunto; ao nascer, tudo de novo). */
function syncPlantFeeds(): void {
  if (!visualRole) return;
  const ids = subcircuitEditorMode === "hmi"
    ? [...new Set(activeSceneComponents().filter(showsPlant).map(plantComponentIdOf))].sort()
    : [];
  const key = ids.join("\n");
  if (key === subscribedPlantFeeds) return;
  const fresh = subscribedPlantFeeds === undefined;
  subscribedPlantFeeds = key;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "subscribePlantFeeds", documentId: visualRole.documentId, componentIds: ids, fresh });
}

/** Redesenha (uma vez por quadro) só os elementos que mostram estas plantas. */
function schedulePlantRepaint(componentId: string): void {
  plantRepaintIds.add(componentId);
  if (plantRepaintFrame) return;
  plantRepaintFrame = requestAnimationFrame(() => {
    plantRepaintFrame = 0;
    const ids = new Set(plantRepaintIds);
    plantRepaintIds.clear();
    if (subcircuitEditorMode !== "hmi") return;
    for (const component of activeSceneComponents()) {
      if (!showsPlant(component) || !ids.has(plantComponentIdOf(component))) continue;
      const element = componentElementsById.get(component.id);
      if (element) updateComponentElement(element, component, true);
    }
  });
}

/** Operação: cursor/a/b do gráfico, slider do parâmetro da planta, botões da simulação. */
function attachLabWidgetInteraction(el: HTMLElement, liveComponent: () => WebviewComponentModel | undefined): void {
  if (!INTERACTIVE_LAB_WIDGET_TYPE_IDS.includes(el.dataset.typeId ?? "")) return;
  el.addEventListener("pointerdown", (event) => {
    if (!hmiPresentationMode || event.button !== 0) return;
    const component = liveComponent();
    if (!component) return;
    event.preventDefault();
    event.stopImmediatePropagation();
    const box = componentBox(component.typeId, component.properties);
    const local = (pointer: PointerEvent): { x: number; y: number } => {
      const rect = el.getBoundingClientRect();
      return { x: ((pointer.clientX - rect.left) / Math.max(1, rect.width)) * box.width, y: ((pointer.clientY - rect.top) / Math.max(1, rect.height)) * box.height };
    };
    const repaint = (): void => {
      const live = liveComponent();
      const element = componentElementsById.get(component.id);
      if (live && element) updateComponentElement(element, live);
    };
    if (component.typeId === MATH_SIM_CONTROLS_TYPE_ID) {
      const { x, y } = local(event);
      const hit = (Object.entries(simControlsLayout(box)) as Array<[SimCommand, { x: number; y: number; w: number; h: number }]>)
        .find(([, rect]) => x >= rect.x && x <= rect.x + rect.w && y >= rect.y && y <= rect.y + rect.h)?.[0];
      if (hit === "run") send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRunSimulation" });
      else if (hit === "pause") send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestPauseSimulation" });
      else if (hit === "restart") send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestStopSimulation" });
      return;
    }
    const plantId = plantComponentIdOf(component);
    let apply: (x: number) => void;
    let finishGesture = (): void => undefined;
    if (component.typeId === MATH_SERIES_CHART_TYPE_ID) {
      const buffer = plantFeeds.get(plantId)?.buffer;
      if (!buffer || buffer.length < 2) return;
      const frame = seriesChartFrame(component.properties, box, buffer, chartStateByElement.get(component.id) ?? {});
      const X = (t: number): number => frame.area.L + ((t - frame.t0) / (frame.t1 - frame.t0)) * frame.area.W;
      const showsInterval = ["showRiemann", "showSecant", "showArea"].some((key) => component.properties[key] === true);
      const startX = local(event).x;
      // Perto de uma alça (a, b) arrasta a alça; senão, o cursor.
      const target: "cursor" | "a" | "b" = showsInterval && Math.abs(startX - X(frame.a)) < 14 ? "a" : showsInterval && Math.abs(startX - X(frame.b)) < 14 ? "b" : "cursor";
      apply = (x) => {
        const now = buffer.now;
        const t = Math.min(now, Math.max(0, frame.t0 + ((x - frame.area.L) / frame.area.W) * (frame.t1 - frame.t0)));
        const next: ChartState = { ...(chartStateByElement.get(component.id) ?? {}) };
        // Cursor encostado no presente volta a acompanhar a execução.
        if (target === "cursor") next.cursor = now - t < (frame.t1 - frame.t0) * 0.01 ? -1 : t;
        else next[target] = t;
        chartStateByElement.set(component.id, next);
        repaint();
      };
    } else {
      const spec = plantParameterSpec({ ...component.properties, __plant_kind: plantKindOf(plantId) });
      if (!plantId || !spec || !visualRole) return;
      if (spec.policy === "stop-required" && simulationStatus !== "stopped") return;
      const track = sliderTrack(box);
      let lastSent = 0;
      const sendValue = (value: number): void => {
        lastSent = performance.now();
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestPlantParameter", documentId: visualRole!.documentId, componentId: plantId, parameterId: spec.id, value });
      };
      activePlantDrag = component.id;
      plantParameterErrors.delete(component.id);
      apply = (x) => {
        const value = plantParameterValueAt(spec, (x - track.x0) / Math.max(1, track.x1 - track.x0));
        if (plantParameterDrag.get(component.id) === value) return;
        plantParameterDrag.set(component.id, value);
        repaint();
        // Ao vivo, sem inundar o Core: no máximo ~8 por segundo durante o arrasto; o valor final vai ao soltar.
        if (performance.now() - lastSent > 120) sendValue(value);
      };
      finishGesture = () => {
        activePlantDrag = undefined;
        const value = plantParameterDrag.get(component.id);
        if (value !== undefined) sendValue(value);
      };
    }
    apply(local(event).x);
    el.setPointerCapture(event.pointerId);
    const move = (moveEvent: PointerEvent): void => apply(local(moveEvent).x);
    const finish = (): void => {
      el.removeEventListener("pointermove", move);
      el.removeEventListener("pointerup", finish);
      el.removeEventListener("pointercancel", finish);
      finishGesture();
    };
    el.addEventListener("pointermove", move);
    el.addEventListener("pointerup", finish);
    el.addEventListener("pointercancel", finish);
  }, { capture: true });
}

/** Uma amostra por quadro de telemetria para cada tendência da página, na janela configurada. */
function recordMathTrendSamples(instancePaths = false): void {
  if (subcircuitEditorMode !== "hmi") return;
  const now = performance.now() / 1000;
  for (const component of activeSceneComponents()) {
    if (component.typeId !== MATH_TREND_TYPE_ID || bindsInstancePath(component) !== instancePaths) continue;
    const runtime = graphicalRuntimeProperties(component.properties, readoutForBinding, readoutTransportStatus, hmiTelemetryStale, readoutSampleTimestampNs);
    if (runtime.__g_bind !== "bound") continue;
    const samples = trendSamplesByElement.get(component.id) ?? [];
    samples.push([now, runtime.__g_value]);
    const windowSeconds = Math.max(1, Number(component.properties.windowSeconds) || 30);
    while (samples.length > 0 && samples[0]![0] < now - windowSeconds * 1.5) samples.shift();
    if (samples.length > 20000) samples.splice(0, samples.length - 20000);
    trendSamplesByElement.set(component.id, samples);
  }
}

function repaintMathWidgets(): void {
  const started = performance.now();
  for (const component of subcircuitEditorMode === "hmi" ? activeSceneComponents() : state.components) {
    if (!isMathWidgetTypeId(component.typeId)) continue;
    const element = componentElementsById.get(component.id);
    if (element) updateComponentElement(element, component, true);
  }
  if (visualStats.mathRepaintMs.length < 500) visualStats.mathRepaintMs.push(performance.now() - started);
}

function setMathParameter(name: string, value: number): void {
  if (!isParameterName(name)) return;
  const pageId = selectedHmiPageId ?? "";
  const values = mathParameterValuesByPage.get(pageId) ?? {};
  if (values[name] === value) return;
  mathParameterValuesByPage.set(pageId, { ...values, [name]: value });
  repaintMathWidgets();
}

/** Slider de parâmetro na operação: clicar/arrastar no trilho muda o valor da página (nada vai ao Host). */
function attachMathParameterInteraction(el: HTMLElement, liveComponent: () => WebviewComponentModel | undefined): void {
  if (el.dataset.typeId !== MATH_PARAMETER_TYPE_ID) return;
  el.addEventListener("pointerdown", (event) => {
    if (!hmiPresentationMode || event.button !== 0) return;
    const component = liveComponent();
    if (!component) return;
    event.preventDefault();
    event.stopImmediatePropagation();
    const name = typeof component.properties.name === "string" ? component.properties.name : "";
    const apply = (clientX: number): void => {
      const rect = el.getBoundingClientRect();
      const box = componentBox(component.typeId, component.properties);
      const track = parameterTrack(box);
      const localX = ((clientX - rect.left) / Math.max(1, rect.width)) * box.width;
      setMathParameter(name, parameterValueAt(component.properties, (localX - track.x0) / Math.max(1, track.x1 - track.x0)));
    };
    apply(event.clientX);
    el.setPointerCapture(event.pointerId);
    const move = (moveEvent: PointerEvent): void => apply(moveEvent.clientX);
    const finish = (): void => {
      el.removeEventListener("pointermove", move);
      el.removeEventListener("pointerup", finish);
      el.removeEventListener("pointercancel", finish);
    };
    el.addEventListener("pointermove", move);
    el.addEventListener("pointerup", finish);
    el.addEventListener("pointercancel", finish);
  }, { capture: true });
}

/** "+ Página do Laboratório" (docs/62 §6.3): tanque, primeira ordem e sensor vêm como página COMPOSTA de
 * elementos (docs/65 §3.9), ligada à planta desse tipo no projeto; os demais, como a atividade-modelo. */
function addLabActivityPage(kind: LabActivityKind): void {
  const app = state.hmiApplication;
  if (!visualRole || !app) return;
  commitHmiSceneToPage();
  let page: HmiPage;
  if (isComposedPlantKind(kind)) {
    const plant = state.components.find((component) => plantKindOf(component.id) === kind)?.id ?? "";
    const taken = new Set(app.pages.flatMap((existing) => [existing.id, ...existing.elements.map((element) => element.id)]));
    let suffix = "";
    for (let index = 2; labComposedPage(kind, plant, suffix).elements.some((element) => taken.has(element.id)) || taken.has(labComposedPage(kind, plant, suffix).id); index += 1) suffix = `-${index}`;
    page = labComposedPage(kind, plant, suffix);
  } else {
    const activity = defaultActivity(kind);
    page = labActivityPage(activity, uniqueLabPageSuffix(activity, app.pages));
  }
  state = { ...state, hmiApplication: { ...app, pages: [...app.pages, page] } };
  selectedHmiPageId = page.id;
  hmiSceneCache = undefined;
  persistVisualDocument();
  sendVisualSession();
  render();
  zoomToFitAllDeferred();
}

/** Inspector -> definição da atividade: trocar "Atividade" troca pela atividade-modelo daquele tipo;
 * "Planta" liga o experimento a uma instância do projeto (`plantComponentId` da atividade). */
function normalizeMathActivities(): void {
  for (const component of hmiSceneCache?.elements ?? []) {
    if (component.typeId !== MATH_ACTIVITY_TYPE_ID) continue;
    const kind = component.properties.kind;
    let activity = activityFromProperties(component.properties);
    let changed = false;
    if (typeof kind === "string" && kind in ACTIVITY_KIND_LABEL && activity?.kind !== kind) {
      activity = defaultActivity(kind as LabActivityKind) as unknown as typeof activity;
      changed = true;
    }
    if (!activity) continue;
    const plant = typeof component.properties.plantComponentId === "string" ? component.properties.plantComponentId.trim() : "";
    if (plant !== (typeof activity.plantComponentId === "string" ? activity.plantComponentId : "")) {
      activity = { ...activity };
      if (plant) activity.plantComponentId = plant;
      else delete activity.plantComponentId;
      changed = true;
    }
    if (changed) component.properties.activityJson = JSON.stringify(activity);
  }
}

// ── Atividade do Laboratório: o próprio Laboratório num <iframe> ─────────────────────────────────
//
// Os `<iframe>` vivem numa camada própria DENTRO do `canvasContent` (mesma transformação da página),
// criada uma vez e nunca reanexada: um `<iframe>` que sai do DOM, mesmo por um instante, recarrega e
// perde o estado da atividade -- e o `render()` reanexa os elementos de componente a cada passada.

interface MathEmbed { iframe: HTMLIFrameElement }
const mathEmbeds = new Map<string, MathEmbed>();
let mathEmbedLayer: HTMLDivElement | undefined;
/** Código e tema do Laboratório, pedidos ao Host na primeira atividade (vão inline no `<iframe>`). */
let labBundle: { script: string; style: string } | undefined;
let labBundleRequested = false;
/** Atividade sendo editada POR DENTRO (modo professor interativo): duplo clique na edição da tela;
 * clicar fora dela volta à edição da página. Nas demais, a edição só seleciona/move o elemento. */
let activityEditingId: string | undefined;

function enterActivityEditing(elementId: string): void {
  if (!visualRole || hmiPresentationMode || !mathEmbeds.has(elementId)) return;
  activityEditingId = elementId;
  positionMathEmbeds();
  render();
}

function exitActivityEditing(): void {
  if (!activityEditingId) return;
  activityEditingId = undefined;
  positionMathEmbeds();
  // Sai no `pointerdown` de fora; a barra só é refeita no fim do gesto: refazê-la agora trocaria o
  // botão que foi clicado (ex.: Salvar) antes do `click` dele, e o primeiro clique se perderia.
  window.addEventListener("pointerup", () => setTimeout(() => render(), 0), { once: true, capture: true });
}

// Qualquer clique que chega a ESTE documento está fora do `<iframe>` da atividade em edição.
document.addEventListener("pointerdown", () => { if (activityEditingId) exitActivityEditing(); }, true);

function syncMathEmbeds(): void {
  const resources = visualRole?.labEmbed;
  const active = Boolean(resources) && subcircuitEditorMode === "hmi" && Boolean(canvasContentElement);
  const wanted = active ? activeSceneComponents().filter((component) => component.typeId === MATH_ACTIVITY_TYPE_ID) : [];
  const wantedIds = new Set(wanted.map((component) => component.id));
  for (const [elementId, embed] of [...mathEmbeds]) {
    if (wantedIds.has(elementId)) continue;
    embed.iframe.remove();
    mathEmbeds.delete(elementId);
    if (visualRole) send({ version: WEBVIEW_MESSAGE_VERSION, type: "labEmbedClosed", documentId: visualRole.documentId, elementId });
  }
  if (!active || !resources || !canvasContentElement) return;
  if (wanted.length > 0 && !labBundle) {
    if (!labBundleRequested && visualRole) {
      labBundleRequested = true;
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestLabEmbedBundle", documentId: visualRole.documentId });
    }
    return;
  }
  if (!mathEmbedLayer) {
    mathEmbedLayer = document.createElement("div");
    mathEmbedLayer.className = "math-embed-layer";
  }
  if (mathEmbedLayer.parentElement !== canvasContentElement) canvasContentElement.appendChild(mathEmbedLayer);
  for (const component of wanted) {
    if (!mathEmbeds.has(component.id)) {
      const iframe = createLabIframe(component.id, resources);
      mathEmbedLayer.appendChild(iframe);
      mathEmbeds.set(component.id, { iframe });
    }
    positionMathEmbedFor(component);
  }
}

function positionMathEmbeds(): void {
  if (mathEmbeds.size === 0) return;
  for (const component of activeSceneComponents()) {
    if (component.typeId === MATH_ACTIVITY_TYPE_ID) positionMathEmbedFor(component);
  }
}

function positionMathEmbedFor(component: WebviewComponentModel): void {
  const embed = mathEmbeds.get(component.id);
  if (!embed) return;
  const style = embed.iframe.style;
  const fill = hmiPresentationMode && component.properties.fillPage === true && canvasElement;
  if (fill && canvasElement) {
    // "Ocupar a página": a atividade cobre a área visível em pixels de TELA (escala 1, sem a do zoom
    // da página), então reflui como o Laboratório numa janela desse tamanho.
    const zoom = state.viewport.zoom || 1;
    style.left = `${-state.viewport.x / zoom}px`;
    style.top = `${-state.viewport.y / zoom}px`;
    style.width = `${canvasElement.clientWidth}px`;
    style.height = `${canvasElement.clientHeight}px`;
    style.transform = `scale(${1 / zoom})`;
  } else {
    const box = componentBox(component.typeId, component.properties);
    style.left = `${component.x}px`;
    style.top = `${component.y}px`;
    style.width = `${box.width}px`;
    style.height = `${box.height}px`;
    style.transform = "";
  }
  // Na edição a atividade aparece mas não captura o ponteiro: selecionar/arrastar é do editor.
  const editingInside = !hmiPresentationMode && activityEditingId === component.id;
  style.pointerEvents = hmiPresentationMode || editingInside ? "auto" : "none";
  embed.iframe.classList.toggle("math-embed--selected", !hmiPresentationMode && !editingInside && isComponentSelected(component.id));
  embed.iframe.classList.toggle("math-embed--editing", editingInside);
}

/** Carregador AMD mínimo do `lab-embed/lab.js` (`tsconfig.lab-embed.json`: nomes de módulo já resolvidos). */
const LAB_AMD_LOADER = "(function(){var d=new Map(),c=new Map();self.define=function(n,deps,f){d.set(n,{deps:deps,f:f})};"
  + "self.__labRequire=function r(n){var m=c.get(n);if(m)return m.exports;var e=d.get(n);if(!e)throw new Error('módulo do Laboratório ausente: '+n);"
  + "m={exports:{}};c.set(n,m);e.f.apply(null,e.deps.map(function(x){return x==='require'?r:x==='exports'?m.exports:r(x)}));return m.exports}})();";

function createLabIframe(elementId: string, resources: LabEmbedResources): HTMLIFrameElement {
  const iframe = document.createElement("iframe");
  iframe.className = "math-embed";
  iframe.dataset.elementId = elementId;
  iframe.title = "Atividade do Laboratório de Cálculo";
  const nonce = resources.nonce.replace(/[^A-Za-z0-9+/=_-]/g, "");
  const config = JSON.stringify({ elementId, presentation: labPresentation }).replace(/</g, "\\u003c");
  // Tudo INLINE: o documento de um `<iframe>` aninhado não carrega recursos pelo service worker da
  // Webview (o VS Code identifica a Webview pela URL do cliente). Os scripts usam o nonce desta página,
  // cuja CSP o `<iframe>` herda.
  const script = labBundle!.script.replace(/<\/script/gi, "<\\/script").replace(/<!--/g, "<\\!--");
  const style = labBundle!.style.replace(/<\/style/gi, "<\\/style");
  iframe.srcdoc = `<!doctype html><html lang="pt-BR"><head><meta charset="UTF-8" /><meta name="viewport" content="width=device-width, initial-scale=1.0" />`
    + `<style>${style}</style></head><body><div id="lab"></div>`
    + `<script nonce="${nonce}">window.__LAB_EMBED__ = ${config};${LAB_AMD_LOADER}</script>`
    + `<script nonce="${nonce}">${script}\n__labRequire("ui/main");</script></body></html>`;
  return iframe;
}

// Mensagens das atividades (`lab/ui/main.ts` em modo embutido) seguem para o Host com o id do elemento.
window.addEventListener("message", (event: MessageEvent) => {
  const data = event.data as { __labEmbed?: unknown; message?: unknown } | undefined;
  if (!visualRole || !data || typeof data.__labEmbed !== "string") return;
  const embed = mathEmbeds.get(data.__labEmbed);
  if (!embed || event.source !== embed.iframe.contentWindow) return;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "labEmbedMessage", documentId: visualRole.documentId, elementId: data.__labEmbed, message: data.message });
});

function setLabPresentation(on: boolean, persist = true): void {
  labPresentation = on;
  document.body.classList.toggle("visual-lab-presentation", on);
  for (const embed of mathEmbeds.values()) embed.iframe.contentWindow?.postMessage({ __labEmbedControl: { presentation: on } }, "*");
  if (persist) {
    sendVisualSession();
    render();
  }
}

/** Casca `lab` (docs/62 §7.1): o cabeçalho do Laboratório -- marca, páginas como abas e Apresentação. */
function renderLabShellHeader(): HTMLElement {
  const pt = currentLocale() === "pt-BR";
  const bar = document.createElement("header");
  bar.className = "appbar appbar--visual visual-lab-header";
  const brand = document.createElement("div");
  brand.className = "visual-lab-header__brand";
  const logo = document.createElement("span");
  logo.className = "visual-lab-header__logo";
  const accent = document.createElement("b");
  accent.textContent = "Simul";
  logo.append("Lasec", accent);
  const product = document.createElement("span");
  product.className = "visual-lab-header__product";
  product.textContent = pt ? "Laboratório de Cálculo" : "Calculus Lab";
  const title = document.createElement("span");
  title.className = "visual-lab-header__title";
  const screenTitle = (state.hmiApplication as VisualDocument | undefined)?.title ?? visualRole?.title ?? "";
  // A tela padrão já se chama "Laboratório de Cálculo": repetir o nome ao lado da marca não diz nada.
  title.textContent = screenTitle && !/^(Laboratório de Cálculo|Calculus Lab)$/i.test(screenTitle.trim()) ? `· ${screenTitle}` : "";
  brand.append(logo, product, title);
  const tabs = document.createElement("nav");
  tabs.id = "labTabs";
  tabs.className = "visual-lab-tabs";
  tabs.setAttribute("aria-label", pt ? "Páginas" : "Pages");
  const activePage = hmiPageForEditing();
  for (const page of state.hmiApplication?.pages ?? []) {
    const tab = document.createElement("button");
    tab.type = "button";
    tab.textContent = page.name;
    tab.dataset.pageId = page.id;
    const kind = page.elements.find((element) => element.typeId === MATH_ACTIVITY_TYPE_ID)?.properties?.kind;
    if (typeof kind === "string") tab.dataset.kind = kind;
    tab.setAttribute("aria-current", String(page.id === activePage?.id));
    tab.addEventListener("click", () => { if (page.id !== activePage?.id) navigateHmiPage(page.id); });
    tabs.appendChild(tab);
  }
  const tools = document.createElement("div");
  tools.className = "visual-lab-header__tools";
  const presentation = document.createElement("button");
  presentation.type = "button";
  presentation.id = "labPresentation";
  presentation.className = "visual-lab-header__button";
  presentation.textContent = pt ? "Apresentação" : "Presentation";
  presentation.setAttribute("aria-pressed", String(labPresentation));
  presentation.addEventListener("click", () => setLabPresentation(!labPresentation));
  const edit = document.createElement("button");
  edit.type = "button";
  edit.className = "visual-lab-header__button";
  edit.textContent = pt ? "Editar" : "Edit";
  edit.title = pt ? "Entrar em modo de edição (professor)" : "Enter edit mode (teacher)";
  edit.addEventListener("click", () => setVisualEditing(true));
  tools.append(presentation, edit);
  bar.append(brand, tabs, tools);
  // A aba da página atual sempre à vista na faixa (com muitas páginas a faixa rola).
  requestAnimationFrame(() => tabs.querySelector<HTMLElement>('[aria-current="true"]')?.scrollIntoView({ block: "nearest", inline: "nearest" }));
  return bar;
}

function render(): void {
  if (!app) return;
  normalizeSelectedWireSegment();
  normalizeSelectedWireCorner();
  normalizeSelectedTextLabels();
  const shell = ensureRenderShell();
  if (!shell) return;
  const { canvasContent, wireLayer } = shell;
  shell.canvas.classList.toggle("hmi-presentation-mode", hmiPresentationMode && subcircuitEditorMode === "hmi");
  clearEphemeralCanvasChildren(canvasContent);
  renderSymbolCanvasBackground(canvasContent);
  // Alças de segmento/canto E o preview de fio pendente (`renderPendingWirePreview`, sempre recriado
  // do zero, nunca reaproveitado) são removidos aqui -- só os `<polyline>` REAIS rastreados em
  // `wirePolylineElementsById` (ver abaixo) sobrevivem entre renders.
  const trackedPolylines = new Set<SVGPolylineElement>([
    ...wirePolylineElementsById.values(),
    ...wireOutlineElementsById.values(),
  ]);
  for (const child of Array.from(wireLayer.children)) {
    if (!(child instanceof SVGPolylineElement) || !trackedPolylines.has(child)) child.remove();
  }

  // Fios/topologia só existem no circuito interno REAL -- nunca aparecem em Modo Símbolo/Ícone
  // (pedido original: "Modo Subcircuito nunca mostra o Símbolo" e vice-versa, cada cena mostra só o
  // que lhe pertence).
  const visibleWireIds = new Set<string>();
  for (const wire of subcircuitEditorMode === "circuit" ? state.topology.conductors : []) {
    if (wire.hidden) continue;
    const points = wirePolylinePoints(wire);
    if (points.length < 2) continue;
    syncWireSpatialIndex(wire.id, points);
    visibleWireIds.add(wire.id);
    const stroke = wire.lineClass ? ipdLineStroke(wire.lineClass) : undefined;
    if (stroke?.double) {
      let outline = wireOutlineElementsById.get(wire.id);
      if (!outline) {
        outline = document.createElementNS(SVG_NS, "polyline");
        outline.dataset.wireId = wire.id;
        outline.style.pointerEvents = "none";
        wireOutlineElementsById.set(wire.id, outline);
      }
      setPolylinePoints(outline, points);
      outline.setAttribute("class", wireClass(wire, true));
      wireLayer.appendChild(outline);
    } else {
      const obsoleteOutline = wireOutlineElementsById.get(wire.id);
      obsoleteOutline?.remove();
      wireOutlineElementsById.delete(wire.id);
    }
    let polyline = wirePolylineElementsById.get(wire.id);
    if (!polyline) {
      polyline = document.createElementNS(SVG_NS, "polyline");
      polyline.dataset.wireId = wire.id;
      polyline.style.pointerEvents = "none";
      wirePolylineElementsById.set(wire.id, polyline);
    }
    setPolylinePoints(polyline, points);
    polyline.setAttribute("class", wireClass(wire));
    wireLayer.appendChild(polyline); // reordena pro fim (no-op se já era o último) -- mantém a ordem de state.topology.conductors
    renderWireLineGlyphs(wireLayer, wire, points);
    renderWireSegmentHandles(wireLayer, wire, points);
    renderWireCornerHandles(wireLayer, wire, points);
  }
  for (const [id, polyline] of wirePolylineElementsById) {
    if (visibleWireIds.has(id)) continue;
    polyline.remove();
    wirePolylineElementsById.delete(id);
    wireSpatialIndex.removeWire(id);
    wireSpatialSignatures.delete(id);
  }
  for (const [id, outline] of wireOutlineElementsById) {
    if (visibleWireIds.has(id)) continue;
    outline.remove();
    wireOutlineElementsById.delete(id);
  }
  if (subcircuitEditorMode === "circuit") renderPendingWirePreview();

  const visibleComponents: WebviewComponentModel[] = [];
  const subcircuitFileComponents: WebviewComponentModel[] = [];
  for (const component of activeSceneComponents()) {
    if (component.hidden || component.hiddenByUser) continue;
    visibleComponents.push(component);
    if (catalogEntryFor(component.typeId)?.registeredSourceKind === "subcircuit-file") subcircuitFileComponents.push(component);
  }

  const visibleComponentIds = new Set<string>();
  for (const component of visibleComponents) {
    visibleComponentIds.add(component.id);
    let componentEl = componentElementsById.get(component.id);
    if (componentEl && componentEl.dataset.typeId !== component.typeId) {
      componentEl.remove();
      componentElementsById.delete(component.id);
      componentEl = undefined;
    }
    if (!componentEl) {
      componentEl = createComponentElement(component);
      componentElementsById.set(component.id, componentEl);
    } else {
      updateComponentElement(componentEl, component);
    }
    canvasContent.appendChild(componentEl);
  }
  for (const [id, componentEl] of componentElementsById) {
    if (visibleComponentIds.has(id)) continue;
    componentEl.remove();
    componentElementsById.delete(id);
  }

  boardOverlaySvgByKey.clear();
  boardOverlayElementsByOuterId.clear();
  for (const component of subcircuitFileComponents) {
    ensureBoardOverlayData(component);
    for (const overlayEl of renderBoardOverlaysFor(component)) canvasContent.appendChild(overlayEl);
  }

  renderExposedComponentProjections(canvasContent);
  renderResizeHandles(canvasContent);

  for (const component of visibleComponents) {
    const embedsOwnIdLabel = component.typeId === TUNNEL_TYPE_ID &&
      typeof component.properties.name === "string" &&
      component.properties.name.trim().length > 0;
    if (!embedsOwnIdLabel) {
      const idLabel = renderExternalLabel(component, "id");
      if (idLabel) canvasContent.appendChild(idLabel);
    }
    const valueLabel = renderExternalLabel(component, "value");
    if (valueLabel) canvasContent.appendChild(valueLabel);
    const dialLabel = renderExternalLabel(component, "dial");
    if (dialLabel) canvasContent.appendChild(dialLabel);
  }
  renderHmiNavigationControls(canvasContent);

  // Nós de topologia (junções) são um conceito exclusivo do circuito interno REAL -- mesmo princípio
  // do loop de fios acima ("Modo Símbolo/Ícone nunca mostra o Subcircuito e vice-versa"). Sem este
  // gate, `state.topology.nodes` (coordenadas do ESPAÇO DO CIRCUITO INTERNO, ex: 400-650px num
  // subcircuito real) vazava pra dentro do canvas do Símbolo (espaço bem menor, ex: 88x176) como
  // pontinhos cinza soltos sem nenhuma relação com a cena visível -- bug real encontrado testando
  // "Abrir Subcircuito" no ESP32 DevKitC (7 junções do circuito interno aparecendo como "dots"
  // espalhados dentro do Modo Símbolo).
  if (subcircuitEditorMode === "circuit") {
    for (const node of state.topology.nodes) {
      // Dentro do `wireLayer` (SVG), não mais `canvasContent` (`<div>`) -- mesmo espaço de coordenadas
      // dos dois jeitos (ambos herdam o transform de zoom/pan de `canvasContent`), mas como SVG a
      // junção fica no MESMO documento das alças de canto/segmento (pintadas por último = por cima,
      // ordem de inserção natural já que este loop roda depois do loop de fios) e ganha hit-test nativo
      // consistente com elas -- antes era um `<div>` com `pointer-events:none`, nunca clicável/
      // arrastável (bug real: impossível conectar um 4º fio a uma junção existente, só por acidente
      // via a borda de um segmento adjacente).
      if (isJunctionVisible(state.topology.conductors, node.id)) wireLayer.appendChild(renderJunction(node.id, node.position.x, node.position.y));
    }
  }

  // Popups vivem numa camada independente do canvas. Renderizações frequentes do esquemático
  // (telemetria, seleção, fios) não recriam janelas, inputs ou resize handles.
  syncPendingWireDockVisuals();
  renderPropertyDock();
  updateCanvasKeyboardAnnouncement();
  renderVisualCornerControls();
  syncMathEmbeds();
  syncPlantFeeds();
  observeCanvasForOperationFit();
}

/** Componentes/fios cujas caixas (canvas-local, sem zoom) se sobrepõem ao retângulo do marquee --
 * interseção simples, igual `IntersectsItemShape` do Qt/SimulIDE (ver `.spec` seção 13.4). Fio entra
 * se QUALQUER ponto da polilinha cair dentro do retângulo (simplificação documentada de "toca"). */
function applyMarqueeSelection(start: Point, end: Point, additive: boolean): void {
  const left = Math.min(start.x, end.x);
  const right = Math.max(start.x, end.x);
  const top = Math.min(start.y, end.y);
  const bottom = Math.max(start.y, end.y);

  const hitComponentIds = activeSceneComponents()
    .filter((component) => {
      if (component.hidden || component.hiddenByUser) return false;
      const box = componentBox(component.typeId, component.properties);
      // Caixa já rotacionada/espelhada (ver `rotatedComponentLocalBox`) -- sem isto, um componente
      // com caixa bem mais larga que alta (ex: `connectors.tunnel`) girado 90/270° testava
      // interseção contra a caixa CANÔNICA, bem longe de onde o símbolo visualmente está.
      const origin = componentLocalOrigin(component.typeId, component.properties);
      const rotatedBox = rotatedComponentLocalBox(box, component.rotation, Boolean(component.flipH), Boolean(component.flipV), origin);
      const boxLeft = component.x + rotatedBox.x;
      const boxTop = component.y + rotatedBox.y;
      return boxLeft < right && boxLeft + rotatedBox.width > left && boxTop < bottom && boxTop + rotatedBox.height > top;
    })
    .map((component) => component.id);

  const hitWireIds = state.topology.conductors
    .filter((wire) => !wire.hidden)
    .filter((wire) => wireIntersectsRect(wire, left, top, right, bottom))
    .map((wire) => wire.id);

  // Rótulos externos (id/value) também entram no laço de seleção (pedido real: "arrastar a caixa de
  // seleção" deve pegar textos independentemente dos pinos) -- testados PELA CAIXA DE TEXTO, não pela
  // caixa do componente dono (um rótulo pode estar bem longe do próprio pino, arrastado).
  const hitLabelRefs: { componentId: string; kind: ExternalLabelKind }[] = [];
  for (const component of activeSceneComponents()) {
    if (component.hidden || component.hiddenByUser) continue;
    for (const kind of ["id", "value"] as const) {
      const box = externalLabelWorldBox(component, kind);
      if (!box) continue;
      if (box.left < right && box.right > left && box.top < bottom && box.bottom > top) {
        hitLabelRefs.push({ componentId: component.id, kind });
      }
    }
  }

  if (additive) {
    state.selectedComponentIds = [...new Set([...state.selectedComponentIds, ...hitComponentIds])];
    state.selectedWireIds = [...new Set([...state.selectedWireIds, ...hitWireIds])];
    if (selectedWireSegment && !state.selectedWireIds.includes(selectedWireSegment.wireId)) selectedWireSegment = undefined;
    if (selectedWireCorner && !state.selectedWireIds.includes(selectedWireCorner.wireId)) selectedWireCorner = undefined;
    selectedTextLabels = [...selectedTextLabels, ...hitLabelRefs].filter(
      (entry, index, all) => all.findIndex((candidate) => candidate.componentId === entry.componentId && candidate.kind === entry.kind) === index
    );
  } else {
    state.selectedComponentIds = hitComponentIds;
    state.selectedWireIds = hitWireIds;
    selectedWireSegment = hitWireIds.length === 1 ? firstWireSegmentIntersectingRect(hitWireIds[0]!, left, top, right, bottom) : undefined;
    selectedWireCorner = undefined;
    selectedTextLabels = hitLabelRefs;
  }
  syncPropertyInspectorSelection();
}

/** Remove TODOS os componentes e fios selecionados — uma mensagem IPC por item (reaproveita os
 * verbos `requestRemoveComponent`/`requestRemoveWire` já existentes; nenhum verbo em lote novo). */
function deleteSelectedItems(): void {
  if (subcircuitEditorMode === "hmi") {
    const selectedIds = new Set(state.selectedComponentIds);
    setActiveSceneComponents(activeSceneComponents().filter((component) => !selectedIds.has(component.id)));
    clearSelection();
    persistState();
    render();
    return;
  }
  // Fios saem NA HORA, aqui mesmo (ver `removeWiresLocally`); só componentes ainda dependem do Host
  // (cascatas de túnel/escopo/instância no Core).
  const removedWires = removeWiresLocally(new Set(state.selectedWireIds));
  // Bloqueio (`component.locked`): sobrevive a um apagar em lote -- os DEMAIS componentes
  // co-selecionados (não bloqueados) continuam sendo removidos normalmente, só o(s) bloqueado(s)
  // ficam de fora do loop (enforcement mínimo acordado, ver `batchProperties.ts`).
  const lockedIds = new Set(activeSceneComponents().filter((component) => component.locked).map((component) => component.id));
  for (const componentId of state.selectedComponentIds) {
    if (lockedIds.has(componentId)) continue;
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRemoveComponent", componentId });
  }
  clearSelection();
  if (removedWires) render();
}

/** Remove fios com a mesma normalização que o Host aplicava (`normalizeWireGeometry`): nó que
 * fica com dois fios some e os dois viram um só; nó que fica com um leva o toco junto (mesma regra
 * de `Node::checkRemove` do SimulIDE). Local e imediato -- o Host recebe o resultado pelo
 * `"projectChanged"` e sincroniza o Core pelo diff de topologia, como em qualquer outra edição.
 * Antes, o fio só sumia depois da ida e volta ao Host. */
function removeWiresLocally(wireIds: ReadonlySet<string>): boolean {
  if (wireIds.size === 0 || !state.topology.conductors.some((wire) => wireIds.has(wire.id))) return false;
  const normalized = normalizeWireGeometry({
    components: state.components,
    wires: state.topology.conductors.filter((wire) => !wireIds.has(wire.id)),
    nodes: state.topology.nodes,
  });
  state = { ...state, topology: { ...state.topology, nodes: normalized.nodes, conductors: normalized.wires } };
  selectedWireSegment = undefined;
  selectedWireCorner = undefined;
  // Antes dos pedidos de remoção de componente que possam vir em seguida: o Host os aplica sobre
  // o estado já sem estes fios.
  persistState();
  return true;
}

function cloneComponent(component: WebviewComponentModel): WebviewComponentModel {
  return {
    ...component,
    pins: component.pins.map((pin) => ({ ...pin })),
    properties: { ...component.properties },
  };
}

function cloneWire(wire: WebviewWireModel): WebviewWireModel {
  return {
    ...wire,
    from: { ...wire.from },
    to: { ...wire.to },
    points: wire.points?.map((point) => ({ ...point })),
  };
}

function newComponentId(): string {
  return `component-${Date.now()}-${Math.floor(Math.random() * 1_000_000)}`;
}

function newWireId(): string {
  return `wire-${Date.now()}-${Math.floor(Math.random() * 1_000_000)}`;
}

/** Copiar/colar/duplicar (Ctrl+Shift-arrastar) um `symbol.pin` (Modo Símbolo) SEMPRE mina um pinId
 * NOVO + um túnel interno NOVO -- nunca reaproveita o `pinId`/túnel do original (pedido original,
 * regra explícita, mesma semântica de `subcircuitPinModel.ts::duplicatePin` só que operando na cena
 * VIVA da Webview em vez do documento serializado). Devolve os elementos (já com `pinId` remapeado)
 * + os túneis NOVOS a inserir separadamente em `state.components` (SEMPRE o circuito interno real,
 * mesmo quando os pinos em si vão para `symbolElements`). Componentes que não são `symbol.pin`
 * passam intocados. */
function remintPinIdsAndBuildTunnels(components: readonly WebviewComponentModel[]): { components: WebviewComponentModel[]; newTunnels: WebviewComponentModel[] } {
  const newTunnels: WebviewComponentModel[] = [];
  const remapped = components.map((component) => {
    if (component.typeId !== SYMBOL_PIN_TYPE_ID) return component;
    const newPinId = newComponentId();
    newTunnels.push({
      id: newComponentId(),
      typeId: TUNNEL_TYPE_ID,
      label: newPinId,
      x: 0,
      y: 0,
      rotation: 0,
      pins: [],
      properties: { name: newPinId, pinId: newPinId },
    });
    return { ...component, properties: { ...component.properties, pinId: newPinId } };
  });
  return { components: remapped, newTunnels };
}

function copySelectedItems(): boolean {
  const selectedComponentIds = new Set(state.selectedComponentIds);
  const selected = activeSceneComponents().filter((component) => selectedComponentIds.has(component.id));
  const components = selected.map(cloneComponent);
  if (components.length === 0) return false;
  const hmiSourceByClipboardId = subcircuitEditorMode === "hmi" && hmiSceneCache
    ? new Map(selected.flatMap((component) => {
        const sourceId = hmiSceneCache!.sourceByElementId.get(component.id);
        return sourceId ? [[component.id, sourceId] as const] : [];
      }))
    : undefined;

  const wires = state.topology.conductors
    .filter((wire) => selectedComponentIds.has(endpointId(wire.from)) && selectedComponentIds.has(endpointId(wire.to)))
    .map(cloneWire);

  // Subsistemas internos copiados levam a definição e toda a hierarquia abaixo dela; sistemas externos
  // levam só a referência (caminho absoluto) e continuam externos no destino.
  const internalTypeIds = [...new Set(components.map((component) => component.typeId).filter((typeId) => isSubsystemTypeId(typeId)))];
  const subsystems = internalTypeIds.length > 0 ? structuredClone(subsystemClosure(internalTypeIds, state.subsystems ?? [])) : undefined;
  clipboardItems = { components, wires, hmiSourceByClipboardId, ...(subsystems && subsystems.length > 0 ? { subsystems } : {}) };
  localClipboardAt = Date.now();
  if (visualRole) {
    // Só elementos independentes viajam entre vistas: projeções (`componentId`) pertencem ao contexto de origem.
    const shared = components.filter((component) => !hmiSourceByClipboardId?.has(component.id) && isGraphicalTypeId(component.typeId));
    if (shared.length > 0) {
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "visualClipboardSet", documentId: visualRole.documentId, at: localClipboardAt, components: shared,
        ...(visualRole.faceplate ? { faceplateInstanceId: visualRole.faceplate.instanceId } : {}) });
    }
  }
  return true;
}

function hasPasteableClipboard(): boolean {
  return Boolean(clipboardItems?.components.length) || Boolean(visualRole && sharedVisualClipboard?.components.length);
}

/** Colar numa vista visual: usa a cópia mais recente entre a local e a compartilhada por outra vista. */
function adoptSharedVisualClipboard(): void {
  if (!visualRole || !sharedVisualClipboard || sharedVisualClipboard.at <= localClipboardAt) return;
  const fromInstance = sharedVisualClipboard.faceplateInstanceId;
  const toInstance = visualRole.faceplate?.instanceId;
  const components = sharedVisualClipboard.components.map((source) => {
    const component = cloneComponent(source);
    component.properties = remapBindingPaths(component.properties, fromInstance, toInstance);
    return component;
  });
  clipboardItems = { components, wires: [] };
  localClipboardAt = sharedVisualClipboard.at;
}

function cutSelectedItems(): void {
  if (!copySelectedItems()) return;
  deleteSelectedItems();
}

/** `Ctrl+Shift`-drag duplica a seleção e arrasta a CÓPIA, deixando os originais parados (mesmo gesto
 * do SimulIDE real, `circuitview.cpp::mousePressEvent`/`mouseMoveEvent` -- achado de auditoria de UI
 * 2026-07-09). Cópias nascem NA MESMA posição dos originais (não deslocadas, ao contrário de
 * `pasteClipboardItems`) porque a posição final é ditada pelo próprio arrasto em andamento, não por
 * este helper. Mesma lógica de filtro de fio interno de `copySelectedItems`, sem tocar
 * `clipboardItems`/`state` -- quem chama decide quando inserir no estado global (o gesto de arrasto
 * NUNCA chama `render()` no meio, ver comentário sobre `setPointerCapture` em `createComponentElement`). */
/** Copiar/colar ou duplicar um botão "Tela HMI" cria uma tela INDEPENDENTE (docs/62 §5.2): id novo,
 * título numerado e `screenSource` apontando a original, que o Host copia. */
function remintScreenButton(component: WebviewComponentModel, staged: readonly WebviewComponentModel[]): void {
  if (component.typeId !== HMI_SCREEN_TYPE_ID) return;
  const source = typeof component.properties.screenId === "string" ? component.properties.screenId : "";
  const titles = new Set(staged.filter((entry) => entry.typeId === HMI_SCREEN_TYPE_ID).map((entry) => String(entry.properties.title ?? "")));
  const base = String(component.properties.title ?? "Tela HMI").replace(/ \(\d+\)$/, "") || "Tela HMI";
  let title = base;
  for (let index = 2; titles.has(title); index += 1) title = `${base} (${index})`;
  component.properties = { ...component.properties, screenId: newScreenUid(), title, ...(source ? { screenSource: source } : {}) };
}

function duplicateComponentsForDrag(originals: WebviewComponentModel[]): { components: WebviewComponentModel[]; wires: WebviewWireModel[] } {
  const originalIds = new Set(originals.map((component) => component.id));
  const idMap = new Map<string, string>();
  const stagedComponents = [...activeSceneComponents()];
  const components = originals.map((source) => {
    const component = cloneComponent(source);
    const descriptor = catalogEntryFor(component.typeId);
    const baseLabel = descriptor?.label ?? component.typeId;
    const nextId = newComponentId();
    idMap.set(source.id, nextId);
    component.id = nextId;
    component.label = nextIndexedLabel(component.typeId, baseLabel, stagedComponents);
    if (interactionKindFor(component.typeId) === "momentary") component.properties.closed = false;
    remintScreenButton(component, stagedComponents);
    stagedComponents.push(component);
    return component;
  });

  const wires = state.topology.conductors
    .filter((wire) => originalIds.has(endpointId(wire.from)) && originalIds.has(endpointId(wire.to)))
    .flatMap((source) => {
      const from = remapEndpoint(source.from, idMap);
      const to = remapEndpoint(source.to, idMap);
      if (!from || !to) return [];
      const wire = cloneWire(source);
      wire.id = newWireId();
      wire.from = from;
      wire.to = to;
      return [wire];
    });

  return { components, wires };
}

function pasteClipboardItems(): void {
  adoptSharedVisualClipboard();
  if (!clipboardItems || clipboardItems.components.length === 0) return;

  const idMap = new Map<string, string>();
  const stagedComponents = [...activeSceneComponents()];
  const components = clipboardItems.components.map((source) => {
    const component = cloneComponent(source);
    const descriptor = catalogEntryFor(component.typeId);
    // Sem entrada no catálogo (subcircuito incorporado colado de OUTRO projeto, resolvido pelo host
    // logo depois): o nome-base vem do rótulo de origem, não do typeId cru.
    const baseLabel = descriptor?.label ?? (source.label.replace(/-\d+$/, "") || component.typeId);
    const nextId = newComponentId();
    idMap.set(component.id, nextId);
    component.id = nextId;
    component.label = nextIndexedLabel(component.typeId, baseLabel, stagedComponents);
    component.x += WIRE_GRID_SIZE;
    component.y += WIRE_GRID_SIZE;
    if (interactionKindFor(component.typeId) === "momentary") component.properties.closed = false;
    remintScreenButton(component, stagedComponents);
    stagedComponents.push(component);
    return component;
  });

  const wires = clipboardItems.wires.flatMap((source) => {
    const from = remapEndpoint(source.from, idMap);
    const to = remapEndpoint(source.to, idMap);
    if (!from || !to) return [];
    const wire = cloneWire(source);
    wire.id = newWireId();
    wire.from = from;
    wire.to = to;
    wire.points = wire.points?.map((point) => ({ x: point.x + WIRE_GRID_SIZE, y: point.y + WIRE_GRID_SIZE }));
    return [wire];
  });

  if (subcircuitEditorMode === "hmi") {
    const sourceByElementId = hmiSceneCache?.sourceByElementId;
    if (sourceByElementId) {
      for (const [clipboardId, sourceId] of clipboardItems.hmiSourceByClipboardId ?? []) {
        const pastedId = idMap.get(clipboardId);
        if (pastedId) sourceByElementId.set(pastedId, sourceId);
      }
    }
    setActiveSceneComponents([...activeSceneComponents(), ...components]);
    state = { ...state, selectedComponentIds: components.map((component) => component.id), selectedWireIds: [] };
    persistState();
    render();
    return;
  }

  const { components: remintedComponents, newTunnels } = remintPinIdsAndBuildTunnels(components);
  setActiveSceneComponents([...activeSceneComponents(), ...remintedComponents]);
  state = {
    ...state,
    components: [...state.components, ...newTunnels],
    topology: { ...state.topology, conductors: [...state.topology.conductors, ...wires] },
    selectedComponentIds: remintedComponents.map((component) => component.id),
    selectedWireIds: wires.map((wire) => wire.id),
  };
  storeWebviewState();
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestInsertItems", scope: currentElementScope(), components: remintedComponents, wires, ...(clipboardItems.subsystems && currentElementScope() === "schematic" ? { subsystems: structuredClone(clipboardItems.subsystems) } : {}) });
  if (newTunnels.length > 0) send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestInsertItems", scope: "schematic", components: newTunnels, wires: [] });
  render();
}

function wireClass(wire: WebviewWireModel, outline = false): string {
  const classNames = ["wire-layer__wire"];
  if (wire.lineClass) {
    classNames.push("wire-layer__wire--ipd", `wire-layer__wire--${ipdLineClassCssSuffix(wire.lineClass)}`);
    if (outline) classNames.push("wire-layer__wire--jacket-outline");
  } else {
    const voltage = voltagesByWireId[wire.id];
    if (voltage !== undefined) {
      classNames.push(isHighWireVoltage(voltage) ? "wire-layer__wire--high" : "wire-layer__wire--low");
    }
  }
  if (isWireSelected(wire.id) && selectedWireSegment?.wireId !== wire.id) {
    classNames.push("wire-layer__wire--selected");
  }
  return classNames.join(" ");
}

function setSelectedWireLineClass(lineClass: IpdLineClass | undefined): void {
  const selected = new Set(state.selectedWireIds);
  if (selected.size === 0) return;
  for (const wire of state.topology.conductors) {
    if (!selected.has(wire.id)) continue;
    if (lineClass) wire.lineClass = lineClass;
    else delete wire.lineClass;
  }
  persistState();
  render();
}

function wireLineStyleMenu(wire: WebviewWireModel): ContextMenuItem {
  const locale = state.locale ?? "pt-BR";
  const isPortuguese = locale.toLowerCase().startsWith("pt");
  return {
    label: isPortuguese ? "Estilo de linha (IPD)" : "Line style (IPD)",
    items: [
      {
        label: isPortuguese ? "Fio elétrico padrão" : "Default electrical wire",
        checked: wire.lineClass === undefined,
        onClick: () => setSelectedWireLineClass(undefined),
      },
      { kind: "separator" },
      ...IPD_LINE_CLASSES.map((lineClass): ContextMenuItem => ({
        label: ipdLineClassLabel(lineClass, locale),
        checked: wire.lineClass === lineClass,
        onClick: () => setSelectedWireLineClass(lineClass),
      })),
    ],
  };
}

function normalizeSelectedWireSegment(): void {
  if (!selectedWireSegment) return;
  const wire = state.topology.conductors.find((entry) => entry.id === selectedWireSegment?.wireId);
  if (!wire || !isWireSelected(wire.id)) {
    selectedWireSegment = undefined;
    return;
  }

  const segmentCount = Math.max(wirePolylinePoints(wire).length - 1, 0);
  if (selectedWireSegment.segmentIndex < 0 || selectedWireSegment.segmentIndex >= segmentCount) {
    selectedWireSegment = undefined;
  }
}

function normalizeSelectedWireCorner(): void {
  if (!selectedWireCorner) return;
  const wire = state.topology.conductors.find((entry) => entry.id === selectedWireCorner?.wireId);
  if (!wire || !isWireSelected(wire.id)) {
    selectedWireCorner = undefined;
    return;
  }

  const pointCount = wirePolylinePoints(wire).length;
  if (selectedWireCorner.pointIndex <= 0 || selectedWireCorner.pointIndex >= pointCount - 1) {
    selectedWireCorner = undefined;
  }
}

/** Filtra `selectedTextLabels` pros que ainda existem/mostram texto -- chamado a cada `render()`
 * (mesmo ponto de sempre), evita reter referência a um rótulo apagado/escondido por fora. */
function normalizeSelectedTextLabels(): void {
  if (selectedTextLabels.length === 0) return;
  const scene = activeSceneComponents();
  selectedTextLabels = selectedTextLabels.filter((entry) => {
    const component = scene.find((candidate) => candidate.id === entry.componentId);
    return component !== undefined && externalLabelText(component, entry.kind) !== undefined;
  });
}

function valueWithinRange(value: number, min: number, max: number): boolean {
  return value >= Math.min(min, max) - 0.5 && value <= Math.max(min, max) + 0.5;
}

function orthogonalSegmentIntersectsRect(from: Point, to: Point, left: number, top: number, right: number, bottom: number): boolean {
  if (Math.abs(from.x - to.x) < 0.5) {
    return valueWithinRange(from.x, left, right) && Math.max(Math.min(from.y, to.y), top) <= Math.min(Math.max(from.y, to.y), bottom);
  }

  if (Math.abs(from.y - to.y) < 0.5) {
    return valueWithinRange(from.y, top, bottom) && Math.max(Math.min(from.x, to.x), left) <= Math.min(Math.max(from.x, to.x), right);
  }

  return false;
}

function wireIntersectsRect(wire: WebviewWireModel, left: number, top: number, right: number, bottom: number): boolean {
  const points = wirePolylinePoints(wire);
  for (let index = 0; index < points.length - 1; index += 1) {
    if (orthogonalSegmentIntersectsRect(points[index]!, points[index + 1]!, left, top, right, bottom)) return true;
  }
  return false;
}

function firstWireSegmentIntersectingRect(
  wireId: string,
  left: number,
  top: number,
  right: number,
  bottom: number
): { wireId: string; segmentIndex: number } | undefined {
  const wire = state.topology.conductors.find((entry) => entry.id === wireId);
  if (!wire) return undefined;

  const points = wirePolylinePoints(wire);
  for (let index = 0; index < points.length - 1; index += 1) {
    if (orthogonalSegmentIntersectsRect(points[index]!, points[index + 1]!, left, top, right, bottom)) {
      return { wireId, segmentIndex: index };
    }
  }
  return undefined;
}

/** `canvas` aqui é sempre o viewport fixo (`.canvas`, nunca se move/escala) — `.canvas-content` é
 * quem recebe `translate(viewport.x,y) scale(viewport.zoom)`; inverter essa transformação é o que
 * mantém clique de pino/desenho de fio/marquee corretos em qualquer zoom (ver `.spec` seção 13.4). */
function eventToCanvasPoint(event: PointerEvent | MouseEvent, canvas: HTMLElement): Point {
  const rect = canvas.getBoundingClientRect();
  const zoom = state.viewport.zoom || 1;
  return {
    x: (event.clientX - rect.left - state.viewport.x) / zoom,
    y: (event.clientY - rect.top - state.viewport.y) / zoom,
  };
}

/** Bounds transformados pela mesma matemática usada para pinos, fios e SVG. */
/** Bounding box canvas-local do símbolo já rotacionado/espelhado -- `componentBox()` sempre devolve a
 * caixa CANÔNICA (rotation=0), então qualquer código que precise saber ONDE o desenho realmente
 * ocupa espaço na tela (hit-box do `<div class="component">` em `updateComponentElement`, teste de
 * interseção de `applyMarqueeSelection`) usava a caixa canônica direto -- certo só quando width≈height
 * ou o pivô é o centro da caixa. Bug relatado 2026-07-09: girar um `connectors.tunnel` (caixa bem
 * mais larga que alta, pivô numa PONTA via `tunnelOrigin`, não no centro) deixava a área clicável
 * bem longe do desenho visualmente rotacionado -- clicar perto do símbolo selecionava o vizinho
 * errado. Roda os 4 cantos da caixa canônica pelo MESMO par flip+rotate (mesma ordem -- flip
 * primeiro, rotate depois -- de `componentPinLocalPosition`/`svgBodyTransform`) e agrega o min/max:
 * nunca duplica a fórmula de rotação/flip, só descobre o retângulo que os 4 cantos transformados
 * ocupam. */
function rotatedComponentLocalBox(
  box: { width: number; height: number },
  rotation: 0 | 90 | 180 | 270,
  flipH: boolean,
  flipV: boolean,
  origin?: Point
): { x: number; y: number; width: number; height: number } {
  return transformedLocalBounds({ size: box, rotation, flipH, flipV, origin });
}

/** `x`/`y` de `rotatedComponentLocalBox` pra este componente -- o deslocamento que soma em
 * `component.x`/`y` pra achar o `left`/`top` real do `<div>` (ver `updateComponentElement`). Extraído
 * pra função própria porque tem DOIS chamadores que precisam do MESMO valor: o render completo E o
 * "fast path" de arrasto (`onMove` do `pointerdown` de componente) -- que só atualiza `style.left/top`
 * direto, sem passar por `updateComponentElement`, por performance (evita reconstruir o `<svg>`
 * inteiro a cada `pointermove`). Sem isto no fast path, o `<div>` de um componente rotacionado
 * "pulava" de volta pro offset ERRADO (zero) assim que o arrasto começava, mesmo o `<svg>` interno
 * continuando corretamente rotacionado -- bug relatado 2026-07-09 (2ª rodada): destaque cinza
 * deslocado horizontalmente do túnel de verdade depois de mover/rotacionar. */
function componentDivOffset(component: WebviewComponentModel): Point {
  const box = componentBox(component.typeId, component.properties);
  if (component.rotation === 0 && !component.flipH && !component.flipV) return { x: 0, y: 0 };
  const origin = componentLocalOrigin(component.typeId, component.properties);
  const rotatedBox = rotatedComponentLocalBox(box, component.rotation, Boolean(component.flipH), Boolean(component.flipV), origin);
  return { x: rotatedBox.x, y: rotatedBox.y };
}

function svgBodyTransform(box: { width: number; height: number }, rotation: 0 | 90 | 180 | 270, flipH: boolean, flipV: boolean, origin?: Point): string {
  return svgLocalTransform({ size: box, rotation, flipH, flipV, origin });
}

function componentPinLocalPosition(component: WebviewComponentModel, pinIndex: number): Point {
  const box = componentBox(component.typeId, component.properties);
  const origin = componentLocalOrigin(component.typeId, component.properties);
  const base = pinLocalPosition(component.pins[pinIndex]?.id ?? "", pinIndex, component.pins.length, component.typeId, component.properties);
  return transformLocalPoint(base, { size: box, rotation: component.rotation, flipH: Boolean(component.flipH), flipV: Boolean(component.flipV), origin });
}

function updateInstanceTerminal(component: WebviewComponentModel, pinId: string, placement?: { x: number; y: number; angle: number }): void {
  const next = instancePinPlacements(component.properties);
  if (placement) next[pinId] = placement;
  else delete next[pinId];
  const value = JSON.stringify(next);
  component.properties.__ui_pinLayout = value;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty",
    componentId: component.id, name: "__ui_pinLayout", value });
  render();
}

function transformEditedTerminal(component: WebviewComponentModel, pinId: string,
  operation: "cw" | "ccw" | "half" | "flipH" | "flipV"): void {
  const placement = terminalPlacement(component, pinId);
  if (!placement) return;
  const angle = placement.angle;
  // Ângulos de pino: 0=saída à direita, 90=acima, 180=esquerda, 270=abaixo.
  const nextAngle = operation === "cw" ? (angle + 270) % 360
    : operation === "ccw" ? (angle + 90) % 360
    : operation === "half" ? (angle + 180) % 360
    : operation === "flipH" ? (180 - angle + 360) % 360
    : (360 - angle) % 360;
  updateInstanceTerminal(component, pinId, { ...placement, angle: nextAngle });
}

function editedTerminalMenuItems(component: WebviewComponentModel, pinId: string): ContextMenuItem[] {
  return [
    { label: t("finishTerminalEditing"), onClick: () => { editingTerminalsComponentId = undefined; editingTerminalsPinId = undefined; render(); } },
    { kind: "separator" },
    { label: t("rotateCw"), icon: "rotateCw", shortcut: "Ctrl+R", onClick: () => transformEditedTerminal(component, pinId, "cw") },
    { label: t("rotateCcw"), icon: "rotateCcw", shortcut: "Ctrl+Shift+R", onClick: () => transformEditedTerminal(component, pinId, "ccw") },
    { label: t("rotate180"), icon: "rotate180", onClick: () => transformEditedTerminal(component, pinId, "half") },
    { label: t("flipHorizontal"), icon: "flipHorizontal", shortcut: "Ctrl+L", onClick: () => transformEditedTerminal(component, pinId, "flipH") },
    { label: t("flipVertical"), icon: "flipVertical", shortcut: "Ctrl+Shift+L", onClick: () => transformEditedTerminal(component, pinId, "flipV") },
    { kind: "separator" },
    { label: `${t("restoreTerminal")} ${pinId}`, onClick: () => updateInstanceTerminal(component, pinId) },
  ];
}

function terminalPlacement(component: WebviewComponentModel, pinId: string): { x: number; y: number; angle: number } | undefined {
  const index = component.pins.findIndex((pin) => pin.id === pinId);
  if (index < 0) return undefined;
  const current = instancePinPlacements(component.properties)[pinId];
  if (current) return current;
  const point = pinLocalPosition(pinId, index, component.pins.length, component.typeId, component.properties);
  const angle = resolvedPackageFor(component.typeId, component.properties)?.pins.find((pin) => pin.id === pinId)?.angle ?? 0;
  return { ...point, angle: (Math.round(angle / 90) * 90 + 360) % 360 };
}

function setPolylinePoints(polyline: SVGPolylineElement, points: Point[]): void {
  polyline.setAttribute("points", points.map((point) => `${point.x},${point.y}`).join(" "));
}

function renderWireLineGlyphs(wireLayer: SVGSVGElement, wire: WebviewWireModel, points: Point[]): void {
  const spec = wire.lineClass ? IPD_LINE_GLYPHS[wire.lineClass] : null;
  if (!spec) return;
  const group = document.createElementNS(SVG_NS, "g");
  group.dataset.wireId = wire.id;
  group.setAttribute("class", "wire-layer__line-glyphs");
  for (const station of ipdGlyphStations(points, spec.spacing)) {
    const glyph = spec.glyph.kind === "path"
      ? (() => {
          const path = document.createElementNS(SVG_NS, "path");
          path.setAttribute("d", spec.glyph.d);
          return path;
        })()
      : (() => {
          const circle = document.createElementNS(SVG_NS, "circle");
          circle.setAttribute("r", String(spec.glyph.radius));
          return circle;
        })();
    glyph.setAttribute("transform", `translate(${station.x} ${station.y}) rotate(${station.angle})`);
    group.appendChild(glyph);
  }
  wireLayer.appendChild(group);
}

function wirePolylinePoints(wire: WebviewWireModel): Point[] {
  // Resolução porta-ou-nó de topologia é SEMPRE a mesma regra (`wireTopology.ts::pinScenePosition`,
  // fonte única) -- antes desta rodada, main.ts reimplementava essa distinção à mão, uma 3ª cópia
  // independente da mesma lógica (`electricalEdgesForProject`/`voltageProbesForProject` já tinham
  // cada uma a sua, ver `docs/27-analise-critica-fios-vs-auditoria-2026-07-11.md`).
  return resolveWirePolylinePoints(state.components, wire, state.topology.nodes);
}

function updateWireFromFullPath(wire: WebviewWireModel, fullPoints: Point[]): void {
  const normalized = normalizeOrthogonalPath(fullPoints);
  const internal = normalized.slice(1, -1).map((point) => ({ x: point.x, y: point.y }));
  if (internal.length > 0) wire.points = internal;
  else delete wire.points;
  // O que fica gravado é o que está DESENHADO. Um canto vizinho a um pino só pode deslizar num
  // eixo (`resolveWirePath` o realinha com o pino); sem regravar a rota resolvida, o fio guardaria
  // um canto que nunca aparece na tela -- e um gesto sem efeito visível viraria uma entrada de
  // desfazer que "não faz nada".
  const drawn = wirePolylinePoints(wire);
  if (drawn.length < 2) return;
  const baked = drawn.slice(1, -1).map((point) => ({ x: point.x, y: point.y }));
  if (baked.length > 0) wire.points = baked;
  else delete wire.points;
}

/** Finaliza uma rota manual com a mesma limpeza de vértices do IPD Studio: encaixa os pontos na
 * grade, adota eixos de portas fora da grade quando estão suficientemente próximos e remove
 * microcotovelos/duplicatas. Executar somente ao FIM do gesto preserva o feedback contínuo durante
 * o arrasto e evita gravar deformações residuais de poucos pixels. */
function cleanWireVerticesAfterGesture(wireId: string): void {
  const wire = state.topology.conductors.find((entry) => entry.id === wireId);
  if (!wire?.points?.length) return;
  const source = resolveEndpointScenePosition(state.components, wire.from, state.topology.nodes) ?? null;
  const target = resolveEndpointScenePosition(state.components, wire.to, state.topology.nodes) ?? null;
  const cleaned = cleanIpdWireVertices(wire.points, source, target);
  if (cleaned.length > 0) wire.points = cleaned;
  else delete wire.points;
  normalizeSelectedWireSegment();
  normalizeSelectedWireCorner();
  updateWireVisual(wireId);
}

/** Descarta os cantos: o fio volta a ser a ligação mais simples entre as duas pontas (reta ou "L"). */
function resetWireToAutomaticRoute(wire: WebviewWireModel): void {
  delete wire.points;
  selectedWireCorner = undefined;
  selectedWireSegment = undefined;
  persistState();
  render();
}

/** Roteia UMA vez desviando dos outros componentes e grava o resultado como cantos normais -- a
 * rota não muda mais sozinha depois disso (o roteador deixou de rodar a cada render). */
function routeWireAroundComponents(wire: WebviewWireModel): void {
  const routed = autoRoutedWirePoints(state.components, wire, state.topology.nodes);
  if (routed && routed.length > 0) wire.points = routed;
  else delete wire.points;
  selectedWireCorner = undefined;
  selectedWireSegment = undefined;
  persistState();
  render();
}

function removeWireRoutePoint(wire: WebviewWireModel, pointIndex: number): void {
  if (!wire.points?.length) return;
  const full = wirePolylinePoints(wire);
  if (pointIndex <= 0 || pointIndex >= full.length - 1) return;
  full.splice(pointIndex, 1);
  updateWireFromFullPath(wire, buildOrthogonalPath(full));
  selectedWireCorner = undefined;
  persistState();
  render();
}

/** "Ramo" de fio (canto ou segmento) capturado no início de um arrasto de GRUPO -- move junto com
 * componente(s) selecionado(s), qualquer que seja o elemento que o usuário agarrou pra iniciar o
 * arrasto (componente OU o próprio ramo). Mesmo espírito do `m_lineMoveList`/`m_compMoveList` do
 * SimulIDE real (`Component::mouseMoveEvent`): tudo que está selecionado se move pelo MESMO delta
 * contínuo do mouse, sem snap de grade durante o arrasto (só ao soltar, via `normalizeOrthogonalPath`
 * já embutido em `updateWireFromFullPath`). */
type GroupWireDragTarget =
  | { kind: "corner"; wireId: string; pointIndex: number; startFullPoints: Point[] }
  | { kind: "segment"; wireId: string; segmentIndex: number; startFullPoints: Point[] };

/** Ponta solta de um fio (índice 0 ou último de `wirePolylinePoints`, o pino real) nunca é alterada
 * de fato -- `moveOrthogonalWireCorner`/`moveOrthogonalWireSegment` podem tocar nela internamente,
 * mas `updateWireFromFullPath` já descarta índice 0/último do que é persistido (`slice(1,-1)`), então
 * ela sempre volta a refletir a posição REAL do pino no próximo render, atrelada ou não a um
 * componente que também esteja se movendo no mesmo arrasto. */
function currentGroupWireSelection(): GroupWireDragTarget | undefined {
  if (selectedWireSegment) {
    const wire = state.topology.conductors.find((entry) => entry.id === selectedWireSegment!.wireId);
    if (!wire) return undefined;
    return { kind: "segment", wireId: wire.id, segmentIndex: selectedWireSegment.segmentIndex, startFullPoints: wirePolylinePoints(wire) };
  }
  if (selectedWireCorner) {
    const wire = state.topology.conductors.find((entry) => entry.id === selectedWireCorner!.wireId);
    if (!wire) return undefined;
    return { kind: "corner", wireId: wire.id, pointIndex: selectedWireCorner.pointIndex, startFullPoints: wirePolylinePoints(wire) };
  }
  return undefined;
}

function applyGroupWireDelta(target: GroupWireDragTarget, dx: number, dy: number): void {
  const wire = state.topology.conductors.find((entry) => entry.id === target.wireId);
  if (!wire) return;
  if (target.kind === "corner") {
    const start = target.startFullPoints[target.pointIndex];
    if (!start) return;
    updateWireFromFullPath(wire, moveOrthogonalWireCorner(target.startFullPoints, target.pointIndex, { x: start.x + dx, y: start.y + dy }));
  } else {
    const from = target.startFullPoints[target.segmentIndex];
    const to = target.startFullPoints[target.segmentIndex + 1];
    if (!from || !to) return;
    const isHorizontal = Math.abs(from.y - to.y) < 0.5;
    const coordinate = isHorizontal ? from.y + dy : from.x + dx;
    updateWireFromFullPath(wire, moveOrthogonalWireSegment(target.startFullPoints, target.segmentIndex, coordinate));
  }
  updateWireVisual(wire.id);
}

/** Generaliza `GroupWireDragTarget` (que só cobre UM canto/segmento ativamente arrastado) pra TODA a
 * seleção múltipla de fios (`state.selectedWireIds`, populada por marquee/Ctrl+click) -- "selecionar
 * um componente E um fio inteiro (ou vários) e arrastar qualquer um dos dois move tudo junto"
 * (queixa real do usuário: antes só funcionava se o fio tivesse um canto/segmento individualmente
 * selecionado, nunca pra seleção de fio inteiro via marquee). Cada fio selecionado translada seus
 * pontos INTERNOS pelo delta; as duas extremidades reais (índice 0/último de `wirePolylinePoints`)
 * nunca entram aqui porque são sempre recalculadas dinamicamente da posição do pino/nó (ver
 * `wirePolylinePoints`) -- só o NÓ DE TOPOLOGIA em si precisa ser deslocado explicitamente quando
 * `movableTopologyNodeIds` confirma que TODOS os fios que o tocam também estão selecionados (senão
 * arrastaria um T inteiro por causa de só um dos ramos, rasgando os outros). `excludeWireId` evita
 * mover em dobro o fio cujo canto/segmento específico já está sendo arrastado por
 * `applyGroupWireDelta` (tratado à parte, com eixo/snap próprios). */
interface GroupMoveWireTargets {
  wires: { wireId: string; startFullPoints: Point[] }[];
  nodes: { nodeId: string; startX: number; startY: number }[];
}

function computeGroupMoveWireTargets(excludeWireId?: string, excludeNodeId?: string): GroupMoveWireTargets {
  const wireIds = new Set(state.selectedWireIds.filter((id) => id !== excludeWireId));
  const wires: GroupMoveWireTargets["wires"] = [];
  for (const wireId of wireIds) {
    const wire = state.topology.conductors.find((entry) => entry.id === wireId);
    if (!wire) continue;
    wires.push({ wireId, startFullPoints: wirePolylinePoints(wire) });
  }
  if (wires.length === 0) return { wires: [], nodes: [] };

  const snapshot = { components: state.components, wires: state.topology.conductors, nodes: state.topology.nodes };
  const movableNodeIds = movableTopologyNodeIds(snapshot, wireIds);
  const nodes: GroupMoveWireTargets["nodes"] = [];
  for (const nodeId of movableNodeIds) {
    if (nodeId === excludeNodeId) continue; // já sendo movido pelo arrasto direto da própria junção
    const node = state.topology.nodes.find((entry) => entry.id === nodeId);
    if (node) nodes.push({ nodeId, startX: node.position.x, startY: node.position.y });
  }
  return { wires, nodes };
}

function applyGroupMoveWireDelta(targets: GroupMoveWireTargets, dx: number, dy: number): void {
  for (const { wireId, startFullPoints } of targets.wires) {
    const wire = state.topology.conductors.find((entry) => entry.id === wireId);
    if (!wire || startFullPoints.length < 2) continue;
    const shifted = startFullPoints.map((point, index) =>
      index === 0 || index === startFullPoints.length - 1 ? point : { x: point.x + dx, y: point.y + dy }
    );
    updateWireFromFullPath(wire, shifted);
  }
  for (const { nodeId, startX, startY } of targets.nodes) {
    const node = state.topology.nodes.find((entry) => entry.id === nodeId);
    if (node) node.position = { x: startX + dx, y: startY + dy };
  }
  // Um fio pode ter as duas pontas em nós movidos (ex: dois nós private do mesmo ramo selecionado
  // junto) -- atualiza TODOS os fios afetados só depois de toda posição já ter sido escrita, nunca
  // intercalado, senão um fio leria a posição ANTIGA do segundo nó ainda não processado nesta rodada.
  const touchedWireIds = new Set(targets.wires.map((entry) => entry.wireId));
  for (const { nodeId } of targets.nodes) for (const wire of wiresByComponentId().get(nodeId) ?? []) touchedWireIds.add(wire.id);
  for (const wireId of touchedWireIds) updateWireVisual(wireId);
}

/** Fios e nós que se movem INTEIROS junto com um conjunto de componentes arrastados: um fio cujas
 * duas pontas estão no conjunto translada rígido (mantém a forma exata), e um nó é levado quando
 * tudo que chega nele também está sendo levado. O que liga o conjunto ao resto do circuito NÃO
 * entra aqui -- esses fios só ajustam a ponta (`resolveWirePath`), como no SimulIDE. */
interface CarriedTopology {
  wires: { wire: WebviewWireModel; startPoints: Point[] }[];
  nodes: { node: TopologyNode; startX: number; startY: number }[];
}

function computeCarriedTopology(componentIds: ReadonlySet<string>, skipWireIds: ReadonlySet<string>, skipNodeIds: ReadonlySet<string>): CarriedTopology {
  const byOwner = wiresByComponentId();
  const otherEnd = (wire: WebviewWireModel, ownerId: string): string =>
    endpointId(wire.from) === ownerId ? endpointId(wire.to) : endpointId(wire.from);
  // Maior conjunto de nós em que cada um só toca componentes arrastados ou outros nós do conjunto.
  const carriedNodeIds = new Set(state.topology.nodes.map((node) => node.id));
  for (let changed = true; changed;) {
    changed = false;
    for (const nodeId of [...carriedNodeIds]) {
      const touching = byOwner.get(nodeId) ?? [];
      const carried = touching.length > 0 && touching.every((wire) => {
        const other = otherEnd(wire, nodeId);
        return componentIds.has(other) || carriedNodeIds.has(other);
      });
      if (!carried) {
        carriedNodeIds.delete(nodeId);
        changed = true;
      }
    }
  }
  const moves = (ownerId: string): boolean => componentIds.has(ownerId) || carriedNodeIds.has(ownerId);
  const wires: CarriedTopology["wires"] = [];
  for (const wire of state.topology.conductors) {
    if (skipWireIds.has(wire.id) || !wire.points?.length) continue;
    if (moves(endpointId(wire.from)) && moves(endpointId(wire.to))) wires.push({ wire, startPoints: wire.points.map((point) => ({ ...point })) });
  }
  const nodes: CarriedTopology["nodes"] = [];
  for (const node of state.topology.nodes) {
    if (carriedNodeIds.has(node.id) && !skipNodeIds.has(node.id)) nodes.push({ node, startX: node.position.x, startY: node.position.y });
  }
  return { wires, nodes };
}

function updateJunctionVisual(nodeId: string, x: number, y: number): void {
  const group = wireLayerElement?.querySelector<SVGGElement>(`.wire-layer__junction[data-wire-id="${CSS.escape(nodeId)}"]`);
  for (const circle of Array.from(group?.querySelectorAll("circle") ?? [])) {
    circle.setAttribute("cx", String(x));
    circle.setAttribute("cy", String(y));
  }
}

function applyCarriedTopologyDelta(carried: CarriedTopology, dx: number, dy: number): void {
  for (const { wire, startPoints } of carried.wires) wire.points = translatePoints(startPoints, dx, dy);
  for (const { node, startX, startY } of carried.nodes) {
    node.position = { x: startX + dx, y: startY + dy };
    updateJunctionVisual(node.id, node.position.x, node.position.y);
  }
  for (const { node } of carried.nodes) updateWiresTouchingComponent(node.id);
}

/** Fim de um gesto que moveu pontas de fio (componente, nó, seta do teclado): grava nos fios
 * tocados a rota que está na tela, já sem cantos redundantes. Durante o gesto a rota é sempre
 * derivada do ponto de partida -- arrastar e voltar devolve a forma original, e só o que ficou ao
 * soltar vira definitivo. */
function bakeWiresTouching(ownerIds: readonly string[]): void {
  const byOwner = wiresByComponentId();
  const seen = new Set<string>();
  for (const ownerId of ownerIds) {
    for (const wire of byOwner.get(ownerId) ?? []) {
      if (seen.has(wire.id)) continue;
      seen.add(wire.id);
      const full = wirePolylinePoints(wire);
      if (full.length >= 2) updateWireFromFullPath(wire, full);
    }
  }
}

/** Reflete `component.x/y` (já atualizado pelo chamador) na posição DOM + reroteia os fios que
 * tocam esse componente -- versão reusável do que o loop principal de arrasto de componente já faz
 * inline, usada pelos gestos de arrasto de GRUPO iniciados pelo lado do FIO (`applyGroupWireDelta`
 * é o inverso: grupo iniciado pelo lado do componente). Recalcula o offset de rotação/flip a cada
 * chamada em vez de cachear -- poucos componentes num grupo misto, custo desprezível. */
function updateComponentPosition(component: WebviewComponentModel): void {
  const offset = componentDivOffset(component);
  const targetEl = componentElementsById.get(component.id);
  if (targetEl) {
    targetEl.style.left = `${component.x + offset.x}px`;
    targetEl.style.top = `${component.y + offset.y}px`;
  }
  updateWiresTouchingComponent(component.id);
}

/** Fonte única de verdade pra aplicar o delta de "arrasto de grupo" (componente(s) e/ou fio(s)
 * co-selecionados acompanhando o elemento que o usuário de fato agarrou -- componente, canto,
 * segmento ou junção) -- as 4 alças interativas que iniciam um arrasto (`renderWireCornerHandles`,
 * `renderWireSegmentHandles` x2 -- caso Shift+canto embutido e caso segmento direto --, o handler de
 * componente, e `renderJunction`) capturavam `groupComponentTargets`/`groupWireMoveTargets` no
 * início do gesto e repetiam EXATAMENTE este mesmo bloco de aplicação no `onMove` de cada uma.
 * Extraído aqui: cada chamador só precisa calcular `groupDx`/`groupDy` (delta do mouse desde o
 * início do gesto, já dividido pelo zoom) e delegar. */
function applyGroupTagAlongDelta(
  groupComponentTargets: { component: WebviewComponentModel; startX: number; startY: number }[],
  groupWireMoveTargets: GroupMoveWireTargets,
  groupDx: number,
  groupDy: number
): void {
  if (groupComponentTargets.length === 0 && groupWireMoveTargets.wires.length === 0) return;
  for (const groupTarget of groupComponentTargets) {
    groupTarget.component.x = groupTarget.startX + groupDx;
    groupTarget.component.y = groupTarget.startY + groupDy;
    updateComponentPosition(groupTarget.component);
  }
  applyGroupMoveWireDelta(groupWireMoveTargets, groupDx, groupDy);
}

function duplicateEditableEndpointForSegmentMove(
  fullPoints: Point[],
  segmentIndex: number
): { points: Point[]; segmentIndex: number } {
  const duplicated = fullPoints.map((point) => ({ ...point }));
  if (segmentIndex === 0 && duplicated.length >= 2) {
    duplicated.splice(0, 0, { ...duplicated[0]! });
    return { points: duplicated, segmentIndex: 1 };
  }
  if (segmentIndex === duplicated.length - 2 && duplicated.length >= 2) {
    duplicated.push({ ...duplicated[duplicated.length - 1]! });
  }
  return { points: duplicated, segmentIndex };
}

/** Fonte única de verdade pra ligar/desligar os 3 listeners de arrasto em `window`
 * (pointermove/pointerup/pointercancel) -- os 4 gestos de arrasto que tocam fio/junção (canto,
 * canto via Shift-no-segmento, segmento, junção) repetiam esta fiação idêntica, cada um com seu
 * próprio `finish` nomeado só pra poder se referenciar nos 3 listeners. `onFinish` roda uma única
 * vez, no primeiro de pointerup/pointercancel (`{once:true}` nos dois) -- cabe ao chamador limpar
 * sua própria referência de drag (`wireCornerDrag`/`wireSegmentDrag`/etc, cada uma de um tipo
 * diferente, por isso não dá pra generalizar esse pedaço aqui sem um genérico desnecessário) e
 * decidir persistir/suprimir o próximo clique. */
function startWireDragListeners(onMove: (event: PointerEvent) => void, onFinish: () => void): void {
  const finish = (): void => {
    window.removeEventListener("pointermove", onMove);
    window.removeEventListener("pointerup", finish);
    window.removeEventListener("pointercancel", finish);
    onFinish();
  };
  window.addEventListener("pointermove", onMove);
  window.addEventListener("pointerup", finish, { once: true });
  window.addEventListener("pointercancel", finish, { once: true });
}

function renderWireCornerHandles(wireLayer: SVGSVGElement, wire: WebviewWireModel, points: Point[]): void {
  if (points.length < 3) return;

  for (let index = 1; index < points.length - 1; index += 1) {
    const point = points[index]!;
    const handle = document.createElementNS(SVG_NS, "circle");
    handle.dataset.wireId = wire.id; // ver `updateWireVisual` -- marca de qual fio esta alça é
    handle.setAttribute("cx", String(point.x));
    handle.setAttribute("cy", String(point.y));
    handle.setAttribute("r", isWireCornerSelected(wire.id, index) ? "5.5" : "4");
    handle.setAttribute(
      "class",
      `wire-layer__corner-handle ${isWireCornerSelected(wire.id, index) ? "wire-layer__corner-handle--selected" : ""}`
    );
    handle.addEventListener("click", (event) => {
      event.stopPropagation();
      // Toggle de seleção múltipla é resolvido AQUI, fora de `handleWireGestureClick` -- é uma
      // preocupação ortogonal (seleção) à decisão "iniciar/terminar derivação" que a função unificada
      // cobre (ver seu docstring). `placingTypeId`/`suppressNextWireInteractionClick` já são
      // verificados lá dentro, não precisa duplicar aqui.
      if (!placingTypeId && !suppressNextWireInteractionClick && (event.shiftKey || event.ctrlKey || event.metaKey)) {
        toggleWireSelection(wire.id);
        persistState();
        render();
        return;
      }
      if (routePendingWireClick(event, handle)) return;
      handleWireGestureClick({ kind: "wire", wireId: wire.id, point });
    });
    handle.addEventListener("contextmenu", (event) => {
      if (!isWireSelected(wire.id) || !isWireCornerSelected(wire.id, index)) selectOnlyWireCorner(wire.id, index);
      persistState();
      render();
      showContextMenu(event, [
        { label: "Remover ponto de rota", onClick: () => removeWireRoutePoint(wire, index), disabled: !wire.points?.length },
        { label: "Rota direta (reta ou L)", onClick: () => resetWireToAutomaticRoute(wire), disabled: !wire.points?.length },
        { label: "Rotear desviando de componentes", onClick: () => routeWireAroundComponents(wire) },
        wireLineStyleMenu(wire),
        { kind: "separator" },
        { label: t("deleteSelectedItems"), onClick: () => deleteSelectedItems() },
      ]);
    });
    handle.addEventListener("pointerdown", (event) => {
      if (event.button !== 0 || state.pendingConnection) return;
      event.preventDefault();
      event.stopPropagation();
      if (event.shiftKey || event.ctrlKey || event.metaKey) return;

      const canvasEl = handle.closest<HTMLElement>(".canvas");
      if (!canvasEl) return;

      if (!isWireSelected(wire.id) || !isWireCornerSelected(wire.id, index)) {
        selectOnlyWireCorner(wire.id, index);
      }

      wireCornerDrag = {
        wireId: wire.id,
        pointIndex: index,
        startFullPoints: points.map((entry) => ({ ...entry })),
        moved: false,
      };
      // "Selecionar um ramo de fio + um dispositivo e mover juntos", começando o arrasto pelo
      // PRÓPRIO ramo: se `state.selectedComponentIds` já tinha componente(s) junto (seleção mista
      // prévia via marquee/shift-click -- `selectOnlyWireCorner` acima só reseta pra solo quando o
      // canto NÃO estava selecionado ainda), eles acompanham pelo mesmo delta. `groupWireMoveTargets`
      // (`wire.id` excluído -- este fio já está sendo movido pelo `wireCornerDrag` acima, com seu
      // próprio eixo/snap) cobre o caso GERAL: qualquer OUTRO fio inteiro co-selecionado (marquee)
      // também acompanha.
      const groupComponentTargets = getSelectedComponents().map((selected) => ({
        component: selected,
        startX: selected.x,
        startY: selected.y,
      }));
      const groupWireMoveTargets = computeGroupMoveWireTargets(wire.id);
      const groupStartClientX = event.clientX;
      const groupStartClientY = event.clientY;

      const onMove = (moveEvent: PointerEvent): void => {
        const drag = wireCornerDrag;
        if (!drag || drag.wireId !== wire.id || drag.pointIndex !== index) return;
        const wireToMove = state.topology.conductors.find((entry) => entry.id === drag.wireId);
        if (!wireToMove) return;
        const raw = eventToCanvasPoint(moveEvent, canvasEl);
        const step = moveEvent.shiftKey ? FINE_WIRE_STEP : WIRE_GRID_SIZE;
        const target = { x: snapCoordinate(raw.x, step), y: snapCoordinate(raw.y, step) };
        updateWireFromFullPath(wireToMove, moveOrthogonalWireCorner(drag.startFullPoints, drag.pointIndex, target));
        drag.moved = true;
        updateWireVisual(wire.id);
        const zoom = state.viewport.zoom || 1;
        applyGroupTagAlongDelta(
          groupComponentTargets,
          groupWireMoveTargets,
          (moveEvent.clientX - groupStartClientX) / zoom,
          (moveEvent.clientY - groupStartClientY) / zoom
        );
      };

      startWireDragListeners(onMove, () => {
        const drag = wireCornerDrag;
        wireCornerDrag = undefined;
        if (drag?.moved) {
          cleanWireVerticesAfterGesture(wire.id);
          persistState();
          suppressNextWireInteractionClick = true;
        }
      });
    });
    wireLayer.appendChild(handle);
  }
}

function renderWireSegmentHandles(wireLayer: SVGSVGElement, wire: WebviewWireModel, points: Point[]): void {
  if (points.length < 2) return;

  for (let index = 0; index < points.length - 1; index += 1) {
    const from = points[index]!;
    const to = points[index + 1]!;
    const isHorizontal = Math.abs(from.y - to.y) < 0.5;
    const isVertical = Math.abs(from.x - to.x) < 0.5;
    if (!isHorizontal && !isVertical) continue;

    if (isWireSegmentSelected(wire.id, index)) {
      const highlight = document.createElementNS(SVG_NS, "line");
      highlight.dataset.wireId = wire.id; // ver `updateWireVisual` -- marca de qual fio este realce é
      highlight.setAttribute("x1", String(from.x));
      highlight.setAttribute("y1", String(from.y));
      highlight.setAttribute("x2", String(to.x));
      highlight.setAttribute("y2", String(to.y));
      highlight.setAttribute("class", "wire-layer__segment-highlight");
      wireLayer.appendChild(highlight);
    }

    const handle = document.createElementNS(SVG_NS, "line");
    handle.dataset.wireId = wire.id; // ver `updateWireVisual` -- marca de qual fio esta alça é
    handle.setAttribute("x1", String(from.x));
    handle.setAttribute("y1", String(from.y));
    handle.setAttribute("x2", String(to.x));
    handle.setAttribute("y2", String(to.y));
    handle.setAttribute(
      "class",
      `wire-layer__segment-handle ${isHorizontal ? "wire-layer__segment-handle--horizontal" : "wire-layer__segment-handle--vertical"}`
    );
    handle.addEventListener("click", (event) => {
      event.stopPropagation();
      if (!placingTypeId && !suppressNextWireInteractionClick && (event.shiftKey || event.ctrlKey || event.metaKey)) {
        toggleWireSelection(wire.id);
        persistState();
        render();
        return;
      }

      if (routePendingWireClick(event, handle)) return;
      const canvasEl = handle.closest<HTMLElement>(".canvas");
      if (!canvasEl) return;
      const clickPoint = eventToCanvasPoint(event, canvasEl);
      const cornerIndex = wireConnectCornerIndexLikeSimulIDE(points, index, clickPoint);
      const target =
        cornerIndex !== undefined ? points[cornerIndex]! : nearestSnappedPointOnOrthogonalSegment(clickPoint, from, to, WIRE_GRID_SIZE);
      handleWireGestureClick({ kind: "wire", wireId: wire.id, point: target });
    });
    handle.addEventListener("contextmenu", (event) => {
      if (!isWireSelected(wire.id) || !isWireSegmentSelected(wire.id, index)) selectOnlyWire(wire.id, index);
      persistState();
      render();
      showContextMenu(event, [
        { label: "Rota direta (reta ou L)", onClick: () => resetWireToAutomaticRoute(wire), disabled: !wire.points?.length },
        { label: "Rotear desviando de componentes", onClick: () => routeWireAroundComponents(wire) },
        wireLineStyleMenu(wire),
        { kind: "separator" },
        { label: t("deleteSelectedItems"), onClick: () => deleteSelectedItems() },
      ]);
    });
    handle.addEventListener("pointerdown", (event) => {
      if (event.button !== 0 || state.pendingConnection) return;
      event.preventDefault();
      event.stopPropagation();
      if (event.shiftKey || event.ctrlKey || event.metaKey) return;

      const canvasEl = handle.closest<HTMLElement>(".canvas");
      if (!canvasEl) return;
      const startPoint = eventToCanvasPoint(event, canvasEl);
      const cornerIndex = event.shiftKey ? wireCornerIndexNearSegmentPoint(points, index, startPoint) : undefined;

      if (cornerIndex !== undefined) {
        if (!isWireSelected(wire.id) || !isWireCornerSelected(wire.id, cornerIndex)) {
          selectOnlyWireCorner(wire.id, cornerIndex);
        }

        wireCornerDrag = {
          wireId: wire.id,
          pointIndex: cornerIndex,
          startFullPoints: points.map((entry) => ({ ...entry })),
          moved: false,
        };
        const groupComponentTargets = getSelectedComponents().map((selected) => ({
          component: selected,
          startX: selected.x,
          startY: selected.y,
        }));
        const groupWireMoveTargets = computeGroupMoveWireTargets(wire.id);
        const groupStartClientX = event.clientX;
        const groupStartClientY = event.clientY;

        const onCornerMove = (moveEvent: PointerEvent): void => {
          const drag = wireCornerDrag;
          if (!drag || drag.wireId !== wire.id || drag.pointIndex !== cornerIndex) return;
          const wireToMove = state.topology.conductors.find((entry) => entry.id === drag.wireId);
          if (!wireToMove) return;
          const raw = eventToCanvasPoint(moveEvent, canvasEl);
          const step = moveEvent.shiftKey ? FINE_WIRE_STEP : WIRE_GRID_SIZE;
          const target = { x: snapCoordinate(raw.x, step), y: snapCoordinate(raw.y, step) };
          updateWireFromFullPath(wireToMove, moveOrthogonalWireCorner(drag.startFullPoints, drag.pointIndex, target));
          drag.moved = true;
          updateWireVisual(wire.id);
          const zoom = state.viewport.zoom || 1;
          applyGroupTagAlongDelta(
            groupComponentTargets,
            groupWireMoveTargets,
            (moveEvent.clientX - groupStartClientX) / zoom,
            (moveEvent.clientY - groupStartClientY) / zoom
          );
        };

        startWireDragListeners(onCornerMove, () => {
          const drag = wireCornerDrag;
          wireCornerDrag = undefined;
          if (drag?.moved) {
            cleanWireVerticesAfterGesture(wire.id);
            persistState();
            suppressNextWireInteractionClick = true;
          }
        });
        return;
      }

      if (!isWireSelected(wire.id) || !isWireSegmentSelected(wire.id, index)) {
        selectOnlyWire(wire.id, index);
      }

      const prepared = duplicateEditableEndpointForSegmentMove(points, index);
      wireSegmentDrag = {
        wireId: wire.id,
        segmentIndex: prepared.segmentIndex,
        axis: isHorizontal ? "y" : "x",
        startFullPoints: prepared.points,
        moved: false,
      };
      const groupComponentTargets = getSelectedComponents().map((selected) => ({
        component: selected,
        startX: selected.x,
        startY: selected.y,
      }));
      const groupWireMoveTargets = computeGroupMoveWireTargets(wire.id);
      const groupStartClientX = event.clientX;
      const groupStartClientY = event.clientY;

      const onMove = (moveEvent: PointerEvent): void => {
        const drag = wireSegmentDrag;
        // `prepared.segmentIndex` pode diferir de `index` quando o segmento arrastado é o primeiro
        // (duplicateEditableEndpointForSegmentMove insere um ponto duplicado antes e desloca o índice
        // de 0 pra 1) -- comparar contra `prepared.segmentIndex`, não `index` original.
        if (!drag || drag.wireId !== wire.id || drag.segmentIndex !== prepared.segmentIndex) return;
        const wireToMove = state.topology.conductors.find((entry) => entry.id === drag.wireId);
        if (!wireToMove) return;
        const current = eventToCanvasPoint(moveEvent, canvasEl);
        const step = moveEvent.shiftKey ? FINE_WIRE_STEP : WIRE_GRID_SIZE;
        const coordinate = drag.axis === "y" ? snapCoordinate(current.y, step) : snapCoordinate(current.x, step);
        updateWireFromFullPath(
          wireToMove,
          moveOrthogonalWireSegment(drag.startFullPoints, drag.segmentIndex, coordinate)
        );
        drag.moved = true;
        selectedWireSegment = { wireId: wire.id, segmentIndex: drag.segmentIndex };
        updateWireVisual(wire.id);
        const zoom = state.viewport.zoom || 1;
        applyGroupTagAlongDelta(
          groupComponentTargets,
          groupWireMoveTargets,
          (moveEvent.clientX - groupStartClientX) / zoom,
          (moveEvent.clientY - groupStartClientY) / zoom
        );
      };

      startWireDragListeners(onMove, () => {
        const drag = wireSegmentDrag;
        wireSegmentDrag = undefined;
        if (drag?.moved) {
          cleanWireVerticesAfterGesture(wire.id);
          persistState();
          suppressNextWireInteractionClick = true;
        }
      });
    });
    wireLayer.appendChild(handle);
  }
}

function pendingConnectionPosition(): Point | undefined {
  const pending = state.pendingConnection;
  if (!pending) return undefined;
  if (pending.kind === "wire") return pending.point;
  const component = state.components.find((item) => item.id === pending.componentId);
  return component && pinScenePosition(component, pending.pinId);
}

/** Polilinha do rascunho já simplificada -- ponto a ponto o que `finishWireDraft` gravaria. */
function pendingWirePreviewPoints(): Point[] {
  return wireDraft && state.pendingConnection ? simplifyWirePath(wireDraftPath(wireDraft)) : [];
}

/** `render()` limpa a camada de fios; recoloca a pré-visualização e a marca de junção. */
function renderPendingWirePreview(): void {
  refreshPendingWirePreview();
  refreshWireDockMarker();
}

function refreshPendingWirePreview(): void {
  const wireLayer = wireLayerElement ?? document.querySelector<SVGSVGElement>(".wire-layer");
  if (!wireLayer) return;
  let polyline = wireLayer.querySelector<SVGPolylineElement>('polyline[data-wire-preview="pending"]');
  const points = pendingWirePreviewPoints();
  if (points.length < 2) {
    polyline?.remove();
    return;
  }
  if (!polyline) {
    polyline = document.createElementNS(SVG_NS, "polyline");
    polyline.dataset.wirePreview = "pending";
    polyline.setAttribute("class", "wire-layer__wire wire-layer__wire--preview");
    wireLayer.appendChild(polyline);
  }
  setPolylinePoints(polyline, points);
}

function selectedWireSegmentInfo():
  | { wire: WebviewWireModel; from: Point; to: Point; axis: "x" | "y"; segmentIndex: number }
  | undefined {
  normalizeSelectedWireSegment();
  if (!selectedWireSegment) return undefined;
  const wire = state.topology.conductors.find((entry) => entry.id === selectedWireSegment?.wireId);
  if (!wire) return undefined;
  const points = wirePolylinePoints(wire);
  const from = points[selectedWireSegment.segmentIndex];
  const to = points[selectedWireSegment.segmentIndex + 1];
  if (!from || !to) return undefined;
  if (Math.abs(from.y - to.y) < 0.5) return { wire, from, to, axis: "y", segmentIndex: selectedWireSegment.segmentIndex };
  if (Math.abs(from.x - to.x) < 0.5) return { wire, from, to, axis: "x", segmentIndex: selectedWireSegment.segmentIndex };
  return undefined;
}

function moveSelectedWireSegmentByArrow(key: string, step: number): boolean {
  const info = selectedWireSegmentInfo();
  if (!info) return false;
  if (info.segmentIndex <= 0 || info.segmentIndex >= wirePolylinePoints(info.wire).length - 2) return false;

  const currentCoordinate = info.axis === "y" ? info.from.y : info.from.x;
  const delta =
    info.axis === "y"
      ? key === "ArrowUp"
        ? -step
        : key === "ArrowDown"
          ? step
          : undefined
      : key === "ArrowLeft"
        ? -step
        : key === "ArrowRight"
          ? step
          : undefined;
  if (delta === undefined) return false;

  updateWireFromFullPath(info.wire, moveOrthogonalWireSegment(wirePolylinePoints(info.wire), info.segmentIndex, currentCoordinate + delta));
  persistState();
  render();
  return true;
}

function moveSelectedWireCornerByArrow(key: string, step: number): boolean {
  normalizeSelectedWireCorner();
  if (!selectedWireCorner) return false;
  const wire = state.topology.conductors.find((entry) => entry.id === selectedWireCorner?.wireId);
  if (!wire) return false;

  const points = wirePolylinePoints(wire);
  const current = points[selectedWireCorner.pointIndex];
  if (!current) return false;

  const delta =
    key === "ArrowUp"
      ? { x: 0, y: -step }
      : key === "ArrowDown"
        ? { x: 0, y: step }
        : key === "ArrowLeft"
          ? { x: -step, y: 0 }
          : key === "ArrowRight"
            ? { x: step, y: 0 }
            : undefined;
  if (!delta) return false;

  updateWireFromFullPath(
    wire,
    moveOrthogonalWireCorner(points, selectedWireCorner.pointIndex, { x: current.x + delta.x, y: current.y + delta.y })
  );
  persistState();
  render();
  return true;
}

/** Move todos os componentes selecionados por `step` px na direção da tecla de seta -- mesmo padrão
 * do SimulIDE (`Component::keyPressEvent` com `GRID_SIZE` step). Posições são puramente visuais:
 * nenhuma notificação pro Core (o Core não usa coordenadas xy). Retorna `false` se nada foi movido. */
function moveSelectedComponentsByArrow(key: string, step: number): boolean {
  const components = getSelectedComponents();
  const labels = getSelectedTextLabels();
  if (components.length === 0 && labels.length === 0) return false;
  const dx = key === "ArrowLeft" ? -step : key === "ArrowRight" ? step : 0;
  const dy = key === "ArrowUp" ? -step : key === "ArrowDown" ? step : 0;
  if (dx === 0 && dy === 0) return false;
  for (const component of components) {
    component.x += dx;
    component.y += dy;
  }
  // Rótulo cujo COMPONENTE dono já está entre os selecionados/movidos acima é pulado -- mover o
  // componente já arrasta o rótulo junto (posição dele é `component.x/y` + offset PRÓPRIO, nunca
  // absoluta) -- mover os dois somaria o delta 2x (bug de "double move").
  const movedComponentIds = new Set(components.map((component) => component.id));
  for (const { component, kind } of labels) {
    if (movedComponentIds.has(component.id)) continue;
    const offset = externalLabelOffset(component, kind);
    setExternalLabelLayout(component, kind, { x: offset.x + dx, y: offset.y + dy });
  }
  if (subcircuitEditorMode === "circuit") bakeWiresTouching(components.map((component) => component.id));
  persistState();
  render();
  return true;
}

function pinScenePosition(component: WebviewComponentModel, pinId: string): Point | undefined {
  const pinIndex = component.pins.findIndex((pin) => pin.id === pinId);
  if (pinIndex < 0) return undefined;
  const local = componentPinLocalPosition(component, pinIndex);
  return { x: component.x + local.x, y: component.y + local.y };
}

/** Depois de soltar um arrasto de componente, verifica se algum dos pinos dele agora encosta
 * EXATAMENTE (não só "perto") em cima de um fio que ainda não toca esse componente -- se sim, cria a
 * junção automaticamente, igual ao clique-pra-derivar. Corrige "parece
 * conectado mas não está" ao arrastar um componente por cima de um fio existente. Tolerância pequena
 * de propósito (só overlap real, não "nas redondezas") -- diferente do hit-test de clique explícito
 * (`WIRE_GRID_SIZE`), já que este gatilho é automático/passivo, não uma ação deliberada do usuário. */
function maybeAutoJunctionForDraggedComponents(componentIds: string[]): void {
  let connectedAny = false;
  try {
    autoJunctionPass(componentIds, () => { connectedAny = true; });
  } finally {
    if (connectedAny) {
      persistState();
      render();
    }
  }
}

function autoJunctionPass(componentIds: string[], onConnected: () => void): void {
  for (const componentId of componentIds) {
    const component = state.components.find((entry) => entry.id === componentId);
    if (!component) continue;
    const touchingWireIds = new Set(
      state.topology.conductors.filter((wire) => endpointId(wire.from) === componentId || endpointId(wire.to) === componentId).map((wire) => wire.id)
    );
    for (const pin of component.pins) {
      const pinPos = pinScenePosition(component, pin.id);
      if (!pinPos) continue;

      let matchedWire: WebviewWireModel | undefined;
      let matchedTarget: Point | undefined;
      for (const candidate of wireSpatialIndex.queryPoint(pinPos, 0.5)) {
        if (touchingWireIds.has(candidate.wireId)) continue;
        const wire = state.topology.conductors.find((entry) => entry.id === candidate.wireId);
        if (!wire) continue;
        const from = candidate.from;
        const to = candidate.to;
        const isHorizontal = Math.abs(from.y - to.y) < 0.5;
        const isVertical = Math.abs(from.x - to.x) < 0.5;
        if (!isHorizontal && !isVertical) continue;
        const projected = nearestPointOnOrthogonalSegment(pinPos, from, to);
        if (Math.hypot(projected.x - pinPos.x, projected.y - pinPos.y) < 0.5) {
          matchedWire = wire;
          matchedTarget = projected;
          break;
        }
      }
      if (!matchedWire || !matchedTarget) continue;

      if (applyLocalConnection({ kind: "pin", componentId, pinId: pin.id }, { kind: "wire", wireId: matchedWire.id, point: matchedTarget }, [])) onConnected();
      touchingWireIds.add(matchedWire.id); // não tenta o mesmo fio de novo pra outro pino desta mesma passada
    }
  }
}

let wiresByComponentCacheKey = "";
let wiresByComponentCache = new Map<string, WebviewWireModel[]>();

function wiresByComponentId(): Map<string, WebviewWireModel[]> {
  const key = state.topology.conductors.map((wire) => `${wire.id}:${endpointId(wire.from)}>${endpointId(wire.to)}`).join("|");
  if (key === wiresByComponentCacheKey) return wiresByComponentCache;
  const next = new Map<string, WebviewWireModel[]>();
  for (const wire of state.topology.conductors) {
    const fromKey = endpointId(wire.from);
    const toKey = endpointId(wire.to);
    const fromList = next.get(fromKey) ?? [];
    fromList.push(wire);
    next.set(fromKey, fromList);
    if (toKey !== fromKey) {
      const toList = next.get(toKey) ?? [];
      toList.push(wire);
      next.set(toKey, toList);
    }
  }
  wiresByComponentCacheKey = key;
  wiresByComponentCache = next;
  return next;
}

/** Mantém o índice espacial igual ao que está desenhado. Arrastes redesenham o fio sem passar
 * pelo `render()` completo; com o índice velho, o fio recém-movido deixava de atrair um fio em
 * desenho (a marca de junção não aparecia onde o clique de fato conectaria). */
function syncWireSpatialIndex(wireId: string, points: Point[]): void {
  const signature = points.map((point) => `${point.x},${point.y}`).join(";");
  if (wireSpatialSignatures.get(wireId) === signature) return;
  wireSpatialIndex.upsertWire(wireId, points);
  wireSpatialSignatures.set(wireId, signature);
}

function updateWiresTouchingComponent(componentId: string): void {
  for (const wire of wiresByComponentId().get(componentId) ?? []) {
    // Lookup O(1) via `wirePolylineElementsById` (UI-2/UI-3) em vez de `querySelector` -- percorrido
    // uma vez por fio tocado a cada `pointermove` de um arrasto de componente, potencialmente muitas
    // vezes por segundo em circuitos grandes.
    const polyline = wirePolylineElementsById.get(wire.id);
    if (!polyline) continue;
    const points = wirePolylinePoints(wire);
    if (points.length < 2) continue;
    syncWireSpatialIndex(wire.id, points);
    const outline = wireOutlineElementsById.get(wire.id);
    if (outline) {
      setPolylinePoints(outline, points);
      outline.setAttribute("class", wireClass(wire, true));
    }
    setPolylinePoints(polyline, points);
    polyline.setAttribute("class", wireClass(wire));
  }
}

/** Atualização de UM fio (polyline + suas próprias alças/realces) sem tocar em nenhum outro fio ou
 * componente -- chamado a cada `pointermove` de um arrasto de canto/segmento de fio (UI-2/UI-3) em
 * vez do `render()` completo de sempre, que reconstruía TODO o canvas (todos os componentes E todos
 * os fios) a cada pixel de movimento do mouse. As alças/realces deste fio são marcadas com
 * `dataset.wireId` (ver `renderWireCornerHandles`/`renderWireSegmentHandles`) -- removidas e
 * reconstruídas do zero aqui (elas têm listener próprio capturando `points` da posição atual, então
 * "atualizar" em vez de recriar exigiria reatribuir os 5 listeners também; reconstruir só ESTE fio é
 * barato o bastante, o caro era reconstruir os OUTROS fios/componentes junto). */
function updateWireVisual(wireId: string): void {
  const wire = state.topology.conductors.find((entry) => entry.id === wireId);
  const wireLayer = document.querySelector<SVGSVGElement>(".wire-layer");
  if (!wire || !wireLayer) return;
  const points = wirePolylinePoints(wire);

  for (const child of Array.from(wireLayer.children)) {
    if (child instanceof SVGPolylineElement) continue; // polyline reaproveitado abaixo, nunca removido aqui
    if (child instanceof SVGElement && child.dataset.wireId === wireId) child.remove();
  }

  const polyline = wirePolylineElementsById.get(wireId);
  if (points.length < 2 || !polyline) return;
  syncWireSpatialIndex(wireId, points);
  const stroke = wire.lineClass ? ipdLineStroke(wire.lineClass) : undefined;
  let outline = wireOutlineElementsById.get(wireId);
  if (stroke?.double) {
    if (!outline) {
      outline = document.createElementNS(SVG_NS, "polyline");
      outline.dataset.wireId = wire.id;
      outline.style.pointerEvents = "none";
      wireOutlineElementsById.set(wireId, outline);
    }
    setPolylinePoints(outline, points);
    outline.setAttribute("class", wireClass(wire, true));
    wireLayer.insertBefore(outline, polyline);
  } else if (outline) {
    outline.remove();
    wireOutlineElementsById.delete(wireId);
    outline = undefined;
  }
  setPolylinePoints(polyline, points);
  polyline.setAttribute("class", wireClass(wire));
  renderWireLineGlyphs(wireLayer, wire, points);
  renderWireSegmentHandles(wireLayer, wire, points);
  renderWireCornerHandles(wireLayer, wire, points);
}

function numericReadout(component: WebviewComponentModel): number | undefined {
  const readout = readoutsByComponentId[runtimeComponentIdForSceneItem(component)];
  return typeof readout === "number" ? readout : undefined;
}

function voltageAtComponentPin(componentId: string, pinId: string): number | undefined {
  const runtimeComponentId = subcircuitEditorMode === "hmi"
    ? hmiSceneCache?.sourceByElementId.get(componentId) ?? componentId
    : componentId;
  for (const wire of state.topology.conductors) {
    const touchesFrom = endpointId(wire.from) === runtimeComponentId && endpointPinId(wire.from) === pinId;
    const touchesTo = endpointId(wire.to) === runtimeComponentId && endpointPinId(wire.to) === pinId;
    if (!touchesFrom && !touchesTo) continue;
    const voltage = voltagesByWireId[wire.id];
    if (typeof voltage === "number" && Number.isFinite(voltage)) return voltage;
  }
  return undefined;
}

/** Replica a indicação mecânica de `DcMotor::paint()` do SimulIDE: o ponteiro gira na velocidade
 * nominal escalada pela tensão e a cor informa o sentido. Uma inércia visual curta evita que PWM
 * pareça liga/desliga a cada amostra de telemetria (o motor físico também não perde velocidade a
 * cada nível baixo do PWM). Pause não avança o ângulo; Stop limpa os mapas no handler de status. */
function animateDcMotors(nowMs: number): void {
  const previousMs = dcMotorLastAnimationMs ?? nowMs;
  const dtSeconds = Math.min(0.1, Math.max(0, (nowMs - previousMs) / 1000));
  dcMotorLastAnimationMs = nowMs;

  for (const component of activeSceneComponents()) {
    if (component.typeId !== "outputs.dc_motor") continue;
    const left = voltageAtComponentPin(component.id, "pin-1");
    const right = voltageAtComponentPin(component.id, "pin-2");
    const terminalVoltage = left !== undefined && right !== undefined ? left - right : 0;
    const nominalVoltage = 5;
    const nominalRpm = 60;
    const targetRatio = clampNumber(terminalVoltage / nominalVoltage, -4, 4);
    let speedRatio = dcMotorSpeedRatios.get(component.id) ?? 0;
    if (simulationStatus === "running") {
      const timeConstant = Math.abs(targetRatio) > Math.abs(speedRatio) ? 0.15 : 0.8;
      const alpha = 1 - Math.exp(-dtSeconds / timeConstant);
      speedRatio += (targetRatio - speedRatio) * alpha;
      if (Math.abs(speedRatio) < 0.001 && Math.abs(targetRatio) < 0.001) speedRatio = 0;
      dcMotorSpeedRatios.set(component.id, speedRatio);
      const nextAngle = (dcMotorAnglesDeg.get(component.id) ?? 0) + speedRatio * nominalRpm * 6 * dtSeconds;
      dcMotorAnglesDeg.set(component.id, ((nextAngle % 360) + 360) % 360);
    }

    const element = componentElementsById.get(component.id);
    const rotor = element?.querySelector<SVGElement>(".dc-motor-rotor");
    if (!element || !rotor) continue;
    const angle = dcMotorAnglesDeg.get(component.id) ?? 0;
    rotor.setAttribute("transform", `rotate(${angle.toFixed(2)} 40 33)`);
    const moving = Math.abs(speedRatio) >= 0.01 && simulationStatus !== "stopped";
    element.classList.toggle("dc-motor--running-forward", moving && speedRatio > 0);
    element.classList.toggle("dc-motor--running-reverse", moving && speedRatio < 0);
    element.title = `${component.label} (${component.typeId})\n${moving ? `${Math.abs(speedRatio * nominalRpm).toFixed(1)} RPM` : "0 RPM"}`;
  }
  requestAnimationFrame(animateDcMotors);
}

/** `LedBase::getColor()` real (`ledbase.cpp:144-180`) COM `bright=255` (máximo) -- a cor "acesa" de
 * verdade pra cada opção do catálogo, sem o ramo `m_overBright` (só alcançável no modo pausa-debug
 * do SimulIDE real, que este projeto não replica). */
function ledLitColor(colorName: string): { r: number; g: number; b: number } {
  const b = 255;
  const secL = Math.floor(b / 3);
  const secH = Math.floor(b / 2);
  const secX = Math.floor((b * 2) / 3);
  switch (colorName) {
    case "Red": return { r: b, g: secH, b: secH };
    case "Green": return { r: secL, g: b, b: secL };
    case "Blue": return { r: secH, g: secH, b };
    case "Orange": return { r: b, g: secX, b: secL };
    case "Purple": return { r: b, g: secL, b };
    case "White": return { r: b, g: b, b };
    default: return { r: b, g: b, b: secL }; // Yellow e cor desconhecida, mesmo default de LedBase::setColorStr
  }
}

/** Cinza estático de sempre (era o `#3a3a3a` hardcoded no catálogo antes deste componente ganhar
 * cor dinâmica) -- usado como PISO em `bright=0`, nunca preto puro. `getColor()` real do SimulIDE
 * vai a preto quando `bright=0` (secL/secH/secX todos 0), o que é fiel ao app real mas, testado na
 * prática pelo usuário, deixava a seta ânodo/cátodo do símbolo ilegível (some contra o círculo de
 * fundo preto) -- sem esse piso não dava mais pra ver a polaridade do LED no schematic quando
 * apagado, regressão real. Interpola LINEARMENTE deste cinza até `ledLitColor()` conforme o brilho
 * sobe, preservando a legibilidade do símbolo em qualquer corrente. */
const kLedOffGray = { r: 0x3a, g: 0x3a, b: 0x3a };

function ledColorHex(colorName: string, brightRatio: number): string {
  const t = Math.max(0, Math.min(1, brightRatio));
  const lit = ledLitColor(colorName);
  const mix = (off: number, on: number) => Math.round(off + (on - off) * t);
  const hex = (n: number) => Math.max(0, Math.min(255, n)).toString(16).padStart(2, "0");
  return `#${hex(mix(kLedOffGray.r, lit.r))}${hex(mix(kLedOffGray.g, lit.g))}${hex(mix(kLedOffGray.b, lit.b))}`;
}

/** `eLed::updateBright()` real (`e-led.cpp:94-119`): brilho = sqrt(corrente/maxCurrent). Em Pause,
 * preserva a última corrente recebida como um snapshot; somente Stop força brilho zero.
 * `DiodeLegArray` (Core) ainda não modela `MaxCurrent` como propriedade
 * editável -- usa o mesmo default 30mA de `eLed::eLed()` (`e-led.cpp:16`), documentado aqui em vez de
 * escondido. `outputs.led` (1 perna) e `outputs.led_bar` com `size:1` (2026-07-18) têm
 * `readoutFormat`/telemetria (ver `DiodeLegArray.hpp`) -- `led_bar` com `size>1` cai em `readout`
 * `undefined`, tratado abaixo como corrente 0 (apagado), sem regressão. */
function ledFillForReadout(colorName: string, readout: number | undefined): string {
  const current = shouldRenderSimulationSnapshot(simulationStatus) ? Math.abs(readout ?? 0) : 0;
  const kMaxCurrent = 0.03;
  const brightRatio = current > 0 ? Math.sqrt(current / kMaxCurrent) : 0;
  return ledColorHex(colorName, brightRatio);
}

function ledFillFor(component: WebviewComponentModel): string {
  const colorName = typeof component.properties.color === "string" ? component.properties.color : "Yellow";
  return ledFillForReadout(colorName, numericReadout(component));
}

/** ABI v2 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec): consulta `interactionKind` do catálogo (vindo do
 * Core via `getPropertySchemas`) em vez de checar typeId -- fallback legado só pra typeId sem o
 * campo declarado ainda (catálogo não carregou do Core). */
function interactionKindFor(typeId: string): InteractionKindEntry {
  const declared = catalogEntryFor(typeId)?.interactionKind;
  if (declared) return declared;
  if (typeId === "switches.push") return "momentary";
  if (typeId === "switches.switch" || typeId === "switches.switch_dip") return "toggle";
  return "none";
}

function viewSpecInteractionFor<K extends ViewSpecInteraction["kind"]>(
  typeId: string,
  kind: K
): Extract<ViewSpecInteraction, { kind: K }> | undefined {
  const interactions = catalogEntryFor(typeId)?.package?.viewSpec?.interaction;
  if (!interactions) return undefined;
  return Object.values(interactions).find(
    (entry): entry is Extract<ViewSpecInteraction, { kind: K }> => entry.kind === kind
  );
}

function mapLinear(value: number, from: [number, number], to: [number, number]): number {
  if (from[0] === from[1]) return to[0];
  const t = (value - from[0]) / (from[1] - from[0]);
  return to[0] + t * (to[1] - to[0]);
}

function clampNumber(value: number, min: number, max: number): number {
  return Math.max(min, Math.min(max, value));
}

function numericComponentProperty(component: WebviewComponentModel, prop: string | undefined, fallback: number): number {
  if (!prop) return fallback;
  const value = Number(component.properties[prop]);
  return Number.isFinite(value) ? value : fallback;
}

function resolvedAngularDial(
  component: WebviewComponentModel,
  interaction: Extract<ViewSpecInteraction, { kind: "dragAngular" }>
): {
  minimum: number;
  maximum: number;
  step: number;
  positions: number;
  minimumAngleDeg: number;
  maximumAngleDeg: number;
  clamp: boolean;
} {
  const limit = interaction.limits
    ? catalogEntryFor(component.typeId)?.package?.viewSpec?.limits?.[interaction.limits]
    : undefined;
  const minimum = limit?.minProp
    ? numericComponentProperty(component, limit.minProp, limit.min ?? 0)
    : (limit?.min ?? 0);
  const maximum = limit?.maxProp
    ? numericComponentProperty(component, limit.maxProp, limit.max ?? 1000)
    : (limit?.max ?? 1000);
  const fallbackPositions = interaction.stepsPerRev ?? 1000;
  const positions = Math.max(1, Math.round(numericComponentProperty(component, interaction.stepsPerRevProp, fallbackPositions)));
  return {
    minimum,
    maximum,
    step: limit?.step ?? 0,
    positions,
    minimumAngleDeg: limit?.minAngleDeg ?? -150,
    maximumAngleDeg: limit?.maxAngleDeg ?? 150,
    clamp: limit?.clamp !== false,
  };
}

function patchDialIndicator(
  componentElement: HTMLElement,
  interaction: Extract<ViewSpecInteraction, { kind: "dragAngular" }>,
  value: number,
  range: ReturnType<typeof resolvedAngularDial>
): void {
  const angle = mapLinear(value, [range.minimum, range.maximum], [range.minimumAngleDeg, range.maximumAngleDeg]);
  componentElement.querySelectorAll<SVGElement>(".encoder-indicator, .encoder-indicator-halo").forEach((indicator) => {
    indicator.setAttribute("transform", `rotate(${angle}, ${interaction.cx}, ${interaction.cy})`);
  });
  const hitZone = componentElement.querySelector<SVGElement>(".viewspec-interaction-dragAngular");
  hitZone?.setAttribute("aria-valuenow", String(value));
}

/** Atualiza apenas o texto já montado; render() no meio do pointer capture desmontaria o SVG do dial. */
function patchDialLabel(component: WebviewComponentModel): void {
  const label = document.querySelector<HTMLElement>(
    `.component-floating-label[data-component-id="${component.id}"][data-label-kind="dial"]`
  );
  const text = dialLabelText(component);
  if (label && text !== undefined) label.textContent = text;
}

function activateOnlyDial(component: WebviewComponentModel, hitZone: Element | null): void {
  clearSelection();
  activeDialComponentId = component.id;
  hitZone?.classList.add("dial-control-focused");
  if (hitZone instanceof SVGElement || hitZone instanceof HTMLElement) {
    hitZone.setAttribute("tabindex", "0");
    hitZone.focus({ preventScroll: true });
  }
}

function setDialValue(
  component: WebviewComponentModel,
  interaction: Extract<ViewSpecInteraction, { kind: "dragAngular" }>,
  componentElement: HTMLElement,
  value: number,
  preview: boolean
): void {
  component.properties[interaction.prop] = value;
  const range = resolvedAngularDial(component, interaction);
  if (range.clamp) {
    patchDialIndicator(componentElement, interaction, value, range);
  } else {
    const angle = ((((value % range.positions) + range.positions) % range.positions) / range.positions) * 360;
    componentElement.querySelectorAll<SVGElement>(".encoder-indicator, .encoder-indicator-halo").forEach((indicator) => {
      indicator.setAttribute("transform", `rotate(${angle}, ${interaction.cx}, ${interaction.cy})`);
    });
    componentElement.querySelector<SVGElement>(".viewspec-interaction-dragAngular")
      ?.setAttribute("aria-valuenow", String(value));
  }
  patchDialLabel(component);
  send({
    version: WEBVIEW_MESSAGE_VERSION,
    type: preview ? "requestPreviewProperty" : "requestUpdateProperty",
    componentId: component.id,
    name: interaction.prop,
    value,
  });
}

function stepFocusedDial(direction: 1 | -1, fine: boolean): boolean {
  if (!activeDialComponentId) return false;
  const component = activeSceneComponents().find((entry) => entry.id === activeDialComponentId);
  const componentElement = component ? componentElementsById.get(component.id) : undefined;
  const interaction = component ? viewSpecInteractionFor(component.typeId, "dragAngular") : undefined;
  if (!component || !componentElement || !interaction || component.locked) {
    activeDialComponentId = undefined;
    return false;
  }
  const range = resolvedAngularDial(component, interaction);
  const current = numericComponentProperty(component, interaction.prop, range.minimum);
  const next = range.clamp
    ? steppedDialValue(current, direction, fine, range)
    : current + direction * (range.step > 0 ? range.step : 1);
  if (Math.abs(next - current) < 1e-12) return true;
  setDialValue(component, interaction, componentElement, next, false);
  persistState();
  return true;
}

function usesEmbeddedValueLabel(typeId: string): boolean {
  // sources.fixed_volt/sources.rail mostram um valor CONFIGURADO (propriedade estática), não uma
  // leitura medida -- conceito diferente de `readoutFormat` (ABI v2), que é só pra instrumentos com
  // leitura simulada (ver findCatalogEntry abaixo). Os dois continuam embutindo valor no símbolo,
  // por isso ficam juntos nesta função, mas a ORIGEM do "embute valor" é diferente pra cada um.
  if (typeId === "sources.fixed_volt" || typeId === "sources.rail") return true;
  if (isExternalProbeReadout(typeId)) return false;
  if (catalogEntryFor(typeId)?.readoutFormat) return true;
  // Fallback legado -- typeId sem readoutFormat no catálogo ainda.
  return typeId === "instruments.voltmeter" || typeId.startsWith("meters.");
}

/** Componentes cujo SVG muda com `__readout`, mesmo quando o valor textual fica fora do símbolo. */
/** Quais componentes precisam ter o SVG regenerado neste tick de telemetria. Dois casos, e só
 * dois: o instrumento que desenha a própria leitura dentro do símbolo, e o elemento gráfico de
 * supervisório, que desenha a leitura de OUTRO componente (`bindSource`). Sem o segundo caso um
 * tanque/indicador ligado a uma sonda nunca repintaria -- o id dele jamais aparece em
 * `readoutsByComponentId`, porque elemento gráfico não é instrumento. Continua sendo patch
 * PONTUAL (nunca `render()` global): só entra quem de fato depende de uma leitura que chegou. */
function componentNeedsReadoutRepaint(component: WebviewComponentModel, readoutIds: ReadonlySet<string>): boolean {
  return componentDependsOnReadout(component, readoutIds);
}

function componentDependsOnReadout(component: WebviewComponentModel, readoutIds: ReadonlySet<string>, includeAllBindings = false): boolean {
  const runtimeId = runtimeComponentIdForSceneItem(component);
  if (usesRuntimeSymbolReadout(component.typeId)) return includeAllBindings || readoutIds.has(runtimeId);
  if (!isGraphicalTypeId(component.typeId)) return false;
  return ["", "B", "C"].some((suffix) => {
    const source = component.properties[`bindSource${suffix}`];
    return typeof source === "string" && source.length > 0 && (includeAllBindings || readoutIds.has(source));
  });
}

function updateTelemetryStaleness(): void {
  const staleAfterMs = state.hmiApplication?.staleAfterMs;
  const nextStale = simulationStatus === "running"
    && readoutTransportStatus === "connected"
    && staleAfterMs !== undefined
    && staleAfterMs > 0
    && telemetryLastFrameReceivedAtMs !== undefined
    && Date.now() - telemetryLastFrameReceivedAtMs >= staleAfterMs;
  if (nextStale === hmiTelemetryStale) return;
  hmiTelemetryStale = nextStale;
  if (isInteractiveGestureInProgress()) return;
  const components = subcircuitEditorMode === "hmi" ? activeSceneComponents() : state.components;
  const noReadoutFilter = new Set<string>();
  for (const component of components) {
    if (!componentDependsOnReadout(component, noReadoutFilter, true)) continue;
    const element = componentElementsById.get(component.id);
    if (element) updateComponentElement(element, component, true);
  }
  patchBoardOverlayRuntimeVisuals();
}

window.setInterval(updateTelemetryStaleness, 250);

function runtimeComponentIdForSceneItem(component: WebviewComponentModel): string {
  return subcircuitEditorMode === "hmi" ? hmiSceneCache?.sourceByElementId.get(component.id) ?? component.id : component.id;
}

function usesRuntimeSymbolReadout(typeId: string): boolean {
  if (catalogEntryFor(typeId)?.readoutFormat) return true;
  return typeId === "instruments.voltmeter" || typeId.startsWith("meters.");
}

/** `readoutFormat.kind` (ABI v2) de um typeId quando é "de histórico" (janela "Expande" faz
 * sentido) -- `channelHistory` é o osciloscópio (N canais analógicos), `bitmaskHistory` o
 * analisador lógico (1 palavra digital por amostra). Substitui checar
 * `typeId === "meters.oscope"`/`"meters.logic_analyzer"` nos 4 pontos que decidem "isto tem
 * histórico e de que FORMA" -- sem isto, um instrumento de terceiros (device/plugin) com o mesmo
 * `readoutFormat.kind` nunca ganharia popup "Expande"/rastreamento de histórico, só os 2 builtins.
 * Fallback legado pros mesmos 2 typeIds cobre o catálogo ainda não ter chegado do Core. */
function instrumentHistoryKind(typeId: string): "channelHistory" | "bitmaskHistory" | "vectorHistory" | undefined {
  // O bloco Python publica saídas como canais de leitura HMI, mas não é um instrumento com os
  // controles fixos de quatro canais do popup Oscope. A aquisição gráfica continua pelo Scope
  // conectado ao Signal Engine ou pelo Laboratório de Cálculo.
  if (typeId === "python.programmable") return undefined;
  const readoutFormat = catalogEntryFor(typeId)?.readoutFormat;
  if (readoutFormat?.kind === "channelHistory" || readoutFormat?.kind === "bitmaskHistory" || readoutFormat?.kind === "vectorHistory") return readoutFormat.kind;
  if (readoutFormat) return undefined;
  // Fallback legado -- typeId sem readoutFormat no catálogo ainda.
  if (typeId === "meters.oscope" || typeId === "outputs.audio_out") return "channelHistory";
  if (typeId === "meters.logic_analyzer") return "bitmaskHistory";
  return undefined;
}

function voltmeterReadoutText(component: WebviewComponentModel): string {
  const readout = numericReadout(component);
  if (typeof readout === "number") return `${readout.toFixed(3)} V`;
  return simulationStatus === "running" ? "... V" : "0.000 V";
}

function runtimeSymbolProperties(component: WebviewComponentModel): Record<string, unknown> {
  if (isMathTypeId(component.typeId)) return mathRuntimeProperties(component);
  if (component.typeId === HMI_SCREEN_TYPE_ID) {
    const screenId = typeof component.properties.screenId === "string" ? component.properties.screenId : "";
    return { ...component.properties, __screen_state: screenStatesById[screenId] ?? "closed" };
  }
  // Biblioteca de supervisório: UM resolvedor genérico (`graphicsBinding.ts`) para todos os
  // símbolos, em vez de um ramo por typeId aqui. Sai cedo porque um elemento gráfico nunca tem
  // leitura própria (`pinCount: 0` o mantém fora do Core): ele só PROJETA a leitura de outro
  // componente, resolvida por id estável em `readoutsByComponentId`.
  if (isGraphicalTypeId(component.typeId)) {
    const graphicalProperties = component.typeId === "graphics.slider" && !component.properties.bindSource
      ? { ...component.properties, bindMin: component.properties.actionMin ?? 0, bindMax: component.properties.actionMax ?? 100 }
      : component.properties;
    return { ...component.properties, ...graphicalRuntimeProperties(graphicalProperties, readoutForBinding, readoutTransportStatus, hmiTelemetryStale, readoutSampleTimestampNs) };
  }
  const runtimeComponentId = runtimeComponentIdForSceneItem(component);
  const readout = readoutsByComponentId[runtimeComponentId];
  const scopeHistory = scopeHistoryByComponentId[runtimeComponentId];
  const logicHistory = logicHistoryByComponentId[runtimeComponentId];
  // Histórico real (tempo simulado) para a tela pequena do osciloscópio -- ver `scopeMirror.ts`.
  const scopeChannels = instrumentHistoryKind(component.typeId) === "channelHistory"
    ? realScopeHistoryByComponentId.get(runtimeComponentId)
    : undefined;
  const serialRuntime = component.typeId === "peripherals.lasecplot"
    ? lasecPlotRuntime.get(runtimeComponentId)
    : component.typeId === "peripherals.serialterm"
      ? serialTerminalRuntime.get(runtimeComponentId)
      : component.typeId === "peripherals.serialport" || component.typeId === "protocol.hart.modem"
        ? serialPortRuntime.get(runtimeComponentId)
        : undefined;
  const pinConnected = (pinId: string) => state.topology.conductors.some((wire) =>
    (endpointId(wire.from) === runtimeComponentId && endpointPinId(wire.from) === pinId) ||
    (endpointId(wire.to) === runtimeComponentId && endpointPinId(wire.to) === pinId));
  const now = Date.now();
  const serialState = serialRuntime ? {
    __serial_button_label: serialRuntime.opened ? "Fechar" : "Abrir",
    __serial_tx_state: component.typeId === "peripherals.serialport" || component.typeId === "protocol.hart.modem"
      ? (!serialRuntime.opened ? "off" : (serialRuntime as SerialPortRuntime).txActivityUntil > now ? "active" : "idle")
      : (!pinConnected("tx") ? "off" : component.typeId === "peripherals.serialterm" && ((serialRuntime as SerialTerminalRuntime).txActivityUntil ?? 0) > now ? "active" : "idle"),
    __serial_rx_state: component.typeId === "peripherals.serialport" || component.typeId === "protocol.hart.modem"
      ? (!serialRuntime.opened ? "off" : (serialRuntime as SerialPortRuntime).rxActivityUntil > now ? "active" : "idle")
      : (!pinConnected("rx") ? "off" : component.typeId === "peripherals.serialterm" && ((serialRuntime as SerialTerminalRuntime).rxActivityUntil ?? 0) > now ? "active" : "idle"),
  } : component.typeId === "peripherals.lasecplot" || component.typeId === "peripherals.serialterm" ||
      component.typeId === "peripherals.serialport" || component.typeId === "protocol.hart.modem"
    ? { __serial_button_label: "Abrir", __serial_tx_state: "off", __serial_rx_state: "off" }
    : {};
  // `outputs.led_bar` entra aqui também (fix "LED onboard não acende", 2026-07-18) -- `Led Bar`
  // com `size:1` (indicador de placa comum, ex: ESP32 DevKitC) tem `legs.size()==1` no Core, que
  // agora declara `readoutFormat` pra ele (`DiodeLegArray::readoutFormat()`, CoreApplication.cpp);
  // `size>1` só nunca recebe `__readout` (Core devolve `getState()` vazio), então `ledFillFor` cai
  // no `numericReadout` undefined -> corrente 0 -> cor de fallback, sem regressão visual.
  const ledState = component.typeId === "outputs.led" || component.typeId === "outputs.led_bar"
    ? { __led_fill: ledFillFor(component) }
    : {};
  const visualState = visualStatesByComponentId[runtimeComponentId];
  const runtimeVisualState = visualState ? { __runtime_state: visualState } : {};
  if (readout === undefined && !scopeHistory && !logicHistory && !scopeChannels && Object.keys(serialState).length === 0 &&
      Object.keys(ledState).length === 0 && Object.keys(runtimeVisualState).length === 0) {
    return component.properties;
  }
  return {
    ...component.properties,
    ...serialState,
    ...ledState,
    ...runtimeVisualState,
    ...(readout === undefined ? {} : { __readout: readout }),
    ...(scopeHistory ? { __history: scopeHistory } : {}),
    ...(logicHistory ? { __history: logicHistory } : {}),
    ...(scopeChannels ? { __scopeChannels: scopeChannels } : {}),
  };
}

function updateReadoutHistories(readouts: Record<string, ComponentReadoutValue>): void {
  const activeIds = new Set(state.components.map((component) => component.id));
  const scopeHistories: Record<string, number[][]> = {};
  const logicHistories: Record<string, number[]> = {};
  for (const [componentId, history] of Object.entries(scopeHistoryByComponentId)) {
    if (activeIds.has(componentId)) scopeHistories[componentId] = history;
  }
  for (const [componentId, history] of Object.entries(logicHistoryByComponentId)) {
    if (activeIds.has(componentId)) logicHistories[componentId] = history;
  }
  for (const component of state.components) {
    const readout = readouts[component.id];
    if (instrumentHistoryKind(component.typeId) === "channelHistory" && Array.isArray(readout)) {
      const previous = scopeHistoryByComponentId[component.id] ?? [[], [], [], []];
      scopeHistories[component.id] = [0, 1, 2, 3].map((channel) => {
        const history = [...(previous[channel] ?? []), Number(readout[channel] ?? 0)];
        return history.slice(-INSTRUMENT_HISTORY_DEPTH);
      });
    }
    if ((instrumentHistoryKind(component.typeId) === "bitmaskHistory" || instrumentHistoryKind(component.typeId) === "vectorHistory") && typeof readout === "number") {
      const history = [...(logicHistoryByComponentId[component.id] ?? []), readout >>> 0];
      logicHistories[component.id] = history.slice(-INSTRUMENT_HISTORY_DEPTH);
    }
  }
  scopeHistoryByComponentId = scopeHistories;
  logicHistoryByComponentId = logicHistories;
  // Mesmo ritmo do poll de telemetria pequena (~50 ms com o padrão de 20 Hz) -- só pros componentes com janela "Expande"
  // aberta agora, ver doc de `realScopeHistoryByComponentId` acima.
  for (const componentId of instrumentPopups.keys()) requestInstrumentHistoryRefresh(componentId);
  // A tela pequena do osciloscópio desenha o histórico REAL, como a janela "Expande" (ver
  // `scopeMirror.ts`), no mesmo ritmo de pedidos dela. Com a janela aberta o host ignora estes
  // pedidos e repassa os lotes dela para cá.
  const nowMs = Date.now();
  for (const component of state.components) {
    if (instrumentHistoryKind(component.typeId) !== "channelHistory" || instrumentPopups.has(component.id)) continue;
    const runtimeId = runtimeComponentIdForSceneItem(component);
    if (nowMs - (scopeMirrorRequestedAtMs.get(runtimeId) ?? 0) < SCOPE_MIRROR_REQUEST_INTERVAL_MS) continue;
    scopeMirrorRequestedAtMs.set(runtimeId, nowMs);
    requestInstrumentHistoryRefresh(runtimeId);
  }
  // Telemetria é hot path: mantém janela/inputs/resize no DOM e troca somente o framebuffer SVG.
  // Reconstruir o popup inteiro a cada amostra perdia foco e tornava screenshots/interações
  // não-determinísticos quando vários canais estavam ativos.
  refreshInstrumentPopupPlots();
}

// ════════════════════════════════════════════════════════════════════════════════════════════
// Janela "Expande" do osciloscópio/analisador lógico -- igual ao SimulIDE real (OscWidget popup
// flutuante, independente do zoom/pan do canvas principal). Reaproveita o MESMO histórico de
// amostras que já alimenta a pré-visualização pequena (`scopeHistoryByComponentId`/
// `logicHistoryByComponentId`, ver `updateReadoutHistories`) -- só desenha maior, com controles.
// ════════════════════════════════════════════════════════════════════════════════════════════

/** `timePosMs` é POR CANAL (igual a `Oscope::m_timePos[4]` real) -- cada traço pode ser deslocado
 * horizontalmente de forma independente, além do deslocamento compartilhado vindo do trigger. */
interface ScopeChannelSettings {
  hidden: boolean;
  voltDiv: number;
  voltPos: number;
  timePosMs: number;
}

/** `triggerSource` é UMA fonte compartilhada por TODOS os canais (igual a `Oscope::m_trigger`,
 * `int 0..3` ou nenhum) -- um osciloscópio real tem UM circuito de disparo, não um por canal;
 * `autoScaleChannel` é o canal-alvo de auto-escala contínua (`Oscope::m_auto`, ver
 * `OscopeChannel::updateStep()`) -- enquanto ativo, Divisão de Tempo/Tensão/Posição daquele canal
 * seguem o período/amplitude detectados automaticamente a cada atualização, como o botão "Auto" de
 * um osciloscópio de bancada. `filterThreshold` é a histerese de detecção de borda (mesmo papel de
 * `OscWidget::filterBox`) -- evita disparo falso por ruído de baixa amplitude. */
interface ScopePopupState {
  kind: "oscope";
  componentId: string;
  x: number;
  y: number;
  width: number;
  height: number;
  timeZeroRatio: number;
  cursor?: { x: number; y: number };
  activeTab: 0 | 1 | 2 | 3 | "all";
  timeDivMs: number;
  tracks: 1 | 2 | 4;
  channels: ScopeChannelSettings[];
  triggerSource: 0 | 1 | 2 | 3 | "none";
  autoScaleChannel: 0 | 1 | 2 | 3 | "none";
  filterThreshold: number;
}

interface LogicPopupState {
  kind: "logic";
  componentId: string;
  x: number;
  y: number;
  width: number;
  height: number;
  timeZeroRatio: number;
  cursor?: { x: number; y: number };
  timeDivMs: number;
  timePosMs: number;
  hiddenChannels: boolean[];
  expandedBusChannels: string[];
  triggerChannel: number | "none";
  triggerCondition: string;
  thresholdUp: number;
  thresholdDown: number;
  pauseValidationError?: string;
  pauseEvent?: { simulationTimeNs: number; expression: string; resolvedValues: Record<string, number | boolean | string>; error?: string };
}

type InstrumentPopupState = ScopePopupState | LogicPopupState;

const instrumentPopups = new Map<string, InstrumentPopupState>();
const instrumentPersistTimers = new Map<string, number>();
const INSTRUMENT_VIEW_PROPERTY = "__ui_instrumentView";
/** Posição bruta 0-1000 do `QDial` por knob (`makeKnobRow`), chave `${componentId}:${labelText}` --
 * MESMO modelo do real (`QDial` interno sempre 0-1000, `CustomDial::CustomDial` -- ver docstring de
 * `dialKnobSvg`, `componentSymbols.ts`). Os knobs de Divisão/Posição de Tempo/Tensão do osciloscópio
 * são `wrapping=true` no real (`oscwidget.ui`) e NUNCA representam o valor físico diretamente (ver
 * `OscWidget::on_timeDivDial_valueChanged` -- só a DIREÇÃO do movimento importa, aplicada como ~1%
 * do valor atual); esta posição existe só pra desenhar o nub girando visualmente a cada interação,
 * igual ao encoder "infinito" real -- nunca derivada do valor físico (µs↔s teria que pular loucamente
 * de posição a cada refresh). Sobrevive a re-renders (módulo, não escopo de função) até a janela
 * fechar; nunca limpo por componente removido (leak inofensivo, mesma classe de decisão de
 * `state.ts::lastLoadedFirmwareByCoreId`). */
const knobDialPositions = new Map<string, number>();
// Cores EXATAS do SimulIDE real (plotbase.cpp: m_color[0..3] = RGB(240,240,100)/(220,220,255)/
// (255,210,90)/(0,245,160)) -- canais 4-7 do analisador lógico reusam as mesmas 4 cores (i % 4).
const INSTRUMENT_CHANNEL_COLORS = ["#f0f064", "#dcdcff", "#ffd25a", "#00f5a0", "#f0f064", "#dcdcff", "#ffd25a", "#00f5a0"];

const instrumentPopupLayer = document.createElement("div");
instrumentPopupLayer.className = "instrument-popup-layer";
document.body.appendChild(instrumentPopupLayer);

function defaultScopePopupState(component: WebviewComponentModel, x: number, y: number): ScopePopupState {
  const fallback: ScopePopupState = {
    kind: "oscope",
    componentId: component.id,
    x,
    y,
    width: 820,
    height: 570,
    timeZeroRatio: 0.5,
    activeTab: "all",
    timeDivMs: 1,
    tracks: 1,
    channels: [0, 1, 2, 3].map(() => ({ hidden: false, voltDiv: 1, voltPos: 0, timePosMs: 0 })),
    triggerSource: "none",
    autoScaleChannel: "none",
    filterThreshold: 0.05,
  };
  const restored = decodeInstrumentState(component.properties[INSTRUMENT_VIEW_PROPERTY], fallback);
  const size = clampInstrumentWindow(restored.width, restored.height);
  return { ...fallback, ...restored, ...size, componentId: component.id, kind: "oscope", cursor: undefined };
}

/** `thresholdUp`/`thresholdDown` espelham as propriedades REAIS do componente no Core
 * (`thresholdRising`/`thresholdFalling`, ver `LogicAnalyzer.hpp`) -- lidas do componente ao abrir
 * (não um padrão fixo do popup) e gravadas de volta via `requestUpdateProperty` quando editadas
 * aqui (ver `buildLogicPopup`), pra editar a histerese de verdade, não só um valor decorativo. */
function defaultLogicPopupState(component: WebviewComponentModel, x: number, y: number): LogicPopupState {
  const fallback: LogicPopupState = {
    kind: "logic",
    componentId: component.id,
    x,
    y,
    width: 820,
    height: 430,
    timeZeroRatio: 0.5,
    timeDivMs: 1,
    timePosMs: 0,
    hiddenChannels: Array.from({ length: 8 }, () => false),
    expandedBusChannels: [],
    triggerChannel: "none",
    triggerCondition: "",
    thresholdUp: Number(component.properties.thresholdRising ?? 2.5),
    thresholdDown: Number(component.properties.thresholdFalling ?? 2.5),
  };
  const restored = decodeInstrumentState(component.properties[INSTRUMENT_VIEW_PROPERTY], fallback);
  const size = clampInstrumentWindow(restored.width, restored.height);
  return { ...fallback, ...restored, ...size, componentId: component.id, kind: "logic", cursor: undefined };
}

function persistInstrumentPopup(popup: InstrumentPopupState): void {
  const previous = instrumentPersistTimers.get(popup.componentId);
  if (previous !== undefined) window.clearTimeout(previous);
  instrumentPersistTimers.set(popup.componentId, window.setTimeout(() => {
    instrumentPersistTimers.delete(popup.componentId);
    const component = state.components.find((entry) => entry.id === popup.componentId);
    if (!component) return;
    const { cursor: _cursor, ...serializable } = popup;
    const value = encodeInstrumentState(serializable);
    component.properties[INSTRUMENT_VIEW_PROPERTY] = value;
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: popup.componentId, name: INSTRUMENT_VIEW_PROPERTY, value });
    persistState();
  }, 180));
}

function requestInstrumentHistoryRefresh(componentId: string): void {
  // Com histórico real já recebido, pede só o que vier depois da última amostra (deltas).
  const last = realScopeHistoryByComponentId.get(componentId)?.[0]?.timestampsNs;
  const sinceNs = last && last.length ? last[last.length - 1] : undefined;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestInstrumentHistory", componentId, ...(sinceNs !== undefined ? { sinceNs } : {}) });
}

function toggleInstrumentPopup(component: WebviewComponentModel): void {
  if (component.typeId === "outputs.audio_out" || component.typeId === "meters.oscope" || component.typeId === "meters.logic_analyzer") {
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenElectricalInstrument", componentId: component.id });
    return;
  }
  if (instrumentPopups.has(component.id)) {
    persistInstrumentPopup(instrumentPopups.get(component.id)!);
    instrumentPopups.delete(component.id);
    realScopeHistoryByComponentId.delete(component.id);
    realLogicHistoryByComponentId.delete(component.id);
  } else {
    const cascadeOffset = (instrumentPopups.size % 6) * 28;
    const historyKind = instrumentHistoryKind(component.typeId);
    if (historyKind === "channelHistory") {
      instrumentPopups.set(component.id, defaultScopePopupState(component, 90 + cascadeOffset, 90 + cascadeOffset));
    } else if (historyKind === "bitmaskHistory" || historyKind === "vectorHistory") {
      instrumentPopups.set(component.id, defaultLogicPopupState(component, 90 + cascadeOffset, 90 + cascadeOffset));
    }
    requestInstrumentHistoryRefresh(component.id);
  }
  renderInstrumentPopups();
}

function closeInstrumentPopup(componentId: string): void {
  const popup = instrumentPopups.get(componentId);
  if (popup) persistInstrumentPopup(popup);
  instrumentPopups.delete(componentId);
  renderInstrumentPopups();
}

/** Adapta o histórico de um componente pro formato unificado `{timestampsNs, values}` por canal --
 * prefere o histórico REAL (`realScopeHistoryByComponentId`, ver doc lá); se ainda não chegou
 * nenhuma resposta de `requestInstrumentHistory` (popup recém-aberto), cai no histórico
 * APROXIMADO de sempre, sintetizando timestamps no intervalo de poll (só pra não desenhar um plot
 * vazio no primeiro frame). */
function scopeChannelsFor(componentId: string): Array<{ timestampsNs: number[]; values: number[] }> {
  const real = realScopeHistoryByComponentId.get(componentId);
  if (real) return real;
  const approx = scopeHistoryByComponentId[componentId] ?? [[], [], [], []];
  return approx.map((values) => ({ values, timestampsNs: values.map((_, i) => i * INSTRUMENT_POLL_INTERVAL_MS * 1e6) }));
}

function logicChannelFor(componentId: string): AnalyzerVectorHistory {
  const real = realLogicHistoryByComponentId.get(componentId);
  if (real) return real;
  const component = state.components.find((entry) => entry.id === componentId);
  const configured = component?.properties.signalChannels;
  if (typeof configured === "string") {
    try {
      const parsed = JSON.parse(configured) as unknown;
      if (Array.isArray(parsed) && parsed.length) {
        const channels = parsed.flatMap((item) => {
          if (typeof item !== "object" || item === null) return [];
          const record = item as Record<string, unknown>, source = typeof record.source === "string" ? record.source : "";
          if (!source) return [];
          const match = source.match(/\[(\d+)(?::(\d+))?\]/), msb = match ? Number(match[1]) : 0, lsb = match?.[2] ? Number(match[2]) : msb;
          const label = typeof record.label === "string" && record.label ? record.label : typeof record.id === "string" ? record.id : source;
          const kind = (record.kind === "analog" || record.kind === "unsigned" ? record.kind : "digital") as AnalyzerVectorHistory["channels"][number]["kind"];
          return [{ channelId: typeof record.id === "string" ? record.id : source, label, source, kind, width: Math.abs(msb - lsb) + 1, msb, lsb }];
        });
        if (channels.length) return { formatVersion: 2, channels, timestampsNs: [], values: [] };
      }
    } catch { /* Configuração inválida: usa o fallback genérico até chegar histórico do Core. */ }
  }
  const approx = logicHistoryByComponentId[componentId] ?? [];
  return {
    formatVersion: 2,
    channels: Array.from({ length: 8 }, (_, index) => ({ channelId: `D${index}`, label: `D${index}`, source: `@self.${index + 1}`, kind: "digital" as const, width: 1, msb: 0, lsb: 0 })),
    timestampsNs: approx.map((_, i) => i * INSTRUMENT_POLL_INTERVAL_MS * 1e6),
    values: approx.map((mask) => Array.from({ length: 8 }, (_, bit) => String((mask >>> bit) & 1))),
  };
}

interface AnalyzerBitTrace { key: string; label: string; channelIndex: number; bitIndex: number; values: number[] }

function escapeInstrumentMarkup(value: string): string {
  return value.replace(/[&<>"']/g, (character) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;" })[character] ?? character);
}

function analyzerBitTraces(history: AnalyzerVectorHistory): AnalyzerBitTrace[] {
  const traces: AnalyzerBitTrace[] = [];
  history.channels.forEach((channel, channelIndex) => {
    // O valor serializado é a palavra do canal; expandir aqui evita transformar barramento em oito
    // canais no Core/IPC, mas oferece a visão DATA[n] solicitada na camada estritamente visual.
    const width = Math.max(1, Math.min(64, channel.width));
    for (let localBit = width - 1; localBit >= 0; localBit--) {
      const bitNumber = channel.width === 1 ? channel.lsb : channel.lsb + localBit;
      traces.push({
        key: `${channel.channelId}:${localBit}`,
        label: channel.width === 1 ? (channel.label || channel.channelId) : `${channel.label || channel.channelId}[${bitNumber}]`,
        channelIndex,
        bitIndex: localBit,
        values: history.values.map((row) => Number((BigInt(row[channelIndex] ?? "0") >> BigInt(localBit)) & 1n)),
      });
    }
  });
  return traces;
}

function instrumentPlotGridSvg(plotW: number, plotH: number, divisions = 10, rows = 8): string {
  const minorCols = Array.from({ length: divisions * 5 - 1 }, (_, i) => i + 1)
    .filter((i) => i % 5 !== 0)
    .map((i) => {
      const x = (i * plotW) / (divisions * 5);
      return `<line x1="${x.toFixed(1)}" y1="0" x2="${x.toFixed(1)}" y2="${plotH}" class="instrument-plot-grid instrument-plot-grid--minor"/>`;
    }).join("");
  const minorRows = Array.from({ length: rows * 5 - 1 }, (_, i) => i + 1)
    .filter((i) => i % 5 !== 0)
    .map((i) => {
      const y = (i * plotH) / (rows * 5);
      return `<line x1="0" y1="${y.toFixed(1)}" x2="${plotW}" y2="${y.toFixed(1)}" class="instrument-plot-grid instrument-plot-grid--minor"/>`;
    }).join("");
  const cols = Array.from({ length: divisions + 1 }, (_, i) => {
    const x = (i * plotW) / divisions;
    return `<line x1="${x.toFixed(1)}" y1="0" x2="${x.toFixed(1)}" y2="${plotH}" class="instrument-plot-grid${i === divisions / 2 ? " instrument-plot-grid--center" : ""}"/>`;
  }).join("");
  const rowLines = Array.from({ length: rows + 1 }, (_, i) => {
    const y = (i * plotH) / rows;
    return `<line x1="0" y1="${y.toFixed(1)}" x2="${plotW}" y2="${y.toFixed(1)}" class="instrument-plot-grid${i === rows / 2 ? " instrument-plot-grid--center" : ""}"/>`;
  }).join("");
  return minorCols + minorRows + cols + rowLines;
}

/** Porta fiel de `Oscope::updateStep()`+`setTrigger()`/`setAutoSC()` -- UMA fonte de trigger
 * compartilhada alinha TODOS os canais visíveis ao mesmo instante (mais o deslocamento próprio de
 * cada canal, `timePosMs`); o canal de auto-escala (se algum) tem Divisão de Tempo/Tensão/Posição
 * recalculados a cada atualização a partir do período/amplitude detectados -- mutação deliberada
 * de `popup` durante o render, mesma semântica de "os botões/diais se movem sozinhos" do osciloscópio
 * de bancada real enquanto "Auto" está ativo. */
/** Canais visíveis do osciloscópio: 4 na entrada convencional, 2 na diferencial (ver Oscope.hpp). */
function scopeChannelCount(componentId: string): 2 | 4 {
  const component = state.components.find((candidate) => candidate.id === componentId);
  return component && isDifferentialOscope(component.properties) ? 2 : 4;
}

function renderScopePopupPlot(popup: ScopePopupState, channels: Array<{ timestampsNs: number[]; values: number[] }>): SVGSVGElement {
  // 560x448 -- MESMO tamanho de `.instrument-plot-svg` (styles.css), pra 10x8 divisões ficarem
  // quadradas (56x56px cada) em vez de esticadas -- bug corrigido 2026-07-09, ver comentário lá.
  const plotW = 560;
  const plotH = 448;
  const svg = document.createElementNS(SVG_NS, "svg");
  svg.setAttribute("viewBox", `0 0 ${plotW} ${plotH}`);
  svg.classList.add("instrument-plot-svg");
  let markup = `<rect x="0" y="0" width="${plotW}" height="${plotH}" class="instrument-plot-background"/>` + instrumentPlotGridSvg(plotW, plotH, 10, 10 * popup.tracks);

  if (popup.autoScaleChannel !== "none") {
    const autoChannel = channels[popup.autoScaleChannel];
    const autoSettings = popup.channels[popup.autoScaleChannel];
    if (autoChannel && autoSettings) {
      const autoTrigger = detectChannelTrigger(autoChannel.timestampsNs, autoChannel.values, popup.filterThreshold);
      if (autoTrigger.periodNs !== undefined && autoTrigger.periodNs > 0) {
        popup.timeDivMs = autoTrigger.periodNs / 5 / 1e6;
        autoSettings.voltDiv = Math.max(0.001, autoTrigger.amplitude / 8);
        autoSettings.voltPos = -autoTrigger.mid;
      }
    }
  }

  const timeFrameNs = Math.max(1, popup.timeDivMs) * 1e6 * 10;
  const latestSampleNs = Math.max(0, ...channels.map((c) => c.timestampsNs[c.timestampsNs.length - 1] ?? 0));
  const triggerChannelHistory = popup.triggerSource !== "none" ? channels[popup.triggerSource] : undefined;
  const trigger = triggerChannelHistory ? detectChannelTrigger(triggerChannelHistory.timestampsNs, triggerChannelHistory.values, popup.filterThreshold) : undefined;
  const sharedWindowEndNs = trigger ? triggerAlignedWindowEndNs(latestSampleNs, trigger, timeFrameNs) : latestSampleNs;

  const channelIndices = popup.activeTab === "all" ? [0, 1, 2, 3].slice(0, scopeChannelCount(popup.componentId)) : [popup.activeTab];
  for (const channel of channelIndices) {
    const settings = popup.channels[channel];
    if (!settings || settings.hidden) continue;
    const fullHistory = channels[channel] ?? { timestampsNs: [], values: [] };
    const windowEndNs = sharedWindowEndNs + settings.timePosMs * 1e6;
    const { start, end } = visibleSampleWindowByTime(fullHistory.timestampsNs, windowEndNs, timeFrameNs);
    const timestamps = fullHistory.timestampsNs.slice(start, end + 1);
    const samples = fullHistory.values.slice(start, end + 1);
    const voltsPerPx = (settings.voltDiv * 8) / plotH; // 8 divisões verticais
    const trackH = plotH / popup.tracks;
    const centerY = (channel % popup.tracks + 0.5) * trackH;
    const valueToY = (value: number) => centerY - (value + settings.voltPos) / ((settings.voltDiv * 10) / trackH);
    const path = analogSampleHoldPath(timestamps, samples, windowEndNs - timeFrameNs, windowEndNs, plotW, valueToY);
    markup += `<path d="${path}" class="instrument-trace" fill="none" stroke="${INSTRUMENT_CHANNEL_COLORS[channel]}" stroke-width="2"/>`;
    if (samples.length > 0) {
      const maximum = samples.reduce((value, sample) => Math.max(value, sample), -Infinity);
      const minimum = samples.reduce((value, sample) => Math.min(value, sample), Infinity);
      const color = INSTRUMENT_CHANNEL_COLORS[channel];
      markup += `<line x1="0" y1="${valueToY(maximum).toFixed(1)}" x2="${plotW}" y2="${valueToY(maximum).toFixed(1)}" class="instrument-measure-line" stroke="${color}"/><line x1="0" y1="${valueToY(minimum).toFixed(1)}" x2="${plotW}" y2="${valueToY(minimum).toFixed(1)}" class="instrument-measure-line" stroke="${color}"/><text x="5" y="${Math.max(12, valueToY(maximum) - 3).toFixed(1)}" class="instrument-measure-label" fill="${color}">CH${channel + 1} ${maximum.toPrecision(4)} V</text>`;
    }
  }
  const zeroX = Math.min(plotW, Math.max(0, popup.timeZeroRatio * plotW));
  markup += `<line x1="${zeroX}" y1="0" x2="${zeroX}" y2="${plotH}" class="instrument-time-zero"/>${instrumentCursorMarkup(plotW, plotH)}`;
  svg.innerHTML = markup;
  return svg;
}

/** Trigger do analisador lógico é mais simples que o do osciloscópio (sinal já digitalizado, nível
 * conhecido -- 0/1 -- não precisa de auto-detecção de amplitude): `Oscope` faz `simTime =
 * risEdge-delta` (encaixe de período); `LAnalizer::updateStep()` faz `simTime = risEdge`
 * DIRETAMENTE -- a borda de disparo cai exatamente na borda direita da tela, sem encaixe de
 * período (mesma fidelidade, função mais simples porque o sinal de origem é mais simples). */
function renderLogicPopupPlot(popup: LogicPopupState, history: AnalyzerVectorHistory): SVGSVGElement {
  // 560x448 -- MESMO tamanho de `.instrument-plot-svg` (styles.css) e do osciloscópio
  // (`renderScopePopupPlot`), pra 10x8 divisões ficarem quadradas -- bug corrigido 2026-07-09.
  const plotW = 560;
  const plotH = 448;
  const svg = document.createElementNS(SVG_NS, "svg");
  svg.setAttribute("viewBox", `0 0 ${plotW} ${plotH}`);
  svg.classList.add("instrument-plot-svg");
  let markup = `<rect x="0" y="0" width="${plotW}" height="${plotH}" class="instrument-plot-background"/>` + instrumentPlotGridSvg(plotW, plotH, 10, 8);

  const traces = analyzerBitTraces(history);
  while (popup.hiddenChannels.length < traces.length) popup.hiddenChannels.push(false);
  const visibleChannels = traces.map((_, ch) => ch).filter((ch) => !popup.hiddenChannels[ch]);
  const rowH = plotH / Math.max(1, visibleChannels.length);
  const timeFrameNs = Math.max(1, popup.timeDivMs) * 1e6 * 10;
  const latestSampleNs = history.timestampsNs[history.timestampsNs.length - 1] ?? 0;
  let windowEndNs = latestSampleNs;
  if (popup.triggerChannel !== "none") {
    const bits = traces[popup.triggerChannel as number]?.values ?? [];
    const edgeIndex = findTriggerAnchorIndex(bits, 1);
    if (edgeIndex !== undefined) windowEndNs = history.timestampsNs[edgeIndex]!;
  }
  windowEndNs += popup.timePosMs * 1e6;
  const { start, end } = visibleSampleWindowByTime(history.timestampsNs, windowEndNs, timeFrameNs);
  visibleChannels.forEach((channel, row) => {
    const rowTop = row * rowH;
    const high = rowTop + rowH * 0.25;
    const low = rowTop + rowH * 0.75;
    const samples = (traces[channel]?.values ?? []).slice(start, end + 1);
    const masks = samples.map((value) => value ? 1 : 0);
    const points = digitalStepPath(masks, 0, plotW, high, low);
    const color = INSTRUMENT_CHANNEL_COLORS[traces[channel]?.channelIndex ?? channel % INSTRUMENT_CHANNEL_COLORS.length] ?? "#ddd";
    markup += `<path d="${points}" class="instrument-trace instrument-trace--digital" fill="none" stroke="${color}" stroke-width="2"/>`;
    markup += `<text x="5" y="${(rowTop + 13).toFixed(1)}" class="instrument-measure-label" fill="${color}">${escapeInstrumentMarkup(traces[channel]?.label ?? `D${channel}`)}</text>`;
  });
  const zeroX = Math.min(plotW, Math.max(0, popup.timeZeroRatio * plotW));
  markup += `<line x1="${zeroX}" y1="0" x2="${zeroX}" y2="${plotH}" class="instrument-time-zero"/>${instrumentCursorMarkup(plotW, plotH)}`;
  svg.innerHTML = markup;
  return svg;
}

function instrumentCursorMarkup(plotW: number, plotH: number): string {
  return `<g class="instrument-cursor" visibility="hidden"><line class="instrument-cursor-x" x1="0" y1="0" x2="0" y2="${plotH}"/><line class="instrument-cursor-y" x1="0" y1="0" x2="${plotW}" y2="0"/><rect class="instrument-cursor-label-bg" x="5" y="5" width="150" height="18" rx="3"/><text class="instrument-cursor-label" x="10" y="18">0 ms</text></g>`;
}

/** Wheel, pan e cursor compartilhados; equivalente aos eventos de PlotDisplay/OscWidget/LaWidget. */
function attachInstrumentPlotInteraction(svg: SVGSVGElement, popup: InstrumentPopupState): void {
  const point = (event: PointerEvent | WheelEvent) => {
    const rect = svg.getBoundingClientRect();
    return { x: Math.min(560, Math.max(0, (event.clientX - rect.left) / Math.max(1, rect.width) * 560)), y: Math.min(448, Math.max(0, (event.clientY - rect.top) / Math.max(1, rect.height) * 448)), ratio: Math.min(1, Math.max(0, (event.clientX - rect.left) / Math.max(1, rect.width))), cssWidth: rect.width };
  };
  svg.addEventListener("wheel", (event) => {
    event.preventDefault();
    const p = point(event);
    if (popup.kind === "logic") Object.assign(popup, zoomInstrumentTimeAt(popup, p.ratio, event.deltaY < 0));
    else {
      const base = popup.channels[0]?.timePosMs ?? 0;
      const next = zoomInstrumentTimeAt({ timeDivMs: popup.timeDivMs, timePosMs: base }, p.ratio, event.deltaY < 0);
      popup.timeDivMs = next.timeDivMs;
      popup.channels.forEach((channel) => { channel.timePosMs += next.timePosMs - base; });
    }
    persistInstrumentPopup(popup);
    renderInstrumentPopups();
  }, { passive: false });
  svg.addEventListener("pointermove", (event) => {
    const p = point(event);
    svg.querySelector(".instrument-cursor")?.setAttribute("visibility", "visible");
    const xLine = svg.querySelector<SVGLineElement>(".instrument-cursor-x");
    const yLine = svg.querySelector<SVGLineElement>(".instrument-cursor-y");
    xLine?.setAttribute("x1", String(p.x)); xLine?.setAttribute("x2", String(p.x));
    yLine?.setAttribute("y1", String(p.y)); yLine?.setAttribute("y2", String(p.y));
    const label = svg.querySelector<SVGTextElement>(".instrument-cursor-label");
    const pos = popup.kind === "logic" ? popup.timePosMs : (popup.channels[0]?.timePosMs ?? 0);
    const timeText = `${(pos - (1 - p.ratio) * popup.timeDivMs * 10).toLocaleString("pt-BR", { maximumFractionDigits: 4 })} ms`;
    if (label && popup.kind === "oscope") {
      const channelIndex = popup.activeTab === "all" ? 0 : popup.activeTab;
      const channel = popup.channels[channelIndex] ?? popup.channels[0]!;
      const trackH = 448 / popup.tracks;
      const centerY = (channelIndex % popup.tracks + 0.5) * trackH;
      const voltage = (centerY - p.y) * ((channel.voltDiv * 10) / trackH) - channel.voltPos;
      label.textContent = `${timeText} · ${voltage.toLocaleString("pt-BR", { maximumFractionDigits: 4 })} V`;
    } else if (label) label.textContent = timeText;
  });
  svg.addEventListener("pointerleave", () => svg.querySelector(".instrument-cursor")?.setAttribute("visibility", "hidden"));
  svg.addEventListener("pointerdown", (event) => {
    if (event.button === 1) {
      popup.timeZeroRatio = point(event).ratio;
      persistInstrumentPopup(popup);
      renderInstrumentPopups();
      return;
    }
    if (event.button !== 0) return;
    event.preventDefault();
    let previousX = event.clientX;
    const width = point(event).cssWidth;
    const onMove = (moveEvent: PointerEvent) => {
      const dx = moveEvent.clientX - previousX;
      previousX = moveEvent.clientX;
      if (popup.kind === "logic") popup.timePosMs = panInstrumentTime(popup.timePosMs, popup.timeDivMs, dx, width);
      else popup.channels.forEach((channel) => { channel.timePosMs = panInstrumentTime(channel.timePosMs, popup.timeDivMs, dx, width); });
      renderInstrumentPopups();
    };
    const onUp = () => { window.removeEventListener("pointermove", onMove); window.removeEventListener("pointerup", onUp); persistInstrumentPopup(popup); };
    window.addEventListener("pointermove", onMove);
    window.addEventListener("pointerup", onUp, { once: true });
  });
}

function makeFieldRow(labelText: string, input: HTMLElement): HTMLDivElement {
  const row = document.createElement("div");
  row.className = "instrument-field";
  const label = document.createElement("label");
  label.textContent = labelText;
  row.append(label, input);
  return row;
}

function makeNumberInput(value: number, step: number, onChange: (value: number) => void): HTMLInputElement {
  const input = document.createElement("input");
  input.type = "number";
  input.value = String(value);
  input.step = String(step);
  input.addEventListener("change", () => {
    const parsed = Number(input.value);
    if (Number.isFinite(parsed)) onChange(parsed);
  });
  return input;
}

/** Botão de canal (Ch1-Ch4/All) com a cor de fundo do PRÓPRIO canal -- réplica do
 * `oscwidget.cpp`/`oscwidget.ui` real (QPushButton checkable, background = cor do canal via
 * stylesheet, borda "inset" quando ativo). */
function makeChannelButton(label: string, color: string, active: boolean, onClick: () => void): HTMLButtonElement {
  const button = document.createElement("button");
  button.type = "button";
  button.textContent = label;
  button.className = `instrument-channel-button${active ? " instrument-channel-button--active" : ""}`;
  button.style.background = color;
  button.addEventListener("click", onClick);
  return button;
}

/** Knob visual do osciloscópio/analisador lógico -- usa `dialKnobSvg` (`componentSymbols.ts`) no
 * modo **contínuo/múltiplas voltas** (`wrapping: true`), NÃO no modo limitado de uma volta só que
 * `other.dial`/Potenciômetro/Resistor-Indutor-Capacitor Variável usam (ver a distinção completa dos
 * dois modelos na docstring de `dialKnobSvg`) -- pedido explícito do usuário 2026-07-09: "no
 * osciloscópio ele pode girar várias vezes e cada ciclo vai incrementando, não com um valor de
 * máximo e mínimo em uma volta". Confirma a fidelidade com o real: `timeDivDial`/`timePosDial`/
 * `voltDivDial`/`voltPosDial` de `oscwidget.ui` são `QDial` nativos `wrapping=true`, e o valor muda
 * por DIREÇÃO relativa (~1% do valor atual por "clique" do encoder,
 * `OscWidget::on_timeDivDial_valueChanged`) -- SEM min/max nenhum, cresce/encolhe indefinidamente
 * conforme o usuário continua girando (só `options.min`, quando presente, evita valor negativo/zero
 * onde não faz sentido físico, ex: Divisão de Tempo). O nub gira a cada interação via
 * `knobDialPositions` (módulo-level, mesmo modelo 0-1000 do `QDial` interno real, dá uma volta
 * visual completa a cada ~25 "cliques" do encoder) -- é feedback de "girei o botão", nunca uma
 * leitura do valor físico (não existe ângulo que representaria µs↔s numa volta só). */
function makeKnobRow(
  knobKey: string,
  labelText: string,
  value: number,
  step: number,
  onChange: (value: number) => void,
  options?: { dialStep?: (value: number) => number; reverse?: boolean; min?: number }
): HTMLDivElement {
  const row = document.createElement("div");
  row.className = "instrument-knob-row";

  const dial = document.createElement("span");
  dial.className = "instrument-knob-dial";
  dial.tabIndex = 0;

  const renderDial = (): void => {
    const dialPos = knobDialPositions.get(knobKey) ?? 500;
    dial.innerHTML = `<svg viewBox="0 0 32 32" class="instrument-knob-dial__svg">${dialKnobSvg(16, 16, 15, { ratio: dialPos / 1000, wrapping: true, idSeed: knobKey.replace(/[^a-zA-Z0-9]/g, "-") })}</svg>`;
  };
  renderDial();

  const dialStep = () => Math.max(1e-12, options?.dialStep?.(value) ?? step);
  const spinDial = (direction: 1 | -1): void => {
    const previous = knobDialPositions.get(knobKey) ?? 500;
    knobDialPositions.set(knobKey, ((previous + direction * 40) % 1000 + 1000) % 1000);
    renderDial();
  };
  const applyDialDelta = (direction: 1 | -1) => {
    const signed = options?.reverse ? -direction : direction;
    const next = Math.max(options?.min ?? -Infinity, value + signed * dialStep());
    value = next;
    onChange(next);
    spinDial(direction);
  };
  dial.addEventListener("wheel", (event) => {
    event.preventDefault();
    applyDialDelta(event.deltaY > 0 ? 1 : -1);
  }, { passive: false });
  dial.addEventListener("pointerdown", (event) => {
    if (event.button !== 0) return;
    event.preventDefault();
    let previousY = event.clientY;
    let accumulated = 0;
    const onMove = (moveEvent: PointerEvent) => {
      accumulated += previousY - moveEvent.clientY;
      previousY = moveEvent.clientY;
      while (Math.abs(accumulated) >= 4) {
        applyDialDelta(accumulated > 0 ? 1 : -1);
        accumulated += accumulated > 0 ? -4 : 4;
      }
    };
    const onUp = () => {
      window.removeEventListener("pointermove", onMove);
      window.removeEventListener("pointerup", onUp);
      window.removeEventListener("pointercancel", onUp);
    };
    window.addEventListener("pointermove", onMove);
    window.addEventListener("pointerup", onUp, { once: true });
    window.addEventListener("pointercancel", onUp, { once: true });
  });
  const info = document.createElement("div");
  info.className = "instrument-knob-info";
  const label = document.createElement("label");
  label.textContent = labelText;
  info.append(label, makeNumberInput(value, step, onChange));
  row.append(dial, info);
  return row;
}

function makeInstrumentSectionLabel(text: string): HTMLDivElement {
  const label = document.createElement("div");
  label.className = "instrument-section-label";
  label.textContent = text;
  return label;
}

function makeInstrumentPlotHeader(kind: "oscope" | "logic", summary: string): HTMLDivElement {
  const header = document.createElement("div");
  header.className = "instrument-plot-header";
  const status = document.createElement("span");
  status.className = `instrument-acquisition-status instrument-acquisition-status--${simulationStatus}`;
  const dot = document.createElement("span");
  dot.className = "instrument-acquisition-status__dot";
  const label = document.createElement("span");
  const mode = simulationStatus === "running" ? "EXECUTANDO" : simulationStatus === "paused" ? "PAUSADO" : "PARADO";
  label.textContent = `${kind === "oscope" ? "AQUISIÇÃO" : "CAPTURA DIGITAL"} · ${mode}`;
  status.append(dot, label);
  const detail = document.createElement("span");
  detail.className = "instrument-plot-header__detail";
  detail.textContent = summary;
  header.append(status, detail);
  return header;
}

function bindInstrumentControlPersistence(controls: HTMLElement, popup: InstrumentPopupState): void {
  const persist = () => persistInstrumentPopup(popup);
  controls.addEventListener("change", persist);
  controls.addEventListener("click", persist);
  controls.addEventListener("wheel", persist, { passive: true });
}

function makeInstrumentLegend(
  channelCount: number,
  hidden: readonly boolean[],
  labels?: readonly string[],
  colorIndices?: readonly number[],
): HTMLDivElement {
  const legend = document.createElement("div");
  legend.className = "instrument-legend";
  for (let channel = 0; channel < channelCount; channel += 1) {
    const item = document.createElement("span");
    item.className = `instrument-legend__item${hidden[channel] ? " instrument-legend__item--hidden" : ""}`;
    const swatch = document.createElement("span");
    swatch.className = "instrument-legend__swatch";
    const channelColor = INSTRUMENT_CHANNEL_COLORS[colorIndices?.[channel] ?? channel] ?? "#888";
    swatch.style.background = channelColor;
    swatch.style.color = channelColor;
    item.append(swatch, document.createTextNode(labels?.[channel] ?? (channelCount === 4 ? `CH${channel + 1}` : `D${channel}`)));
    legend.appendChild(item);
  }
  return legend;
}

function instrumentTunnelNames(component: WebviewComponentModel, channelCount: number): string[] {
  const serialized = typeof component.properties.tunnels === "string" ? component.properties.tunnels : "";
  const names = serialized.split(",");
  return Array.from({ length: channelCount }, (_, channel) => names[channel] ?? "");
}

function updateInstrumentTunnel(component: WebviewComponentModel, channel: number, channelCount: number, rawName: string): void {
  const names = instrumentTunnelNames(component, channelCount);
  names[channel] = rawName.replace(/,/g, "").trim();
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "tunnels", value: names.join(",") });
}

function makeInstrumentTunnelRows(component: WebviewComponentModel, channelCount: number, captions?: readonly string[],
                                  colorIndices?: readonly number[]): HTMLDivElement {
  const rows = document.createElement("div");
  rows.className = "instrument-tunnel-rows";
  const names = instrumentTunnelNames(component, channelCount);
  for (let channel = 0; channel < channelCount; channel += 1) {
    const label = document.createElement("label");
    label.className = "instrument-tunnel-row";
    const caption = document.createElement("span");
    caption.textContent = captions?.[channel] ?? (channelCount === 4 ? `CH${channel + 1}` : `D${channel}`);
    const input = document.createElement("input");
    input.type = "text";
    input.maxLength = 64;
    input.value = names[channel] ?? "";
    input.placeholder = "nome do túnel";
    input.style.setProperty("--channel-color", INSTRUMENT_CHANNEL_COLORS[colorIndices?.[channel] ?? channel] ?? "#888");
    input.title = "Usado quando o canal não possui fio físico";
    input.addEventListener("change", () => updateInstrumentTunnel(component, channel, channelCount, input.value));
    label.append(caption, input);
    rows.appendChild(label);
  }
  return rows;
}

function analyzerConfiguredChannels(component: WebviewComponentModel, history: AnalyzerVectorHistory): Array<{ id: string; source: string; label: string; kind: "analog" | "digital" | "unsigned" }> {
  const raw = component.properties.signalChannels;
  if (typeof raw === "string" && raw.trim()) {
    try {
      const parsed = JSON.parse(raw) as unknown;
      if (Array.isArray(parsed)) return parsed.flatMap((item) => {
        if (typeof item !== "object" || item === null) return [];
        const record = item as Record<string, unknown>;
        const source = typeof record.source === "string" ? record.source : "";
        if (!source) return [];
        const id = typeof record.id === "string" && record.id ? record.id : `CH${String(record.source)}`;
        const kind = record.kind === "analog" || record.kind === "unsigned" ? record.kind : "digital";
        return [{ id, source, label: typeof record.label === "string" ? record.label : id, kind }];
      });
    } catch { /* propriedade inválida é reportada pelo Core; usa descritores da última aquisição */ }
  }
  return history.channels.map((channel) => ({ id: channel.channelId, source: channel.source, label: channel.label, kind: channel.kind }));
}

function makeAnalyzerSourceRows(component: WebviewComponentModel, history: AnalyzerVectorHistory): HTMLDivElement {
  const rows = document.createElement("div");
  rows.className = "instrument-tunnel-rows";
  const channels = analyzerConfiguredChannels(component, history);
  channels.forEach((channel, index) => {
    const label = document.createElement("label");
    label.className = "instrument-tunnel-row";
    const caption = document.createElement("span");
    caption.textContent = channel.label || channel.id;
    const input = document.createElement("input");
    input.type = "text";
    input.maxLength = 128;
    input.value = channel.source;
    input.placeholder = "CLK, DATA[3] ou BUS[7:4]";
    input.style.setProperty("--channel-color", INSTRUMENT_CHANNEL_COLORS[index % INSTRUMENT_CHANNEL_COLORS.length] ?? "#888");
    input.title = "Sinal, pino, nó, barramento, elemento ou intervalo";
    input.addEventListener("change", () => {
      channels[index] = { ...channel, source: input.value.trim() };
      const value = JSON.stringify(channels.filter((entry) => entry.source));
      component.properties.signalChannels = value;
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "signalChannels", value });
      persistState();
    });
    label.append(caption, input);
    rows.appendChild(label);
  });
  return rows;
}

/** Linha "Auto"/"Trigger" -- seleção EXCLUSIVA de 1 canal (ou nenhum), uma bolinha colorida por
 * canal + uma cinza pra "nenhum" -- réplica das `QRadioButton` (background = cor do canal) dentro
 * de `autoGroup`/`triggerGroup` (`exclusive=true`) de `oscwidget.ui`. */
function makeExclusiveDotRow(
  labelText: string,
  selected: 0 | 1 | 2 | 3 | "none",
  onSelect: (value: 0 | 1 | 2 | 3 | "none") => void,
  channelCount = 4,
): HTMLDivElement {
  const row = document.createElement("div");
  row.className = "instrument-radio-row";
  const label = document.createElement("span");
  label.className = "instrument-radio-row__label";
  label.textContent = labelText;
  row.appendChild(label);
  ([0, 1, 2, 3] as const).slice(0, channelCount).forEach((channel) => {
    const dot = document.createElement("span");
    dot.className = `instrument-radio-dot${selected === channel ? " instrument-radio-dot--selected" : ""}`;
    dot.style.background = INSTRUMENT_CHANNEL_COLORS[channel] ?? "#888";
    dot.title = `Ch${channel + 1}`;
    dot.addEventListener("click", () => onSelect(channel));
    row.appendChild(dot);
  });
  const noneDot = document.createElement("span");
  noneDot.className = `instrument-radio-dot${selected === "none" ? " instrument-radio-dot--selected" : ""}`;
  noneDot.style.background = "#cfd3da";
  noneDot.title = "Nenhum";
  noneDot.addEventListener("click", () => onSelect("none"));
  row.appendChild(noneDot);
  return row;
}

/** Linha "Esconder" -- TOGGLE independente por canal (não exclusivo), uma bolinha colorida por
 * canal -- réplica de `hideGroup` (`exclusive=false`) de `oscwidget.ui`: vários canais podem ficar
 * escondidos ao mesmo tempo. */
function makeToggleDotRow(labelText: string, hiddenByChannel: boolean[], onToggle: (channel: number) => void, channelCount = 4): HTMLDivElement {
  const row = document.createElement("div");
  row.className = "instrument-radio-row";
  const label = document.createElement("span");
  label.className = "instrument-radio-row__label";
  label.textContent = labelText;
  row.appendChild(label);
  hiddenByChannel.slice(0, channelCount).forEach((hidden, channel) => {
    const dot = document.createElement("span");
    dot.className = `instrument-radio-dot${hidden ? " instrument-radio-dot--selected" : ""}`;
    dot.style.background = INSTRUMENT_CHANNEL_COLORS[channel] ?? "#888";
    dot.title = `Ch${channel + 1}`;
    dot.addEventListener("click", () => onToggle(channel));
    row.appendChild(dot);
  });
  return row;
}

/** Janela "Expande" arrastável pela barra de título -- mesmo padrão de pointer capture usado em
 * outros arrastos da Webview, só que fora do `.canvas-content` (não escala/pan com o zoom do
 * esquemático principal, ver `instrumentPopupLayer`). */
function makePopupChrome(title: string, popup: InstrumentPopupState): { container: HTMLDivElement; body: HTMLDivElement } {
  const container = document.createElement("div");
  container.className = `instrument-popup instrument-popup--${popup.kind}`;
  container.dataset.componentId = popup.componentId;
  container.style.left = `${popup.x}px`;
  container.style.top = `${popup.y}px`;
  container.style.width = `${popup.width}px`;
  container.style.height = `${popup.height}px`;

  const titlebar = document.createElement("div");
  titlebar.className = "instrument-popup__titlebar";
  const identity = document.createElement("span");
  identity.className = "instrument-popup__identity";
  const icon = document.createElement("span");
  icon.className = "instrument-popup__icon";
  icon.textContent = popup.kind === "oscope" ? "∿" : "▱";
  const titleText = document.createElement("span");
  titleText.className = "instrument-popup__title";
  titleText.textContent = title;
  const instrumentKind = document.createElement("span");
  instrumentKind.className = "instrument-popup__kind";
  instrumentKind.textContent = popup.kind === "oscope" ? "OSCILOSCÓPIO" : "ANALISADOR LÓGICO";
  identity.append(icon, titleText, instrumentKind);
  const closeButton = document.createElement("button");
  closeButton.type = "button";
  closeButton.className = "instrument-popup__close";
  closeButton.textContent = "×";
  closeButton.addEventListener("click", (event) => {
    event.stopPropagation();
    closeInstrumentPopup(popup.componentId);
  });
  titlebar.append(identity, closeButton);

  titlebar.addEventListener("pointerdown", (event) => {
    if (event.target === closeButton) return;
    event.preventDefault();
    const startX = event.clientX;
    const startY = event.clientY;
    const originX = popup.x;
    const originY = popup.y;
    const onMove = (moveEvent: PointerEvent) => {
      popup.x = originX + (moveEvent.clientX - startX);
      popup.y = originY + (moveEvent.clientY - startY);
      container.style.left = `${popup.x}px`;
      container.style.top = `${popup.y}px`;
    };
    const onUp = () => {
      window.removeEventListener("pointermove", onMove);
      window.removeEventListener("pointerup", onUp);
      persistInstrumentPopup(popup);
    };
    window.addEventListener("pointermove", onMove);
    window.addEventListener("pointerup", onUp, { once: true });
  });

  const body = document.createElement("div");
  body.className = "instrument-popup__body";
  container.append(titlebar, body);
  container.addEventListener("pointerup", () => {
    const rect = container.getBoundingClientRect();
    const size = clampInstrumentWindow(rect.width, rect.height);
    if (size.width === popup.width && size.height === popup.height) return;
    popup.width = size.width;
    popup.height = size.height;
    persistInstrumentPopup(popup);
  });
  return { container, body };
}

/** Índice numérico do rótulo indexado (`nextIndexedLabel`, ex: "Osciloscópio-2" -> "2") -- usado pra
 * montar o título da janela "Expande" no formato curto real do SimulIDE (`Oscope-1`/`LAnalizer-1`,
 * ver `oscwidget.ui`/`lawidget.ui`), independente do texto de rótulo do catálogo (localizável,
 * "Logic Analyzer" aqui vs "LAnalizer" lá). Bug corrigido 2026-07-09: o título prefixava o rótulo
 * JÁ indexado inteiro (`Oscope-${component.label}` com `label` = "Oscope-1" → "Oscope-Oscope-1"). */
function instrumentPopupIndexSuffix(component: WebviewComponentModel): string {
  const match = /-(\d+)$/.exec(component.label);
  return match ? match[1]! : (component.label || component.id);
}

function buildScopePopup(popup: ScopePopupState, component: WebviewComponentModel): HTMLDivElement {
  const { container, body } = makePopupChrome(`Oscope-${instrumentPopupIndexSuffix(component)}`, popup);
  // Entrada diferencial: só CH1 (1+ − 1−) e CH2 (2+ − 2−) existem; seleções em CH3/CH4 caem.
  const differential = isDifferentialOscope(component.properties);
  const channelCount = differential ? 2 : 4;
  if (differential) {
    if (popup.activeTab !== "all" && popup.activeTab >= 2) popup.activeTab = "all";
    if (popup.triggerSource !== "none" && popup.triggerSource >= 2) popup.triggerSource = "none";
    if (popup.autoScaleChannel !== "none" && popup.autoScaleChannel >= 2) popup.autoScaleChannel = "none";
  }

  const plotWrap = document.createElement("div");
  plotWrap.className = "instrument-popup__plot";
  const plot = renderScopePopupPlot(popup, scopeChannelsFor(component.id));
  attachInstrumentPlotInteraction(plot, popup);
  plotWrap.append(
    makeInstrumentPlotHeader("oscope", `${popup.timeDivMs.toLocaleString("pt-BR", { maximumFractionDigits: 3 })} ms/div · 10 × 8 div`),
    plot,
    makeInstrumentLegend(channelCount, popup.channels.map((channel) => channel.hidden),
      differential ? ["CH1 (1+ − 1−)", "CH2 (2+ − 2−)"] : undefined),
  );

  const controls = document.createElement("div");
  controls.className = "instrument-popup__controls";
  bindInstrumentControlPersistence(controls, popup);

  // Botões Ch1-Ch4/All -- cor de fundo do PRÓPRIO canal, igual `oscwidget.ui` real (ver
  // makeChannelButton). Trocar a aba ativa também troca qual canal os knobs de Posição de
  // Tempo/Tensão abaixo editam (mesmo papel do `m_channel` em `OscWidget`).
  const tabs = document.createElement("div");
  tabs.className = "instrument-tabs";
  ([0, 1, 2, 3] as const).slice(0, channelCount).forEach((channel) => {
    tabs.appendChild(makeChannelButton(`Ch${channel + 1}`, INSTRUMENT_CHANNEL_COLORS[channel] ?? "#888", popup.activeTab === channel, () => {
      popup.activeTab = channel;
      renderInstrumentPopups();
    }));
  });
  tabs.appendChild(makeChannelButton("All", "#e6e8ec", popup.activeTab === "all", () => {
    popup.activeTab = "all";
    renderInstrumentPopups();
  }));
  controls.appendChild(tabs);
  controls.append(makeInstrumentSectionLabel("Túneis dos canais"), makeInstrumentTunnelRows(component, 4,
    differential ? ["1+", "1−", "2+", "2−"] : undefined, differential ? [0, 0, 1, 1] : undefined));

  // Knobs (disco + spinner) -- réplica do layout QDial+QLabel+PlotSpinBox de `oscwidget.ui`.
  const knobs = document.createElement("div");
  knobs.className = "instrument-knobs";
  const activeChannelIndex = popup.activeTab === "all" ? 0 : popup.activeTab;
  const activeChannel = popup.channels[activeChannelIndex] ?? popup.channels[0]!;
  const applyChannels = (fn: (channel: ScopeChannelSettings) => void) => {
    if (popup.activeTab === "all") popup.channels.forEach(fn);
    else fn(activeChannel);
  };
  knobs.appendChild(makeKnobRow(`${component.id}:timeDiv`, "Divisão de Tempo (ms)", popup.timeDivMs, 100, (v) => { popup.timeDivMs = Math.max(0.001, v); persistInstrumentPopup(popup); renderInstrumentPopups(); }, {
    dialStep: (current) => Math.max(0.001, Math.abs(current) / 100),
    reverse: true,
    min: 0.001,
  }));
  knobs.appendChild(makeKnobRow(`${component.id}:timePos`, "Posição de Tempo (ms)", activeChannel.timePosMs, 100, (v) => { applyChannels((channel) => { channel.timePosMs = v; }); persistInstrumentPopup(popup); renderInstrumentPopups(); }, {
    dialStep: () => Math.max(0.001, popup.timeDivMs / 100),
  }));
  knobs.appendChild(makeKnobRow(`${component.id}:voltDiv`, "Divisão de Tensão (V)", activeChannel.voltDiv, 0.1, (v) => { const next = Math.max(0.001, v); applyChannels((channel) => { channel.voltDiv = next; }); persistInstrumentPopup(popup); renderInstrumentPopups(); }, {
    dialStep: (current) => Math.max(0.001, Math.abs(current) / 100),
    reverse: true,
    min: 0.001,
  }));
  knobs.appendChild(makeKnobRow(`${component.id}:voltPos`, "Posição de Tensão (V)", activeChannel.voltPos, 0.1, (v) => { applyChannels((channel) => { channel.voltPos = v; }); persistInstrumentPopup(popup); renderInstrumentPopups(); }, {
    dialStep: () => Math.max(0.001, activeChannel.voltDiv / 100),
    reverse: true,
  }));
  controls.append(makeInstrumentSectionLabel("Escala e posição"), knobs);

  controls.appendChild(makeInstrumentSectionLabel("Aquisição"));
  controls.appendChild(makeFieldRow("Filtro (V)", makeNumberInput(popup.filterThreshold, 0.01, (v) => { popup.filterThreshold = Math.max(0, v); renderInstrumentPopups(); })));

  // Auto/Trigger/Esconder -- bolinhas coloridas por canal, igual `oscwidget.ui` real (réplica de
  // `autoGroup`/`triggerGroup`/`hideGroup`, ver makeExclusiveDotRow/makeToggleDotRow).
  controls.appendChild(makeExclusiveDotRow("Auto", popup.autoScaleChannel, (value) => { popup.autoScaleChannel = value; renderInstrumentPopups(); }, channelCount));
  controls.appendChild(makeExclusiveDotRow("Trigger", popup.triggerSource, (value) => { popup.triggerSource = value; renderInstrumentPopups(); }, channelCount));
  controls.appendChild(makeToggleDotRow("Esconder", popup.channels.map((c) => c.hidden), (channel) => {
    popup.channels[channel]!.hidden = !popup.channels[channel]!.hidden;
    renderInstrumentPopups();
  }, channelCount));
  controls.appendChild(makeInstrumentSectionLabel("Visualização"));

  const tracksRow = document.createElement("div");
  tracksRow.className = "instrument-field";
  const tracksLabel = document.createElement("label");
  tracksLabel.textContent = "Trilhas";
  tracksRow.appendChild(tracksLabel);
  ([1, 2, 4] as const).forEach((trackCount) => {
    const radioLabel = document.createElement("label");
    const radio = document.createElement("input");
    radio.type = "radio";
    radio.name = `scope-${component.id}-tracks`;
    radio.checked = popup.tracks === trackCount;
    radio.addEventListener("change", () => {
      popup.tracks = trackCount;
      renderInstrumentPopups();
    });
    radioLabel.append(radio, document.createTextNode(String(trackCount)));
    tracksRow.appendChild(radioLabel);
  });
  controls.appendChild(tracksRow);

  body.append(plotWrap, controls);
  return container;
}

function buildLogicPopup(popup: LogicPopupState, component: WebviewComponentModel): HTMLDivElement {
  const { container, body } = makePopupChrome(`LAnalizer-${instrumentPopupIndexSuffix(component)}`, popup);
  const history = logicChannelFor(component.id);
  const bitTraces = analyzerBitTraces(history);

  const plotWrap = document.createElement("div");
  plotWrap.className = "instrument-popup__plot";
  const plot = renderLogicPopupPlot(popup, history);
  attachInstrumentPlotInteraction(plot, popup);
  plotWrap.append(
    makeInstrumentPlotHeader("logic", `${popup.timeDivMs.toLocaleString("pt-BR", { maximumFractionDigits: 3 })} ms/div · ${history.timestampsNs.length} amostras`),
    plot,
    makeInstrumentLegend(
      Math.max(1, bitTraces.length),
      popup.hiddenChannels,
      bitTraces.map((trace) => trace.label),
      bitTraces.map((trace) => trace.channelIndex),
    ),
  );

  const controls = document.createElement("div");
  controls.className = "instrument-popup__controls";
  bindInstrumentControlPersistence(controls, popup);

  const knobs = document.createElement("div");
  knobs.className = "instrument-knobs";
  knobs.appendChild(makeKnobRow(`${component.id}:timeDiv`, "Divisão de Tempo (ms)", popup.timeDivMs, 0.1, (v) => { popup.timeDivMs = Math.max(0.000001, v); persistInstrumentPopup(popup); renderInstrumentPopups(); }, {
    dialStep: (current) => Math.max(0.000001, Math.abs(current) / 100), reverse: true, min: 0.000001,
  }));
  knobs.appendChild(makeKnobRow(`${component.id}:timePos`, "Posição de Tempo (ms)", popup.timePosMs, 100, (v) => { popup.timePosMs = v; persistInstrumentPopup(popup); renderInstrumentPopups(); }));
  controls.append(makeInstrumentSectionLabel("Base de tempo"), knobs);

  controls.appendChild(makeInstrumentSectionLabel("Canais digitais"));

  const channelRows = document.createElement("div");
  channelRows.className = "instrument-channel-rows";
  while (popup.hiddenChannels.length < bitTraces.length) popup.hiddenChannels.push(false);
  bitTraces.forEach((trace, channel) => {
    const hidden = popup.hiddenChannels[channel] ?? false;
    const row = document.createElement("div");
    row.className = "instrument-channel-row";
    const swatch = document.createElement("span");
    swatch.className = "instrument-channel-swatch";
    swatch.style.background = INSTRUMENT_CHANNEL_COLORS[trace.channelIndex] ?? "#888";
    const checkbox = document.createElement("input");
    checkbox.type = "checkbox";
    checkbox.checked = !hidden;
    checkbox.addEventListener("change", () => {
      popup.hiddenChannels[channel] = !checkbox.checked;
      renderInstrumentPopups();
    });
    row.append(swatch, checkbox, document.createTextNode(trace.label));
    channelRows.appendChild(row);
  });
  controls.appendChild(channelRows);
  controls.append(makeInstrumentSectionLabel("Fontes / barramentos"), makeAnalyzerSourceRows(component, history));

  controls.appendChild(makeInstrumentSectionLabel("Disparo"));

  const triggerRow = document.createElement("div");
  triggerRow.className = "instrument-field";
  const triggerLabel = document.createElement("label");
  triggerLabel.textContent = "Trigger";
  const triggerSelect = document.createElement("select");
  const noneOption = document.createElement("option");
  noneOption.value = "none";
  noneOption.textContent = "Nenhum";
  triggerSelect.appendChild(noneOption);
  for (let channel = 0; channel < bitTraces.length; channel++) {
    const option = document.createElement("option");
    option.value = String(channel);
    option.textContent = bitTraces[channel]?.label ?? `Ch${channel}`;
    triggerSelect.appendChild(option);
  }
  triggerSelect.value = popup.triggerChannel === "none" ? "none" : String(popup.triggerChannel);
  triggerSelect.addEventListener("change", () => {
    popup.triggerChannel = triggerSelect.value === "none" ? "none" : Number(triggerSelect.value);
    renderInstrumentPopups();
  });
  triggerRow.append(triggerLabel, triggerSelect);
  const footer = document.createElement("div");
  footer.className = "instrument-popup__footer";
  footer.appendChild(triggerRow);
  const condition = document.createElement("input");
  condition.type = "text";
  condition.className = "instrument-trigger-condition";
  condition.placeholder = "Condição / nome do sinal";
  condition.value = popup.triggerCondition;
  if (popup.pauseValidationError) {
    condition.setCustomValidity(popup.pauseValidationError);
    condition.title = popup.pauseValidationError;
  }
  condition.addEventListener("change", () => {
    popup.triggerCondition = condition.value.trim();
    persistInstrumentPopup(popup);
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestSetPauseCondition", componentId: component.id, expression: popup.triggerCondition });
  });
  footer.appendChild(condition);
  if (popup.pauseEvent) {
    const eventLabel = document.createElement("span");
    eventLabel.className = "instrument-pause-event";
    eventLabel.textContent = popup.pauseEvent.error
      ? `Erro no Core: ${popup.pauseEvent.error}`
      : `Pausa em ${(popup.pauseEvent.simulationTimeNs / 1e6).toLocaleString("pt-BR", { maximumFractionDigits: 6 })} ms`;
    eventLabel.title = JSON.stringify(popup.pauseEvent.resolvedValues);
    footer.appendChild(eventLabel);
  }

  controls.appendChild(makeFieldRow("Limiar ↑ (V)", makeNumberInput(popup.thresholdUp, 0.1, (v) => {
    popup.thresholdUp = v;
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "thresholdRising", value: v });
    renderInstrumentPopups();
  })));
  controls.appendChild(makeFieldRow("Limiar ↓ (V)", makeNumberInput(popup.thresholdDown, 0.1, (v) => {
    popup.thresholdDown = v;
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "thresholdFalling", value: v });
    renderInstrumentPopups();
  })));

  const exportButton = document.createElement("button");
  exportButton.type = "button";
  exportButton.className = "instrument-export-button";
  exportButton.textContent = "Exportar Dados";
  exportButton.addEventListener("click", () => exportLogicVcd(component, popup, history));
  footer.appendChild(exportButton);

  body.append(plotWrap, controls, footer);
  return container;
}

function exportLogicVcd(component: WebviewComponentModel, popup: LogicPopupState, history: AnalyzerVectorHistory): void {
  const traces = analyzerBitTraces(history).filter((_, channel) => !popup.hiddenChannels[channel]);
  const identifiers = "!\"#$%&'()*+,-./:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~";
  const lines = ["$date", `  ${new Date().toISOString()}`, "$end", "$timescale 1ns $end", "$scope module LasecSimul $end"];
  traces.forEach((trace, index) => lines.push(`$var wire 1 ${identifiers[index] ?? `v${index}`} ${trace.label.replace(/\s+/g, "_")} $end`));
  lines.push("$upscope $end", "$enddefinitions $end");
  history.timestampsNs.forEach((timestamp, sampleIndex) => {
    lines.push(`#${Math.max(0, Math.round(timestamp))}`);
    traces.forEach((trace, index) => lines.push(`${trace.values[sampleIndex] ?? 0}${identifiers[index] ?? `v${index}`}`));
  });
  const content = lines.join("\n") + "\n";
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestExportInstrumentData", suggestedFileName: `${component.label || component.id}.vcd`, csvContent: content });
}

/** CSV com timestamp REAL (tempo simulado, convertido pra ms -- `timestampsNs[i] / 1e6`) quando o
 * histórico real já chegou (ver `realLogicHistoryByComponentId`/`realScopeHistoryByComponentId`);
 * cai pro timestamp aproximado (intervalo de poll) só se a janela acabou de abrir e a resposta de
 * `requestInstrumentHistory` ainda não chegou. */
function exportInstrumentData(component: WebviewComponentModel, popup: InstrumentPopupState, history: AnalyzerVectorHistory | Array<{ timestampsNs: number[]; values: number[] }>): void {
  const lines: string[] = [];
  if (popup.kind === "logic") {
    const logic = history as AnalyzerVectorHistory;
    const traces = analyzerBitTraces(logic).filter((_, channel) => !popup.hiddenChannels[channel]);
    lines.push(["tempo_ms", ...traces.map((trace) => trace.label)].join(","));
    logic.timestampsNs.forEach((_, index) => {
      const timeMs = (logic.timestampsNs[index] ?? index * INSTRUMENT_POLL_INTERVAL_MS * 1e6) / 1e6;
      lines.push([timeMs, ...traces.map((trace) => trace.values[index] ?? 0)].join(","));
    });
  } else {
    const channels = history as Array<{ timestampsNs: number[]; values: number[] }>;
    const sampleCount = Math.max(0, ...channels.map((channel) => channel.values.length));
    lines.push(["tempo_ms", "ch0", "ch1", "ch2", "ch3"].join(","));
    for (let index = 0; index < sampleCount; index++) {
      const timeMs = (channels[0]?.timestampsNs[index] ?? index * INSTRUMENT_POLL_INTERVAL_MS * 1e6) / 1e6;
      lines.push([timeMs, ...channels.map((channel) => channel.values[index] ?? "")].join(","));
    }
  }
  send({
    version: WEBVIEW_MESSAGE_VERSION,
    type: "requestExportInstrumentData",
    suggestedFileName: `${component.label || component.id}.csv`,
    csvContent: lines.join("\n"),
  });
}

/** Reconstrói as janelas somente em mudanças estruturais ou de controles. A telemetria usa
 * `refreshInstrumentPopupPlots`, preservando DOM, foco, resize e gestos no hot path. */
function renderInstrumentPopups(): void {
  instrumentPopupLayer.innerHTML = "";
  for (const popup of instrumentPopups.values()) {
    const component = state.components.find((entry) => entry.id === popup.componentId);
    if (!component) {
      instrumentPopups.delete(popup.componentId);
      continue;
    }
    const element = popup.kind === "oscope" ? buildScopePopup(popup, component) : buildLogicPopup(popup, component);
    instrumentPopupLayer.appendChild(element);
  }
}

/** Atualiza somente o framebuffer e preserva foco, resize e gesto da janela. */
function refreshInstrumentPopupPlots(): void {
  const containers = Array.from(instrumentPopupLayer.querySelectorAll<HTMLElement>(".instrument-popup"));
  for (const popup of instrumentPopups.values()) {
    const container = containers.find((element) => element.dataset.componentId === popup.componentId);
    const current = container?.querySelector<SVGSVGElement>(".instrument-plot-svg");
    if (!current) continue;
    const next = popup.kind === "oscope"
      ? renderScopePopupPlot(popup, scopeChannelsFor(popup.componentId))
      : renderLogicPopupPlot(popup, logicChannelFor(popup.componentId));
    attachInstrumentPlotInteraction(next, popup);
    current.replaceWith(next);
  }
}

/** `steps`: múltiplo de 90° (1 = CW, -1 = CCW, 2 = 180° — `Ctrl+R`/`Ctrl+Shift+R`/menu "Rotacionar
 * 180", ver `.spec/archive/legacy-v2/lasecsimul.spec` seção 13.4). Sem `persistState`/`render` aqui -- quem chama em
 * grupo (`rotateSelectedComponents`) faz isso uma vez só, não por componente. */
function applyRotation(component: WebviewComponentModel, steps: 1 | -1 | 2): void {
  const nextRotation = (((component.rotation + 90 * steps + 360) % 360) as 0 | 90 | 180 | 270);
  component.rotation = nextRotation;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRotateComponent", componentId: component.id, rotation: nextRotation });
}

/** Atalho de conveniência pra rotacionar UM componente isolado (chamador cuida de persist/render) --
 * usado pelo atalho solto `r` (sem Ctrl), herdado de quando a seleção era singular. */
function rotateComponent(component: WebviewComponentModel): void {
  applyRotation(component, 1);
  persistState();
  render();
}

/** Girar componentes E rótulos externos (id/value) selecionados numa SÓ ação (pedido real: "isso
 * deve valer pra tudo, o label poder ser girado") -- Ctrl+R/menu de contexto gira o que estiver
 * selecionado, dos dois tipos ao mesmo tempo se a seleção for mista. */
// ---------------------------------------------------------------------------
// Alças de redimensionamento
// ---------------------------------------------------------------------------

/** Quanto do lado arrastado cabe na menor dimensão antes de o símbolo virar um borrão. */
const MIN_RESIZE_SIZE = 8;

/**
 * Um componente é redimensionável quando o próprio catálogo declara `width` E `height` como
 * propriedades NUMÉRICAS -- critério genérico, nunca uma lista de typeIds: hoje atende a biblioteca
 * gráfica de supervisório (`graphics.*`) e as figuras de autoria de Símbolo, e um device futuro que
 * declare as mesmas duas propriedades ganha as alças de graça.
 */
function isResizableComponent(component: WebviewComponentModel): boolean {
  return typeof component.properties.width === "number" && typeof component.properties.height === "number";
}

/** As 8 alças: cantos + meios de lado. `dx`/`dy` dizem QUAL borda cada uma move. */
const RESIZE_HANDLES: ReadonlyArray<{ id: string; dx: -1 | 0 | 1; dy: -1 | 0 | 1; cursor: string }> = [
  { id: "nw", dx: -1, dy: -1, cursor: "nwse-resize" },
  { id: "n", dx: 0, dy: -1, cursor: "ns-resize" },
  { id: "ne", dx: 1, dy: -1, cursor: "nesw-resize" },
  { id: "e", dx: 1, dy: 0, cursor: "ew-resize" },
  { id: "se", dx: 1, dy: 1, cursor: "nwse-resize" },
  { id: "s", dx: 0, dy: 1, cursor: "ns-resize" },
  { id: "sw", dx: -1, dy: 1, cursor: "nesw-resize" },
  { id: "w", dx: -1, dy: 0, cursor: "ew-resize" },
];

/**
 * Alças de redimensionar da seleção Única. Desenhadas DEPOIS dos componentes (ficam por cima) e
 * recriadas a cada `render()` -- mesmo ciclo de vida das alças de vértice de fio
 * (`renderWireCornerHandles`), inclusive o motivo: o listener nunca pode capturar um `component`
 * obsoleto.
 *
 * Só seleção de UM componente: com vários, "qual é a caixa" e "o que escala junto" deixam de ter
 * resposta óbvia, e arrastar continua movendo o grupo como sempre.
 */
function renderResizeHandles(canvasContent: HTMLElement): void {
  // Os elementos em si já foram removidos do DOM por `clearEphemeralCanvasChildren`; aqui só o
  // registro é zerado, ANTES de qualquer `return` cedo, pra nunca sobrar referência a alça morta.
  resizeHandleElements = [];
  if (state.selectedComponentIds.length !== 1) return;
  const component = activeSceneComponents().find((candidate) => candidate.id === state.selectedComponentIds[0]);
  if (!component || component.locked || !isResizableComponent(component)) return;

  // `aspect` pode vir do package inteiro (símbolos que desenham por `shapes[]`, ex: a biblioteca
  // P&ID portada) ou do spec de pintura (biblioteca nativa) -- as duas dizem a mesma coisa.
  const resolvedSource = resolvedPackageFor(component.typeId, runtimeSymbolProperties(component))?.source;
  const preserveAspect = (resolvedSource?.aspect ?? resolvedSource?.simulidePaint?.aspect) === "fixed";
  const box = componentBox(component.typeId, runtimeSymbolProperties(component));
  const rotated = rotatedComponentLocalBox(box, component.rotation, Boolean(component.flipH), Boolean(component.flipV),
    componentLocalOrigin(component.typeId, component.properties));
  const left = component.x + rotated.x;
  const top = component.y + rotated.y;

  // Device silhouettes expose only corner handles. Side handles imply independent axis scaling,
  // which would turn ISA bubbles into ellipses and deform pumps, valves and vessel heads.
  const handles = preserveAspect ? RESIZE_HANDLES.filter((handle) => handle.dx !== 0 && handle.dy !== 0) : RESIZE_HANDLES;
  for (const handle of handles) {
    const el = document.createElement("div");
    el.className = "resize-handle";
    el.style.cursor = handle.cursor;
    el.style.left = `${left + ((handle.dx + 1) / 2) * rotated.width}px`;
    el.style.top = `${top + ((handle.dy + 1) / 2) * rotated.height}px`;
    el.addEventListener("pointerdown", (event) => {
      if (event.button !== 0) return;
      event.preventDefault();
      event.stopPropagation();
      const startClientX = event.clientX;
      const startClientY = event.clientY;
      const startWidth = component.properties.width as number;
      const startHeight = component.properties.height as number;
      const startX = component.x;
      const startY = component.y;
      // A caixa gira junto com o componente (`rotatedComponentLocalBox`), mas `width`/`height` são
      // sempre do desenho CANÔNICO (rotation=0) -- em 90°/270° o eixo da tela troca com o do
      // desenho, senão arrastar a alça lateral engordaria o símbolo na direção errada.
      const swapped = component.rotation === 90 || component.rotation === 270;

      const apply = (moveEvent: PointerEvent, commit: boolean) => {
        const zoom = state.viewport.zoom || 1;
        const rawX = (moveEvent.clientX - startClientX) / zoom;
        const rawY = (moveEvent.clientY - startClientY) / zoom;
        const alongWidth = swapped ? rawY : rawX;
        const alongHeight = swapped ? rawX : rawY;
        const widthEdge = swapped ? handle.dy : handle.dx;
        const heightEdge = swapped ? handle.dx : handle.dy;

        const { width, height } = resizedComponentSize({
          startWidth,
          startHeight,
          deltaWidth: alongWidth,
          deltaHeight: alongHeight,
          widthEdge,
          heightEdge,
          minSize: MIN_RESIZE_SIZE,
          preserveAspect,
        });

        // Arrastar a borda esquerda/topo tem que mover a ORIGEM junto, senão a borda oposta é que
        // andaria -- a borda sob o cursor precisa ficar onde o cursor está.
        component.properties.width = width;
        component.properties.height = height;
        component.x = handle.dx < 0 ? startX + (startWidth - width) : startX;
        component.y = handle.dy < 0 ? startY + (startHeight - height) : startY;

        const el = componentElementsById.get(component.id);
        if (el) updateComponentElement(el, component);
        if (commit) {
          // Mesmo caminho de qualquer edição de propriedade: o host persiste e (quando o typeId
          // existe no Core) repassa. Elemento gráfico tem `pinCount: 0` e nunca chega ao Core.
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "width", value: width });
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "height", value: height });
          persistState();
          render();
        }
      };

      const onMove = (moveEvent: PointerEvent) => apply(moveEvent, false);
      const onUp = (upEvent: PointerEvent) => {
        el.removeEventListener("pointermove", onMove);
        el.removeEventListener("pointerup", onUp);
        el.removeEventListener("pointercancel", onUp);
        isDraggingComponent = false;
        apply(upEvent, true);
      };
      isDraggingComponent = true;
      el.setPointerCapture(event.pointerId);
      el.addEventListener("pointermove", onMove);
      el.addEventListener("pointerup", onUp, { once: true });
      el.addEventListener("pointercancel", onUp, { once: true });
    });
    canvasContent.appendChild(el);
    resizeHandleElements.push(el);
  }
}

/**
 * Z-order da cena. A ordem de empilhamento É a ordem do array de componentes (quem vem depois
 * desenha por cima, ver `render()`), e essa ordem JÁ é preservada na serialização
 * (`ProjectSerializer`/`subcircuitDocument` gravam `components[]` na ordem) -- por isso reordenar o
 * array é a implementação inteira, sem nenhum campo `zIndex` novo no modelo nem no arquivo.
 *
 * Telas de processo dependem disso: casco do tanque -> líquido -> tubo -> válvula -> instrumento ->
 * texto é uma pilha, não um conjunto.
 *
 * `splice` no MESMO array (nunca `state.components = [...]`) porque `activeSceneComponents()`
 * devolve a referência viva da cena ativa (circuito/Símbolo/Ícone) -- trocar o objeto quebraria
 * quem guardou a referência.
 */
function reorderSelectedComponents(mode: ZOrderMode): void {
  const components = activeSceneComponents();
  const nextOrder = reorderedZOrder(
    components.map((component) => component.id),
    new Set(state.selectedComponentIds),
    mode,
  );
  // `undefined` == nada mudou (já está na ponta da pilha, seleção vazia, tudo selecionado). Sair
  // aqui evita gravar o projeto e repintar à toa -- segurar `Ctrl+]` no topo vira no-op de verdade.
  if (!nextOrder) return;

  const byId = new Map(components.map((component) => [component.id, component]));
  // `splice` no MESMO array, nunca `state.components = [...]`: `activeSceneComponents()` devolve a
  // referência viva da cena ativa (circuito/Símbolo/Ícone) e trocar o objeto quebraria quem guardou
  // essa referência.
  components.splice(0, components.length, ...nextOrder.map((id) => byId.get(id)!));
  persistState();
  render();
}

function rotateSelectedComponents(steps: 1 | -1 | 2): void {
  const components = getSelectedComponents();
  const labels = getSelectedTextLabels();
  if (components.length === 0 && labels.length === 0) return;
  for (const component of components) applyRotation(component, steps);
  for (const { component, kind } of labels) {
    const next = nextLabelRotation(externalLabelRotation(component, kind), steps);
    setExternalLabelLayout(component, kind, { rotation: next });
  }
  persistState();
  render();
}

/** Espelha o símbolo no eixo dado -- só altera a flag visual (`flipH`/`flipV`); pinos continuam
 * identificados pelo mesmo `pinId`, então fios já conectados não precisam de nenhum ajuste no
 * Core (mesma lógica de `applyRotation`: puramente visual). */
function applyFlip(component: WebviewComponentModel, axis: "horizontal" | "vertical"): void {
  const flipsLocalHorizontal = component.rotation === 0 || component.rotation === 180;
  if (axis === "horizontal") {
    if (flipsLocalHorizontal) component.flipH = !component.flipH;
    else component.flipV = !component.flipV;
  } else {
    if (flipsLocalHorizontal) component.flipV = !component.flipV;
    else component.flipH = !component.flipH;
  }
  send({
    version: WEBVIEW_MESSAGE_VERSION,
    type: "requestFlipComponent",
    componentId: component.id,
    flipH: Boolean(component.flipH),
    flipV: Boolean(component.flipV),
  });
}

function flipSelectedComponents(axis: "horizontal" | "vertical"): void {
  const components = getSelectedComponents();
  if (components.length === 0) return;
  for (const component of components) applyFlip(component, axis);
  persistState();
  render();
}

/** Item movível genérico -- componente OU rótulo externo (id/value), pedido real: "textos,
 * independentemente dos pinos" + "rótulos + componentes juntos". Move/alinha/distribui/gira tratam
 * os dois uniformemente por posição ABSOLUTA (mundo), nunca por `x`/`y` cru de um componente (que
 * não existe pra um rótulo -- a posição dele é `component.x/y` + offset PRÓPRIO, ver
 * `externalLabelOffset`). */
type MovableRef =
  | { kind: "component"; component: WebviewComponentModel }
  | { kind: "label"; component: WebviewComponentModel; labelKind: ExternalLabelKind };

function movableRefPosition(ref: MovableRef): Point {
  if (ref.kind === "component") return { x: ref.component.x, y: ref.component.y };
  const offset = externalLabelOffset(ref.component, ref.labelKind);
  return { x: ref.component.x + offset.x, y: ref.component.y + offset.y };
}

function setMovableRefPosition(ref: MovableRef, pos: Point): void {
  if (ref.kind === "component") {
    ref.component.x = pos.x;
    ref.component.y = pos.y;
    return;
  }
  setExternalLabelLayout(ref.component, ref.labelKind, { x: pos.x - ref.component.x, y: pos.y - ref.component.y });
}

/** Componentes selecionados na ORDEM DE SELEÇÃO real (`state.selectedComponentIds`, ordem de
 * clique/toggle -- ver `toggleComponentSelection`), NUNCA a ordem de `getSelectedComponents()`
 * (ordem da CENA, irrelevante aqui). Alinhar/distribuir definem "primeiro"/"último" pela seleção do
 * usuário (pedido original: "considere como primeiro item o primeiro selecionado e como último o
 * último selecionado"), não por posição/x/y nem ordem de criação. Filtra ids obsoletos (defensivo,
 * mesmo cuidado de sempre -- um id pode ter sido apagado por fora entre selecionar e o clique no
 * menu). Funciona igual pra qualquer typeId (`pinos, textos, figuras e componentes` do pedido) porque
 * todos são o mesmo `WebviewComponentModel` com `x`/`y`. */
function selectedComponentsInSelectionOrder(): WebviewComponentModel[] {
  const scene = activeSceneComponents();
  return state.selectedComponentIds
    .map((id) => scene.find((component) => component.id === id))
    .filter((component): component is WebviewComponentModel => component !== undefined);
}

/** União de componentes + rótulos selecionados -- componentes primeiro (na ordem de seleção deles),
 * rótulos depois (na ordem de seleção deles). Pra seleção PURA de um dos dois tipos (o caso comum:
 * só rótulos, ou só componentes), a ordem resultante é exatamente a ordem de seleção real -- só uma
 * seleção MISTA (ambos não-vazios) usa esta concatenação como aproximação razoável de "primeiro/
 * último", já que os dois tipos têm arrays de ordem próprios e independentes. */
function selectedMovableRefsInSelectionOrder(): MovableRef[] {
  const components: MovableRef[] = selectedComponentsInSelectionOrder().map((component) => ({ kind: "component", component }));
  const labels: MovableRef[] = getSelectedTextLabels().map(({ component, kind }) => ({ kind: "label", component, labelKind: kind }));
  return [...components, ...labels];
}

/** Alinhar horizontalmente pelo primeiro item: todo mundo recebe a MESMA posição vertical (`y`) do
 * primeiro selecionado -- `x`/rotação/tamanho/demais propriedades intocados (pedido original:
 * "preserve tamanhos, rotações e demais propriedades"). */
function alignSelectedItemsHorizontally(): void {
  const refs = selectedMovableRefsInSelectionOrder();
  if (refs.length < 2) return;
  const firstY = movableRefPosition(refs[0]!).y;
  for (const ref of refs) {
    const pos = movableRefPosition(ref);
    setMovableRefPosition(ref, { x: pos.x, y: firstY });
  }
  persistState();
  render();
}

/** Alinhar verticalmente pelo primeiro item: todo mundo recebe a MESMA posição horizontal (`x`) do
 * primeiro selecionado. */
function alignSelectedItemsVertically(): void {
  const refs = selectedMovableRefsInSelectionOrder();
  if (refs.length < 2) return;
  const firstX = movableRefPosition(refs[0]!).x;
  for (const ref of refs) {
    const pos = movableRefPosition(ref);
    setMovableRefPosition(ref, { x: firstX, y: pos.y });
  }
  persistState();
  render();
}

/** Distribuir igualmente na horizontal: primeiro e último selecionados ficam FIXOS, os demais (na
 * MESMA ordem de seleção, não reordenados por posição atual) recebem `x` igualmente espaçado entre
 * os dois -- só `x` muda, `y`/rotação/tamanho intocados (distribuição É só ao longo de 1 eixo, mesmo
 * princípio de ferramentas de design como Figma/Illustrator). Precisa de pelo menos 3 itens -- com 2,
 * não sobra nenhum "demais" pra espaçar (gate também no menu de contexto). */
function distributeSelectedItemsHorizontally(): void {
  const refs = selectedMovableRefsInSelectionOrder();
  if (refs.length < 3) return;
  const firstPos = movableRefPosition(refs[0]!);
  const lastPos = movableRefPosition(refs[refs.length - 1]!);
  const span = lastPos.x - firstPos.x;
  const steps = refs.length - 1;
  for (let index = 1; index < refs.length - 1; index += 1) {
    const pos = movableRefPosition(refs[index]!);
    setMovableRefPosition(refs[index]!, { x: firstPos.x + (span * index) / steps, y: pos.y });
  }
  persistState();
  render();
}

/** Distribuir igualmente na vertical: mesmo princípio de `distributeSelectedItemsHorizontally`, só
 * `y` muda. */
function distributeSelectedItemsVertically(): void {
  const refs = selectedMovableRefsInSelectionOrder();
  if (refs.length < 3) return;
  const firstPos = movableRefPosition(refs[0]!);
  const lastPos = movableRefPosition(refs[refs.length - 1]!);
  const span = lastPos.y - firstPos.y;
  const steps = refs.length - 1;
  for (let index = 1; index < refs.length - 1; index += 1) {
    const pos = movableRefPosition(refs[index]!);
    setMovableRefPosition(refs[index]!, { x: pos.x, y: firstPos.y + (span * index) / steps });
  }
  persistState();
  render();
}

/**
 * Converte a seleção de componentes na representação geométrica do IPD. O `bounds` é a caixa local
 * realmente transformada pelo mesmo pivô/rotação/espelhamento do SVG; isto evita alinhar a âncora
 * invisível quando um túnel ou símbolo assimétrico ocupa outra região depois de girado.
 */
function selectedIpdAlignmentNodes(): IpdAlignmentNode[] {
  return selectedComponentsInSelectionOrder().map((component) => {
    const box = componentBox(component.typeId, component.properties);
    const bounds = rotatedComponentLocalBox(
      box,
      component.rotation,
      Boolean(component.flipH),
      Boolean(component.flipV),
      componentLocalOrigin(component.typeId, component.properties),
    );
    return {
      id: component.id,
      x: component.x,
      y: component.y,
      width: box.width,
      height: box.height,
      rotation: component.rotation,
      bounds,
    };
  });
}

function applyIpdNodeMoves(moves: Array<{ id: string; x: number; y: number }>): void {
  const byId = new Map(moves.map((move) => [move.id, move]));
  for (const component of activeSceneComponents()) {
    const move = byId.get(component.id);
    if (!move) continue;
    component.x = move.x;
    component.y = move.y;
  }
  persistState();
  render();
}

function alignSelectedComponentsByIpdGeometry(mode: IpdAlignMode): void {
  const nodes = selectedIpdAlignmentNodes();
  if (nodes.length < 2) return;
  applyIpdNodeMoves(alignIpdNodes(nodes, mode));
}

function distributeSelectedComponentsByIpdGeometry(axis: "h" | "v"): void {
  const nodes = selectedIpdAlignmentNodes();
  if (nodes.length < 3) return;
  applyIpdNodeMoves(distributeIpdNodes(nodes, axis));
}

/** Mantém os comandos legados visíveis e agrupa a semântica espacial do IPD num submenu próprio. */
function ipdGeometryMenuItems(selectedComponentCount: number): ContextMenuItem[] {
  if (selectedComponentCount < 2) return [];
  const items: ContextMenuItem[] = [
    { label: t("ipdAlignLeft"), onClick: () => alignSelectedComponentsByIpdGeometry("left") },
    { label: t("ipdAlignRight"), onClick: () => alignSelectedComponentsByIpdGeometry("right") },
    { label: t("ipdAlignTop"), onClick: () => alignSelectedComponentsByIpdGeometry("top") },
    { label: t("ipdAlignBottom"), onClick: () => alignSelectedComponentsByIpdGeometry("bottom") },
    { label: t("ipdAlignCenterHorizontal"), onClick: () => alignSelectedComponentsByIpdGeometry("center-h") },
    { label: t("ipdAlignCenterVertical"), onClick: () => alignSelectedComponentsByIpdGeometry("center-v") },
  ];
  if (selectedComponentCount >= 3) {
    items.push(
      { kind: "separator" },
      { label: t("ipdDistributeHorizontal"), onClick: () => distributeSelectedComponentsByIpdGeometry("h") },
      { label: t("ipdDistributeVertical"), onClick: () => distributeSelectedComponentsByIpdGeometry("v") },
    );
  }
  return [{ label: t("ipdGeometryAlignment"), items }];
}

interface ComponentVisualFlags {
  catalogEntry: WebviewComponentCatalogEntry | undefined;
  isPushButton: boolean;
  isSwitchToggle: boolean;
  isToggleClickable: boolean;
  isFixedVolt: boolean;
  /** Clock e gerador de onda: o botão do símbolo liga/desliga (`running`, o Running do SimulIDE). */
  isRunToggle: boolean;
  isExpandableInstrument: boolean;
  isJoystick: boolean;
  isEncoder: boolean;
  isTouchpad: boolean;
  isRail: boolean;
  isTunnel: boolean;
  isMeter: boolean;
  isVoltmeter: boolean;
  hasPackageVisual: boolean;
  isMissingSubcircuitRef: boolean;
  isMissingDeviceRef: boolean;
}

/** Ponto único de "que categoria visual/interativa este componente é" -- ANTES calculado duas vezes
 * (`createComponentElement`/`updateComponentElement`), com `isPushButton`/`isSwitchToggle`/
 * `isFixedVolt` repetidos idênticos nos dois (UI-11/PC-12). ABI v2 (interactionKind/viewSpec
 * interaction) tem prioridade; typeId hardcoded só cobre exceção específica de CSS/glifo
 * (`isSwitchToggle`/`isFixedVolt`/`isRail`/`isTunnel`/`isVoltmeter`) sem equivalente genérico ainda. */
function componentVisualFlags(component: WebviewComponentModel): ComponentVisualFlags {
  const catalogEntry = catalogEntryFor(component.typeId);
  const catalogInteractionKind = catalogEntry?.interactionKind ?? interactionKindFor(component.typeId);
  return {
    catalogEntry,
    isPushButton: catalogInteractionKind === "momentary",
    isSwitchToggle: component.typeId === "switches.switch",
    isToggleClickable: catalogInteractionKind === "toggle",
    isFixedVolt: component.typeId === "sources.fixed_volt",
    isRunToggle: component.typeId === "sources.clock" || component.typeId === "sources.wave_gen",
    isExpandableInstrument: instrumentHistoryKind(component.typeId) !== undefined,
    isJoystick: catalogInteractionKind === "joystick" || Boolean(viewSpecInteractionFor(component.typeId, "dragVector")),
    isEncoder: catalogInteractionKind === "encoder" || Boolean(viewSpecInteractionFor(component.typeId, "dragAngular")),
    isTouchpad: catalogInteractionKind === "touchpad" || Boolean(viewSpecInteractionFor(component.typeId, "touchPoint")),
    isRail: component.typeId === "sources.rail",
    isTunnel: component.typeId === TUNNEL_TYPE_ID,
    isMeter: component.typeId.startsWith("meters.") || component.typeId === "instruments.voltmeter",
    isVoltmeter: component.typeId === "instruments.voltmeter",
    hasPackageVisual: Boolean(catalogEntry?.package || (component.properties.logicSymbol === true && catalogEntry?.logicSymbolPackage)),
    isMissingSubcircuitRef: Boolean(component.subcircuitRef) && !catalogEntry,
    isMissingDeviceRef: Boolean(component.deviceRef) && !catalogEntry?.externalReferencePath,
  };
}

function graphicalActionTarget(component: WebviewComponentModel): {
  config: NonNullable<ReturnType<typeof graphicalActionConfig>>;
  target: WebviewComponentModel;
} | undefined {
  const config = graphicalActionConfig(component.properties) ?? (component.typeId === "graphics.slider" ? {
    targetId: component.id,
    property: "value",
    mode: "set" as const,
    value: Number(component.properties.value ?? 50),
    releaseValue: 0,
    step: Number(component.properties.actionStep ?? 1),
    minimum: Number(component.properties.actionMin ?? 0),
    maximum: Number(component.properties.actionMax ?? 100),
  } : undefined);
  if (!config) return undefined;
  const target = state.components.find((entry) => entry.id === config.targetId);
  if (!target || !graphicalActionPropertyNames(target).some((property) => property.id === config.property)) return undefined;
  return { config, target };
}

/**
 * Commits an operator action through the existing property authority. The
 * graphical widget never writes to the Core directly and never creates a
 * parallel variable namespace: it addresses a stable component id and one of
 * that component's ordinary properties.
 */
function applyGraphicalOperatorAction(
  component: WebviewComponentModel,
  phase: GraphicalActionPhase,
  inputValue?: GraphicalActionValue,
  preview = false,
): boolean {
  const resolved = graphicalActionTarget(component);
  if (!resolved) return false;
  const currentValue = resolved.target.properties[resolved.config.property];
  const nextValue = resolveGraphicalActionValue(resolved.config, currentValue, phase, inputValue);
  if (nextValue === undefined) return false;

  resolved.target.properties[resolved.config.property] = nextValue;
  send({
    version: WEBVIEW_MESSAGE_VERSION,
    type: preview ? "requestPreviewProperty" : "requestUpdateProperty",
    componentId: resolved.target.id,
    name: resolved.config.property,
    value: nextValue,
  });

  // Keep an unbound operator readable while editing/running. A configured
  // binding remains authoritative because runtimeSymbolProperties projects it
  // over this persisted fallback value.
  const displayValue = graphicalActionDisplayValue(resolved.config, nextValue, phase);
  if (displayValue !== undefined) {
    component.properties.value = displayValue;
    if (resolved.target.id !== component.id || resolved.config.property !== "value") {
      if (component.typeId === "graphics.slider" || !preview) {
        send({ version: WEBVIEW_MESSAGE_VERSION, type: preview ? "requestPreviewProperty" : "requestUpdateProperty",
          componentId: component.id, name: "value", value: displayValue });
      }
    }
  }

  const targetElement = componentElementsById.get(resolved.target.id);
  if (targetElement) updateComponentElement(targetElement, resolved.target);
  const operatorElement = componentElementsById.get(component.id);
  if (operatorElement) updateComponentElement(operatorElement, component);
  if (!preview) persistState();
  return true;
}

function attachGraphicalOperatorInteraction(
  el: HTMLElement,
  liveComponent: () => WebviewComponentModel | undefined,
): void {
  const typeId = el.dataset.typeId ?? "";
  if (!isGraphicalActionTypeId(typeId)) return;

  const consumeInRun = (event: Event): WebviewComponentModel | undefined => {
    if (simulationStatus !== "running") return undefined;
    event.preventDefault();
    event.stopImmediatePropagation();
    return liveComponent();
  };

  if (typeId === "graphics.numeric_input" || typeId === "graphics.setpoint") {
    el.addEventListener("pointerdown", (event) => {
      if (simulationStatus === "running" && event.button === 0) {
        event.preventDefault();
        event.stopImmediatePropagation();
      }
    }, { capture: true });
    el.addEventListener("dblclick", (event) => {
      const component = consumeInRun(event);
      if (!component) return;
      const resolved = graphicalActionTarget(component);
      if (!resolved) return;
      const initial = component.properties.value ?? resolved.target.properties[resolved.config.property] ?? "";
      const answer = window.prompt(component.typeId === "graphics.setpoint" ? "Novo setpoint:" : "Novo valor:", String(initial));
      if (answer === null) return;
      const numeric = Number(answer.replace(",", "."));
      if (!Number.isFinite(numeric)) return;
      applyGraphicalOperatorAction(component, "input", numeric);
    }, { capture: true });
    return;
  }

  el.addEventListener("pointerdown", (event) => {
    if (!(event instanceof PointerEvent) || event.button !== 0) return;
    // The first click selects the slider. Only a subsequent drag on its thumb
    // operates it; a click on the track must never jump the process value.
    // In operation (presentation) nothing is selectable: dragging the thumb is enough.
    if (typeId === "graphics.slider" &&
        ((!hmiPresentationMode && !el.classList.contains("selected")) ||
         !(event.target instanceof Element) || !event.target.closest(".slider-thumb-hit"))) return;
    const component = consumeInRun(event);
    if (!component) return;
    const resolved = graphicalActionTarget(component);
    if (!resolved) return;
    el.classList.add("component--operator-active");
    el.setPointerCapture(event.pointerId);

    if (typeId === "graphics.slider") {
      isDraggingGraphicalOperator = true;
      const initialTargetValue = resolved.target.properties[resolved.config.property];
      const initialDisplayValue = component.properties.value;
      const minimum = resolved.config.minimum ?? 0;
      const maximum = resolved.config.maximum ?? 100;
      const rawStartValue = Number(initialTargetValue ?? initialDisplayValue ?? minimum);
      const startValue = Number.isFinite(rawStartValue)
        ? Math.max(Math.min(minimum, maximum), Math.min(Math.max(minimum, maximum), rawStartValue))
        : minimum;
      const localX = (pointer: PointerEvent): number => {
        const body = el.querySelector<SVGGElement>(".component__symbol-body");
        const matrix = body?.getScreenCTM();
        if (matrix) return new DOMPoint(pointer.clientX, pointer.clientY).matrixTransform(matrix.inverse()).x;
        const rect = el.getBoundingClientRect();
        return (pointer.clientX - rect.left) * 212 / Math.max(1, rect.width);
      };
      const startX = localX(event);
      let moved = false;
      const applyPointer = (pointer: PointerEvent, preview: boolean): void => {
        const delta = localX(pointer) - startX;
        if (!moved && Math.abs(delta) < 1) return;
        moved = true;
        const value = Math.max(Math.min(minimum, maximum), Math.min(Math.max(minimum, maximum), startValue + delta * (maximum - minimum) / 198));
        applyGraphicalOperatorAction(component, "input", value, preview);
        el.classList.add("component--operator-active");
      };
      const onMove = (moveEvent: PointerEvent): void => applyPointer(moveEvent, true);
      const finish = (upEvent: PointerEvent): void => {
        el.removeEventListener("pointermove", onMove);
        el.removeEventListener("pointerup", finish);
        el.removeEventListener("pointercancel", cancel);
        el.classList.remove("component--operator-active");
        if (moved) applyPointer(upEvent, false);
        isDraggingGraphicalOperator = false;
      };
      const cancel = (): void => {
        el.removeEventListener("pointermove", onMove);
        el.removeEventListener("pointerup", finish);
        el.removeEventListener("pointercancel", cancel);
        el.classList.remove("component--operator-active");
        isDraggingGraphicalOperator = false;
        // Preview is intentionally transient. If the pointer gesture is
        // cancelled, restore both local models so the next paint cannot leave
        // a value on screen that was never committed to the project/Core.
        if (initialTargetValue === undefined) delete resolved.target.properties[resolved.config.property];
        else resolved.target.properties[resolved.config.property] = initialTargetValue;
        if (initialDisplayValue === undefined) delete component.properties.value;
        else component.properties.value = initialDisplayValue;
        if (typeof initialTargetValue === "number" || typeof initialTargetValue === "boolean" || typeof initialTargetValue === "string") {
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestPreviewProperty",
            componentId: resolved.target.id, name: resolved.config.property, value: initialTargetValue });
        }
        if ((resolved.target.id !== component.id || resolved.config.property !== "value") &&
            (typeof initialDisplayValue === "number" || typeof initialDisplayValue === "boolean" || typeof initialDisplayValue === "string")) {
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestPreviewProperty",
            componentId: component.id, name: "value", value: initialDisplayValue });
        }
        const targetElement = componentElementsById.get(resolved.target.id);
        if (targetElement) updateComponentElement(targetElement, resolved.target);
        updateComponentElement(el, component);
      };
      el.addEventListener("pointermove", onMove);
      el.addEventListener("pointerup", finish);
      el.addEventListener("pointercancel", cancel);
      return;
    }

    if (resolved.config.mode === "momentary") {
      applyGraphicalOperatorAction(component, "press");
      el.classList.add("component--operator-active");
    }
    const finish = (): void => {
      el.removeEventListener("pointerup", finish);
      el.removeEventListener("pointercancel", cancel);
      el.classList.remove("component--operator-active");
      if (resolved.config.mode === "momentary") applyGraphicalOperatorAction(component, "release");
      else applyGraphicalOperatorAction(component, "activate");
    };
    const cancel = (): void => {
      el.removeEventListener("pointerup", finish);
      el.removeEventListener("pointercancel", cancel);
      el.classList.remove("component--operator-active");
      if (resolved.config.mode === "momentary") applyGraphicalOperatorAction(component, "release");
    };
    el.addEventListener("pointerup", finish);
    el.addEventListener("pointercancel", cancel);
  }, { capture: true });
}

/** Cria o elemento `.component` UMA VEZ por id (reaproveitado entre renders, ver
 * `componentElementsById`) -- registra aqui SÓ os listeners de longa duração (clique/seleção,
 * duplo-clique, menu de contexto, arrastar, popup de instrumento). Reconciliação incremental
 * (.spec/archive/legacy-v2/lasecsimul-native-devices.spec): pintura visual (posição/classe/SVG/pinos) fica inteira em
 * `updateComponentElement`, chamada daqui pra pintura inicial e de novo em TODO `render()` seguinte
 * pro mesmo id -- nunca recria o wrapper nem os listeners abaixo, só atualiza.
 *
 * Listeners aqui NUNCA capturam `component` por referência: mensagens "init"/"syncState" do host
 * substituem `state` inteiro (objetos novos, mesmo id) toda vez que algo muda no projeto, então uma
 * closure que capturasse o objeto leria dados desatualizados depois do primeiro `syncState` seguinte
 * à criação. Toda leitura de campo MUTÁVEL (x/y/properties/exposed/...) relê via `liveComponent()`
 * (busca por id, sempre atual); só `componentId` e flags derivadas de `typeId` (também imutável pro
 * tempo de vida da instância) são seguros pra capturar uma vez. */
function createComponentElement(component: WebviewComponentModel): HTMLElement {
  const el = document.createElement("div");
  const componentId = component.id;
  el.dataset.componentId = componentId;
  el.dataset.typeId = component.typeId;

  const liveComponent = (): WebviewComponentModel | undefined =>
    activeSceneComponents().find((entry) => entry.id === componentId);
  let suppressNextDialComponentClick = false;

  attachGraphicalOperatorInteraction(el, liveComponent);
  attachMathParameterInteraction(el, liveComponent);
  attachLabWidgetInteraction(el, liveComponent);

  // ABI v2 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec): isPushButton vem de interactionKind (genérico);
  // isToggleClickable é o conceito genérico de "clicar no toggle-hit-zone alterna `closed`" -- cobre
  // switch E switch_dip (e qualquer typeId futuro de interactionKind "toggle" que use a mesma
  // propriedade `closed`), sem precisar de um bucket por typeId (bug real: switch_dip não tinha
  // NENHUM handler de clique, só um `isSwitchToggle` escopado a "switches.switch" via canToggle).
  const { isPushButton, isToggleClickable, isFixedVolt, isRunToggle, isExpandableInstrument, isJoystick, isEncoder, isTouchpad } =
    componentVisualFlags(component);

  // Clique-pra-alternar (push/switch/fixed-volt) é desambiguado de ARRASTAR dentro do handler
  // genérico de `pointerdown` mais abaixo (ver `DRAG_THRESHOLD_PX`) -- antes disto, estes 3 tipos
  // tinham handler PRÓPRIO que chamava `stopImmediatePropagation()` e alternava direto no
  // `pointerdown`, impedindo COMPLETAMENTE o handler genérico de arrastar de rodar (bug relatado
  // 2026-06-30: "os botões onde tem ação eu não consigo mover, sempre acha que é clicar").

  if (isExpandableInstrument) {
    el.addEventListener("click", (event) => {
      if (!(event.target instanceof Element) || !event.target.closest(".meter-expand-button")) return;
      event.preventDefault();
      event.stopImmediatePropagation();
      const current = liveComponent();
      if (current) toggleInstrumentPopup(current);
    }, { capture: true });
  }

  if (isEncoder) {
    el.addEventListener("focusin", (event) => {
      const hitZone = event.target instanceof Element
        ? event.target.closest(".encoder-hit-zone, .viewspec-interaction-dragAngular")
        : null;
      const comp = liveComponent();
      if (!hitZone || !comp || activeDialComponentId === comp.id) return;
      activateOnlyDial(comp, hitZone);
      persistState();
    });

    el.addEventListener("wheel", (event) => {
      const hitZone = event.target instanceof Element
        ? event.target.closest(".encoder-hit-zone, .viewspec-interaction-dragAngular")
        : null;
      if (!hitZone) return;
      event.preventDefault();
      event.stopPropagation();
      const comp = liveComponent();
      if (!comp) return;
      const turn = viewSpecInteractionFor(comp.typeId, "dragAngular");
      if (!turn) return;
      activateOnlyDial(comp, hitZone);
      const positionProp = turn?.prop ?? "position";
      const currentPos = numericComponentProperty(comp, positionProp, 0);
      const range = resolvedAngularDial(comp, turn);
      if (turn?.continuous && range.clamp) {
        const newValue = steppedDialValue(currentPos, event.deltaY > 0 ? 1 : -1, event.shiftKey, range);
        if (Math.abs(newValue - currentPos) < 1e-12) return;
        setDialValue(comp, turn, el, newValue, false);
        persistState();
        return;
      }
      const delta = event.deltaY > 0 ? 1 : -1;
      const newPos = currentPos + delta * (range.step > 0 ? range.step : 1);
      setDialValue(comp, turn, el, newPos, false);
      persistState();
    }, { passive: false });
  }

  el.addEventListener("click", (event) => {
    event.stopPropagation();
    if (hmiPresentationMode) return;
    if (suppressNextDialComponentClick) {
      suppressNextDialComponentClick = false;
      event.preventDefault();
      return;
    }
    if (event.target instanceof Element && event.target.closest(".encoder-hit-zone, .viewspec-interaction-dragAngular")) {
      const current = liveComponent();
      if (current) activateOnlyDial(current, event.target.closest(".encoder-hit-zone, .viewspec-interaction-dragAngular"));
      persistState();
      return;
    }
    if (event.shiftKey) toggleComponentSelection(componentId);
    else selectOnlyComponent(componentId);
    persistState();
    render();
    if (event.detail >= 2) {
      const clicked = liveComponent();
      if (clicked?.typeId === "sl.scope") {
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenScope", componentId: clicked.id });
        return;
      }
      queueMicrotask(openSelectedProperties);
    }
  });

  el.addEventListener("contextmenu", (event) => {
    // O menu customizado do LasecSimul deve sempre prevalecer sobre o menu nativo da Webview.
    // Se `preventDefault` ficar só no `showContextMenu(...)` ao final, qualquer retorno antecipado
    // (ou render custoso antes dele) pode deixar o menu nativo "vazar" de forma intermitente.
    // NUNCA `stopPropagation()` aqui -- precisa borbulhar até `window`/`document` pro host da
    // Webview ver `defaultPrevented` e não abrir o menu nativo (Cortar/Copiar/Colar) por cima do
    // nosso; `canvas` (ancestor) já ignora o evento quando `defaultPrevented` (ver seu handler).
    event.preventDefault();
    if (hmiPresentationMode) {
      if (visualRole) showContextMenu(event, visualRoleMenuItems());
      return;
    }
    const component = liveComponent();
    if (!component) {
      hideContextMenu();
      return;
    }
    const terminalPinId = editingTerminalsComponentId === component.id
      ? (event.target instanceof Element
        ? event.target.closest<SVGCircleElement>(".pin-terminal")?.dataset.pinId : undefined) ?? editingTerminalsPinId
      : undefined;
    if (terminalPinId && component.pins.some((pin) => pin.id === terminalPinId)) {
      editingTerminalsPinId = terminalPinId;
      render();
      showContextMenu(event, editedTerminalMenuItems(component, terminalPinId));
      return;
    }
    const catalogEntry = catalogEntryFor(component.typeId);
    if (!isComponentSelected(component.id)) selectOnlyComponent(component.id);
    persistState();
    render();
    const selectedComponents = getSelectedComponents();
    const isGroup = selectedComponents.length > 1;
    const sourceId = catalogEntry?.registeredSourceId;
    // Edição em lote (rule 1-11, `batchProperties.ts`): seleção múltipla agora abre o diálogo em
    // lote em vez de esconder "Propriedades" (comportamento antigo -- só o 1º componente era
    // editável, o resto silenciosamente ignorado). Ações de instância única abaixo (submenu de
    // subcircuito exposto, "Abrir Subcircuito") continuam gated por `isGroup`, sem sentido em lote.
    // The persistent, collapsible inspector on the opposite sidebar owns
    // property editing. A normal selection refreshes it immediately.
    // Menu da instância do subcircuito no circuito principal: ações da própria instância ficam
    // aqui; os componentes internos expostos aparecem em submenus separados.
    const isSubcircuitWithPackage = !isGroup && Boolean(sourceId) && catalogEntry?.registeredSourceKind === "subcircuit-file";
    const exposedSubmenuItems: ContextMenuItem[] = !isGroup && isSubcircuitWithPackage ? buildExposedComponentMenuItems(component) : [];
    // "Abrir Subcircuito" -- entra no circuito INTERNO do `.lssubcircuit` já registrado (ver
    // `extension.ts::openSubcircuitForEditingCommand`); fica logo após o(s) submenu(s) de
    // componente(s) expostos, ainda antes de Copiar/Cortar/Remover.
    // Subsistema INTERNO (definição na tabela do documento) e sistema EXTERNO (arquivo) têm ações
    // diferentes; converter um no outro é sempre uma ação explícita, nunca efeito de colar.
    const isInternalSubsystem = isSubcircuitWithPackage && catalogEntry?.internalSubsystem === true;
    const openSubcircuitMenuItems: ContextMenuItem[] = !isSubcircuitWithPackage
      ? []
      : isInternalSubsystem
        ? [
            { label: t("openInternalModel"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenSubcircuit", sourceId: sourceId! }) },
            { label: t("editSubsystemPanel"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenSubsystemPanel", sourceId: sourceId! }) },
            { label: currentLocale() === "pt-BR" ? "Abrir Faceplate da instância" : "Open instance faceplate", onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenInstanceFaceplate", componentId: component.id }) },
            { label: t("insertAnotherInstance"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestInsertSubsystemInstance", typeId: component.typeId }) },
            { label: t("duplicateSubsystem"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestDuplicateSubsystem", componentId: component.id }) },
            { label: t("renameSubsystem"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRenameSubsystem", typeId: component.typeId }) },
            { label: t("exportSubsystem"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestExportSubsystem", typeId: component.typeId }) },
          ]
        : [
            { label: t("openSubcircuit"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenSubcircuit", sourceId: sourceId! }) },
            { label: t("embedExternalSystem"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestEmbedExternalSystem", componentId: component.id }) },
            ...(catalogEntry?.projectLocal ? [{ label: t("addExternalToPalette"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestAddExternalToPalette", componentId: component.id }) }] : []),
          ];
    const mcuMenuItems: ContextMenuItem[] = !isGroup && !isSubcircuitWithPackage && isMcuHostComponent(component)
      ? [
          { kind: "separator" },
          { label: t("loadFirmware"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestChooseMcuFirmware", componentId: component.id }) },
          ...(component.typeId !== "mcu.checked" ? [{ label: t("debugFirmware"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestDebugMcuFirmware", componentId: component.id }) }] : []),
          ...(component.typeId === "mcu.checked" ? component.checkedSerialPorts ?? [] : serialPortsForTypeId(component.typeId)).map((port) => ({
            label: `${t("openSerialMonitor")} ${port.label}`,
            onClick: () => send({
              version: WEBVIEW_MESSAGE_VERSION,
              type: "requestOpenMcuSerialMonitor",
              componentId: component.id,
              usartIndex: port.usartIndex,
            }),
          } satisfies ContextMenuItem)),
        ]
      : [];
    const fpgaMenuItems: ContextMenuItem[] = !isGroup && component.typeId === "digital.generic_fpga"
      ? [
          { kind: "separator" },
          ...(component.fpga
            ? [
                { label: t("fpgaOpenSource"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenFpgaSource", componentId: component.id }) },
                { label: t("fpgaConfigure"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestConfigureFpga", componentId: component.id }) },
                { label: t("fpgaAnalyzeVhdl"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestReanalyzeFpga", componentId: component.id }) },
                { label: t("fpgaRun"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRunFpga", componentId: component.id }) },
                { label: t("fpgaStop"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestStopFpga", componentId: component.id }) },
                { label: t("fpgaRestart"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRestartFpga", componentId: component.id }) },
                { label: t("fpgaShowLogs"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestShowFpgaLogs", componentId: component.id }) },
              ] satisfies ContextMenuItem[]
            : [{ label: t("fpgaLoadCode"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestConfigureFpga", componentId: component.id }) }]),
          { label: t("fpgaConfigureGhdl"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestConfigureGhdl" }) },
        ]
      : [];
    const plcMenuItems: ContextMenuItem[] = !isGroup && component.typeId === "plc.instance"
      ? [
          { label: t("plcNewProject"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestCreatePlcProject", componentId: component.id }) },
          { label: t("plcOpenProgram"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenPlcProgram", componentId: component.id }) },
          { kind: "separator" },
        ]
      : [];
    // Um bloco só também pode virar subsistema (encapsular para reutilizar/instanciar). Nunca no
    // Painel/Ícone: lá a seleção são elementos gráficos, não componentes do modelo.
    const createSubcircuitMenuItems: ContextMenuItem[] = selectedComponents.length > 0 && currentElementScope() === "schematic"
      ? [
          { kind: "separator" },
          { label: t("createSubcircuit"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestCreateSubcircuitFromSelection", componentIds: state.selectedComponentIds }) },
        ]
      : [];
    // Bloco genérico de subcircuito por caminho -- mesmo comando da propriedade "Arquivo do
    // subcircuito"/botão "Procurar...", só mais acessível direto no clique direito. Cobre os 2
    // casos: `subcircuitRef` já presente (resolvido ou "ausente", ver `updateComponentElement`) E
    // o bloco AINDA não vinculado (typeId ainda `subcircuits.external`, recém-colocado, sem
    // `subcircuitRef` nenhum) -- sem isto, a única forma de vincular um bloco novo era abrir o
    // painel de propriedades e achar o botão "Procurar...".
    const subcircuitRefMenuItems: ContextMenuItem[] = !isGroup && (component.subcircuitRef || component.typeId === "subcircuits.external")
      ? [
          { kind: "separator" },
          { label: t("locateSubcircuitFile"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestChooseSubcircuitFile", componentId: component.id }) },
        ]
      : [];
    const deviceRefMenuItems: ContextMenuItem[] = !isGroup && (component.deviceRef || component.typeId === "devices.external")
      ? [
          { kind: "separator" },
          { label: t("locateDeviceFile"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestChooseDeviceFile", componentId: component.id }) },
        ]
      : [];
    // Túnel adicional pro pino selecionado -- ação explícita, distinta da criação do próprio pino
    // (pedido original). Só aparece pro typeId dedicado de pino do Modo Símbolo.
    const symbolPinMenuItems: ContextMenuItem[] =
      !isGroup && component.typeId === SYMBOL_PIN_TYPE_ID
        ? [{ kind: "separator" } satisfies ContextMenuItem, { label: t("createAdditionalTunnel"), onClick: () => createAdditionalTunnelCommand(component.id) }]
        : [];
    // Expor/remover exposição de um componente interno no Símbolo (absorve "Modo Placa") -- toggle
    // por-componente (pedido original: "por-componente, primário"). Só faz sentido pro circuito
    // interno REAL (Modo Subcircuito) -- um pino/forma do próprio Símbolo nunca é "exposto" (ele JÁ
    // é o Símbolo).
    const exposeComponentMenuItems: ContextMenuItem[] =
      !isGroup && Boolean(state.subcircuitEditingContext) && subcircuitEditorMode === "circuit"
        ? (() => {
            const isExposed = state.exposedComponents.some((entry) => entry.componentId === component.id);
            return [
              { kind: "separator" } satisfies ContextMenuItem,
              { label: isExposed ? t("unexposeComponent") : t("exposeComponent"), checked: isExposed, onClick: () => toggleExposedComponentCommand(component.id) },
            ];
          })()
        : [];
    // Exportar/remover exportação de propriedades -- toggle IRMÃO do de cima, mas INDEPENDENTE
    // (pedido real: "componente exposto e propriedade exportada devem ser conceitos independentes").
    // Mesmo escopo de `exposeComponentMenuItems` (só Modo Subcircuito, componente único).
    const exportPropertyMenuItems: ContextMenuItem[] =
      !isGroup && Boolean(state.subcircuitEditingContext) && subcircuitEditorMode === "circuit"
        ? (() => {
            const isExported = state.exportedPropertyComponentIds.includes(component.id);
            return [
              { label: isExported ? t("unexportProperties") : t("exportProperties"), checked: isExported, onClick: () => toggleExportedPropertyCommand(component.id) },
            ];
          })()
        : [];
    // Alinhar/distribuir (pedido original: "junto às ações de girar e rotacionar", pra qualquer
    // elemento selecionável -- pino/texto/figura/componente, todos o mesmo `WebviewComponentModel`,
    // MISTURANDO com rótulos externos selecionados também, ver `MovableRef`/"rótulos + componentes
    // juntos"). Alinhar precisa de 2+; distribuir precisa de 3+ (com só 2, primeiro+último já são os
    // únicos, não sobra "demais" pra espaçar) -- "só devem aparecer quando houver seleção múltipla
    // compatível" do pedido.
    const combinedSelectionCount = selectedComponents.length + selectedTextLabels.length;
    const alignDistributeMenuItems: ContextMenuItem[] = combinedSelectionCount > 1
      ? [
          { label: t("alignHorizontal"), onClick: () => alignSelectedItemsHorizontally() },
          { label: t("alignVertical"), onClick: () => alignSelectedItemsVertically() },
          ...(combinedSelectionCount >= 3
            ? [
                { label: t("distributeHorizontal"), onClick: () => distributeSelectedItemsHorizontally() },
                { label: t("distributeVertical"), onClick: () => distributeSelectedItemsVertically() },
              ] satisfies ContextMenuItem[]
            : []),
          ...ipdGeometryMenuItems(selectedComponents.length),
        ]
      : [];
    const menuItems: ContextMenuItem[] = [
      ...(!isGroup && component.typeId === "python.programmable" ? [
        { label: "Editar código Python", icon: "properties" as const, onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenPythonBlockEditor", componentId: component.id }) },
        { label: "Configurar pinos Python", icon: "properties" as const, onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestConfigurePythonBlockPorts", componentId: component.id }) },
        { kind: "separator" } satisfies ContextMenuItem,
      ] : []),
      ...plcMenuItems,
      ...(!isGroup && component.pins.length > 0 ? [
        { label: editingTerminalsComponentId === component.id ? t("finishTerminalEditing") : t("editTerminals"),
          onClick: () => { editingTerminalsComponentId = editingTerminalsComponentId === component.id ? undefined : component.id;
            editingTerminalsPinId = undefined; render(); } } satisfies ContextMenuItem,
        { kind: "separator" } satisfies ContextMenuItem,
      ] : []),
      ...exposedSubmenuItems,
      ...openSubcircuitMenuItems,
      ...(exposedSubmenuItems.length > 0 || openSubcircuitMenuItems.length > 0 ? [{ kind: "separator" } satisfies ContextMenuItem] : []),
      { label: t("copy"), icon: "copy", shortcut: "Ctrl+C", onClick: () => copySelectedItems() },
      { label: t("cut"), icon: "cut", shortcut: "Ctrl+X", onClick: () => cutSelectedItems() },
      { label: isGroup ? t("deleteSelectedItems") : t("remove"), icon: "remove", shortcut: "Del", onClick: () => deleteSelectedItems() },
      ...(!isGroup ? [
        { kind: "separator" } satisfies ContextMenuItem,
        { label: currentLocale() === "pt-BR" ? "Ajuda do componente" : "Component help", onClick: () => {
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenExternal", url: helpCenterUrl(component.typeId) });
        } } satisfies ContextMenuItem,
      ] : []),
      { kind: "separator" },
      { label: t("rotateCw"), icon: "rotateCw", shortcut: "Ctrl+R", onClick: () => rotateSelectedComponents(1) },
      { label: t("rotateCcw"), icon: "rotateCcw", shortcut: "Ctrl+Shift+R", onClick: () => rotateSelectedComponents(-1) },
      { label: t("rotate180"), icon: "rotate180", onClick: () => rotateSelectedComponents(2) },
      { label: t("flipHorizontal"), icon: "flipHorizontal", shortcut: "Ctrl+L", onClick: () => flipSelectedComponents("horizontal") },
      { label: t("flipVertical"), icon: "flipVertical", shortcut: "Ctrl+Shift+L", onClick: () => flipSelectedComponents("vertical") },
      ...(alignDistributeMenuItems.length > 0 ? [{ kind: "separator" } satisfies ContextMenuItem, ...alignDistributeMenuItems] : []),
      ...(selectedComponents.length > 1 ? [{ label: t("groupSelection"), onClick: () => groupSelectedComponents() } satisfies ContextMenuItem] : []),
      ...(selectedComponents.some((candidate) => groupIdOf(candidate)) ? [{ label: t("ungroupSelection"), onClick: () => ungroupSelectedComponents() } satisfies ContextMenuItem] : []),
      { kind: "separator" },
      { label: t("bringToFront"), icon: "bringToFront", shortcut: "Ctrl+Shift+]", onClick: () => reorderSelectedComponents("front") },
      { label: t("bringPackageShapeForward"), icon: "bringForward", shortcut: "Ctrl+]", onClick: () => reorderSelectedComponents("forward") },
      { label: t("sendPackageShapeBackward"), icon: "sendBackward", shortcut: "Ctrl+[", onClick: () => reorderSelectedComponents("backward") },
      { label: t("sendToBack"), icon: "sendToBack", shortcut: "Ctrl+Shift+[", onClick: () => reorderSelectedComponents("back") },
      ...mcuMenuItems,
      ...fpgaMenuItems,
      ...createSubcircuitMenuItems,
      ...subcircuitRefMenuItems,
      ...deviceRefMenuItems,
      ...symbolPinMenuItems,
      ...exposeComponentMenuItems,
      ...exportPropertyMenuItems,
      ...(visualRole ? [{ kind: "separator" } as ContextMenuItem, ...visualRoleMenuItems()] : []),
    ];
    showContextMenu(event, [...hmiScreenButtonMenuItems(component, isGroup), ...menuItems]);
  });

  let dragStartX = 0;
  let dragStartY = 0;
  let dragTargets: Array<{
    component: WebviewComponentModel;
    startX: number;
    startY: number;
    offsetX: number;
    offsetY: number;
    /** Elementos desenhados FORA do `<div>` do componente, como irmãos no DOM, que precisam andar
     * pelo MESMO delta: o overlay de Modo Placa (corpo + rótulos dos itens expostos, ver
     * `renderBoardOverlaysFor`) e as alças de redimensionar (`renderResizeHandles`). Capturados na
     * posição de TELA no início do arrasto -- fix real 2026-07-18 ("os elementos expostos não
     * movimentam junto, só quando solta o mouse"): sem isto, o `onMove` só
     * movia o `<div>` do PRÓPRIO componente; o overlay (elementos irmãos, fora dele no DOM) ficava
     * parado até o `pointerup` disparar `render()` completo. */
    siblingElements: Array<{ el: HTMLElement; startLeft: number; startTop: number }>;
  }> = [];
  let groupWireDragTarget: GroupWireDragTarget | undefined;
  let groupWireMoveTargets: GroupMoveWireTargets | undefined;
  let carriedTopology: CarriedTopology | undefined;

  el.addEventListener("pointerdown", (event) => {
    const component = liveComponent();
    if (!component) return;
    if (event.button !== 0) return;
    if (hmiPresentationMode) {
      event.stopPropagation();
      return;
    }
    // Bug real corrigido 2026-07-18 ("Abrir do LasecPlot -- nem parece um botão, nada acontece ao
    // clicar"): `.serial-toggle-hit-zone` (LasecPlot/Serial Terminal/Serial Port, ver
    // `updateComponentElement`) tem seu PRÓPRIO `click` listener direto no elemento, igual a
    // `.pin-terminal`/`.meter-expand-button` -- mas, ao contrário destes dois, nunca tinha sido
    // adicionado aqui. Sem o early-return, `el.setPointerCapture(event.pointerId)` (algumas linhas
    // abaixo) capturava QUALQUER pointerdown dentro da caixa do componente, inclusive em cima do
    // texto "Abrir" -- por spec de Pointer Events, isso redireciona o `mouseup`/`click`
    // subsequente pro elemento QUE CAPTUROU (`el`), nunca pro alvo visual original (o `<text>`), então
    // o listener de `.serial-toggle-hit-zone` NUNCA disparava -- o clique virava só "selecionar o
    // componente" (handler genérico de `el`), indistinguível de "o botão não faz nada".
    if (event.target instanceof Element && event.target.closest(".pin-terminal, .meter-expand-button, .serial-toggle-hit-zone, .pid-tuning-trigger")) return;
    event.stopPropagation();
    const dialHitZone = isEncoder && event.target instanceof Element
      ? event.target.closest(".encoder-hit-zone, .viewspec-interaction-dragAngular")
      : null;
    if (dialHitZone) {
      // O QDial é um widget filho com foco próprio: clicar nele não seleciona/move o componente pai.
      activateOnlyDial(component, dialHitZone);
      suppressNextDialComponentClick = true;
      el.querySelector(".selection-overlay")?.remove();
      persistState();
    }
    // `Ctrl+Shift` junto é o gesto de duplicar-arrastando (checado ANTES do shift-toggle abaixo,
    // senão nunca chegaria aqui -- shift sozinho sempre alterna seleção e retorna cedo).
    const isDuplicateDragGesture = event.ctrlKey && event.shiftKey;
    if (!dialHitZone && event.shiftKey && !isDuplicateDragGesture) {
      toggleComponentSelection(component.id);
      persistState();
      render();
      return;
    }
    if (!dialHitZone && !isComponentSelected(component.id)) selectOnlyComponent(component.id);
    // Bloqueio (`component.locked`, ver `batchProperties.ts`/model.ts): permanece SELECIONÁVEL
    // (seleção já sincronizada acima) -- só o ARRASTO em si é bloqueado, enforcement mínimo acordado
    // (não bloqueia edição de propriedades, nem o próprio campo `locked`, que precisa continuar
    // editável pra destravar).
    if (component.locked) return;
    dragStartX = event.clientX;
    dragStartY = event.clientY;
    dragTargets = (dialHitZone ? [] : getSelectedComponents()).map((selected) => {
      const offset = componentDivOffset(selected);
      const movingSiblings = [
        ...(boardOverlayElementsByOuterId.get(selected.id) ?? []),
        // `renderResizeHandles` só desenha na seleção de UM componente, e esse componente é
        // justamente este alvo -- nunca há alça de outro item nesta lista.
        ...(state.selectedComponentIds.length === 1 && state.selectedComponentIds[0] === selected.id
          ? resizeHandleElements
          : []),
      ];
      const siblingElements = movingSiblings.map((child) => ({
        el: child,
        startLeft: parseFloat(child.style.left) || 0,
        startTop: parseFloat(child.style.top) || 0,
      }));
      return { component: selected, startX: selected.x, startY: selected.y, offsetX: offset.x, offsetY: offset.y, siblingElements };
    });
    // "Selecionar um ramo de fio + um dispositivo e mover juntos": se um canto/segmento de fio
    // também estava selecionado (marquee, ou clique anterior no ramo), ele acompanha o(s)
    // componente(s) pelo MESMO delta -- ver `applyGroupWireDelta`. `groupWireMoveTargets` cobre o
    // caso GERAL: qualquer OUTRO fio inteiro co-selecionado (`state.selectedWireIds`, não só um
    // canto/segmento específico) também acompanha -- ver `computeGroupMoveWireTargets`. O fio de
    // `groupWireDragTarget` (se houver) é EXCLUÍDO daqui -- `selectOnlyWire`/`selectOnlyWireCorner`
    // sempre colocam esse mesmo fio em `selectedWireIds` como efeito colateral, e sem a exclusão os
    // dois mecanismos brigariam pelo mesmo `wire.points` neste `onMove` (bug real encontrado nesta
    // auditoria: o shift em bloco de `applyGroupMoveWireDelta`, por rodar DEPOIS, sobrescrevia
    // silenciosamente o ajuste preciso de canto/segmento de `applyGroupWireDelta`).
    groupWireDragTarget = currentGroupWireSelection();
    groupWireMoveTargets = computeGroupMoveWireTargets(groupWireDragTarget?.wireId);
    el.setPointerCapture(event.pointerId);
    // Bloqueia render() de telemetria DESDE O POINTERDOWN, não só depois do limiar de arrasto
    // (`startDragging` abaixo) -- com reconciliação (`componentElementsById`), `el` é REAPROVEITADO
    // entre renders via `appendChild` num `canvasContent` novo a cada `render()`; se um render() de
    // telemetria rodar NESSA janela (pointerdown ainda sem cruzar o limiar), o reparenting pode
    // soltar `setPointerCapture()` implicitamente (a spec de Pointer Events libera captura quando o
    // elemento "sai" do DOM, mesmo que seja um remove+insert atômico do mesmo appendChild) --
    // `pointerup`/`pointercancel` nunca mais disparam, e os listeners de `onMove`/`onUp` abaixo ficam
    // vazados em `el` para sempre, disparando movimento (com coordenadas de início desatualizadas) no
    // primeiro `pointermove` que passar por cima do elemento depois, mesmo sem o botão pressionado
    // (bug relatado 2026-06-30: "mouse sem clicar e movendo ele e o dispositivo esta movendo").
    isDraggingComponent = true;

    // Clique-pra-alternar (push/switch/fixed-volt) vs ARRASTAR é o MESMO gesto de pointerdown,
    // desambiguado por distância percorrida -- igual ao overlay de Modo Placa (ver
    // `renderBoardOverlaysFor`). Push pressiona IMEDIATAMENTE (feedback tátil de "segurar"), mas o
    // aperto é desfeito se virar arrasto; switch/fixed-volt só alternam no soltar, se NÃO arrastou.
    //
    // SimulIDE real (`switches/switch_base.cpp`, `push_base.cpp`) NÃO trata o componente inteiro como
    // área de clique-pra-alternar -- o "botão" é um `QGraphicsProxyWidget` PRÓPRIO, de 16x16px,
    // sobreposto a uma área pequena dentro da caixa maior do componente; clique fora dele cai pro
    // `Component` pai (mover), só clique bem em cima do retângulo/alavanca alterna o estado (bug
    // relatado 2026-06-30: "tem que ser bem encima do retângulo, fora é mover"). `.toggle-hit-zone`
    // (componentSymbols.ts) marca os mesmos elementos visuais (corpo do botão/alavanca) que o
    // SimulIDE cobre com o widget -- clique fora dessa zona NUNCA tenta alternar, vira arrasto puro
    // desde o primeiro pixel, igual a qualquer componente comum.
    // Joystick drag: arrastar o círculo interno manda x_pos/y_pos ao Core e mola de volta ao centro.
    // Encoder drag: arrasto angular no knob incrementa/decrementa a posição.
    // Touchpad drag: arrastar dentro da área sensível manda touch_x/touch_y/pressed ao Core.
    // SW button: clicar no `.sw-hit-zone` alterna sw_pressed (para joystick e encoder).
    if (isJoystick || isEncoder || isTouchpad) {
      const dragVector = viewSpecInteractionFor(component.typeId, "dragVector");
      const dragAngular = viewSpecInteractionFor(component.typeId, "dragAngular");
      const touchPoint = viewSpecInteractionFor(component.typeId, "touchPoint");
      const press = viewSpecInteractionFor(component.typeId, "press");
      const hitJoystick = isJoystick && event.target instanceof Element && Boolean(event.target.closest(".joystick-hit-zone, .viewspec-interaction-dragVector"));
      const hitEncoder = isEncoder && event.target instanceof Element && Boolean(event.target.closest(".encoder-hit-zone, .viewspec-interaction-dragAngular"));
      const hitTouchpad = isTouchpad && event.target instanceof Element && Boolean(event.target.closest(".touchpad-hit-zone, .viewspec-interaction-touchPoint"));
      const hitSw = event.target instanceof Element && Boolean(event.target.closest(".sw-hit-zone, .viewspec-interaction-press"));
      if (hitJoystick) {
        const joystickEl = el.querySelector<SVGElement>(".joystick-hit-zone");
        const startClientX = event.clientX;
        const startClientY = event.clientY;
        const dragLimit = dragVector?.limits
          ? catalogEntryFor(component.typeId)?.package?.viewSpec?.limits?.[dragVector.limits]
          : undefined;
        const xMapping = dragVector?.x;
        const yMapping = dragVector?.y;
        const xProp = xMapping?.prop ?? "x_pos";
        const yProp = yMapping?.prop ?? "y_pos";
        const xPropRange = xMapping?.propRange ?? [0, 1023] as [number, number];
        const yPropRange = yMapping?.propRange ?? [0, 1023] as [number, number];
        const xPixelRange = xMapping?.pixelRange ?? [-7, 7] as [number, number];
        const yPixelRange = yMapping?.pixelRange ?? [-7, 7] as [number, number];
        // Bowl r=17, thumbstick r=10 -> max translation = 7 unless a ViewSpec limit overrides it.
        const JOYSTICK_CLAMP =
          dragLimit?.radius ??
          Math.max(Math.abs(xPixelRange[0]), Math.abs(xPixelRange[1]), Math.abs(yPixelRange[0]), Math.abs(yPixelRange[1]), 1);
        const onJoystickMove = (moveEvent: PointerEvent) => {
          const zoom = state.viewport.zoom || 1;
          const rawDx = (moveEvent.clientX - startClientX) / zoom;
          const rawDy = (moveEvent.clientY - startClientY) / zoom;
          const dist = Math.hypot(rawDx, rawDy);
          const clampedDx = dist > JOYSTICK_CLAMP ? rawDx * JOYSTICK_CLAMP / dist : rawDx;
          const clampedDy = dist > JOYSTICK_CLAMP ? rawDy * JOYSTICK_CLAMP / dist : rawDy;
          if (joystickEl) joystickEl.setAttribute("transform", `translate(${clampedDx},${clampedDy})`);
          const x_pos = Math.round(mapLinear(clampedDx, xPixelRange, xPropRange));
          const y_pos = Math.round(mapLinear(clampedDy, yPixelRange, yPropRange));
          const comp = liveComponent();
          if (comp) {
            comp.properties[xProp] = x_pos;
            comp.properties[yProp] = y_pos;
            send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: xProp, value: x_pos });
            send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: yProp, value: y_pos });
          }
        };
        const onJoystickUp = () => {
          el.removeEventListener("pointermove", onJoystickMove);
          el.removeEventListener("pointerup", onJoystickUp);
          el.removeEventListener("pointercancel", onJoystickUp);
          isDraggingComponent = false;
          if (joystickEl) joystickEl.removeAttribute("transform");
          const comp = liveComponent();
          if (comp && dragVector?.springBack !== false) {
            const centerX = Math.round((xPropRange[0] + xPropRange[1]) / 2);
            const centerY = Math.round((yPropRange[0] + yPropRange[1]) / 2);
            comp.properties[xProp] = centerX;
            comp.properties[yProp] = centerY;
            send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: xProp, value: centerX });
            send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: yProp, value: centerY });
          }
          persistState();
          render();
        };
        isDraggingComponent = true;
        el.setPointerCapture(event.pointerId);
        el.addEventListener("pointermove", onJoystickMove);
        el.addEventListener("pointerup", onJoystickUp, { once: true });
        el.addEventListener("pointercancel", onJoystickUp, { once: true });
        return;
      }
      if (hitEncoder) {
        // Arrasto angular (igual ao QDial nativo do SimulIDE): atan2 do cursor em relação ao centro
        // do knob. Acumula fração de steps para resposta suave (igual ao `single-step` do QDial).
        const svgEl = el.querySelector<SVGElement>(".component__symbol");
        if (!svgEl) { isDraggingComponent = false; return; }
        const svgRect = svgEl.getBoundingClientRect();
        const viewBoxParts = svgEl.getAttribute("viewBox")?.split(" ") ?? [];
        const vbW = parseFloat(viewBoxParts[2] ?? "40");
        const vbH = parseFloat(viewBoxParts[3] ?? "64");
        const centerX = dragAngular?.cx ?? 20;
        const centerY = dragAngular?.cy ?? 20;
        const positionProp = dragAngular?.prop ?? "position";
        const hitElement = event.target instanceof Element
          ? event.target.closest(".encoder-hit-zone, .viewspec-interaction-dragAngular")
          : undefined;
        const hitRect = hitElement instanceof SVGGraphicsElement ? hitElement.getBoundingClientRect() : undefined;
        // Para o ângulo do mouse, usa o centro real da região clicável já deslocada no viewBox.
        // Para o transform do indicador, `centerX/centerY` continuam sendo coordenadas nativas do package.
        const kx = hitRect ? hitRect.left + hitRect.width / 2 : svgRect.left + (centerX / vbW) * svgRect.width;
        const ky = hitRect ? hitRect.top + hitRect.height / 2 : svgRect.top  + (centerY / vbH) * svgRect.height;
        const dx0 = event.clientX - kx;
        const dy0 = event.clientY - ky;
        if (Math.hypot(dx0, dy0) < 3) {
          // Zona morta: ponteiro no centro exato — consume mas não inicia arrasto angular
          isDraggingComponent = false;
          return;
        }
        const comp0 = liveComponent();
        const stepsRevFallback = dragAngular?.stepsPerRev ?? 20;
        const stepsRev = comp0 ? numericComponentProperty(comp0, dragAngular?.stepsPerRevProp ?? "steps_rev", stepsRevFallback) : stepsRevFallback;
        const angularLimit = dragAngular?.limits ? catalogEntryFor(component.typeId)?.package?.viewSpec?.limits?.[dragAngular.limits] : undefined;
        if (dragAngular?.continuous && angularLimit?.clamp !== false) {
          const range = comp0
            ? resolvedAngularDial(comp0, dragAngular)
            : {
                minimum: angularLimit?.min ?? 0,
                maximum: angularLimit?.max ?? 1000,
                step: angularLimit?.step ?? 0,
                positions: Math.max(1, Math.round(stepsRev)),
                minimumAngleDeg: angularLimit?.minAngleDeg ?? -150,
                maximumAngleDeg: angularLimit?.maxAngleDeg ?? 150,
                clamp: true,
              };
          // Mapeamento ABSOLUTO ângulo-do-mouse -> valor (igual ao QDial nativo real -- ver
          // `CustomDial`/`Dialed` no SimulIDE -- e à MESMA fórmula usada pro render em `dialKnobSvg`:
          // a posição do nub É o valor, nunca um delta acumulado). Bug relatado 2026-07-18 ("vai e
          // volta", não travava num valor): o modelo antigo somava `dAngle` (ângulo atual menos o do
          // frame anterior) a cada `pointermove`, e cada frame partia de `currentValue` relido de
          // `liveComponent()` -- se esse valor fosse resetado por um sync vindo do host no meio do
          // arrasto (`syncStatePatch`, ver guard novo em `isInteractiveGestureInProgress` acima), o
          // próximo delta somava em cima da base errada e o valor visivelmente recuava antes de
          // seguir em frente. Mapeamento absoluto não acumula nada -- cada frame recalcula o valor do
          // zero a partir de onde o mouse está AGORA, então um frame perdido ou um reset só faz o
          // valor "pular" pro lugar certo, nunca desalinha os frames seguintes.
          let dialValue = comp0 ? numericComponentProperty(comp0, positionProp, range.minimum) : range.minimum;
          let dialChanged = false;
          const onDialMove = (moveEvent: PointerEvent) => {
            const nextValue = continuousDialValueFromPointer(moveEvent.clientX, moveEvent.clientY, {
              centerX: kx,
              centerY: ky,
              minimum: range.minimum,
              maximum: range.maximum,
              minimumAngleDeg: range.minimumAngleDeg,
              maximumAngleDeg: range.maximumAngleDeg,
              positions: range.positions,
              step: range.step,
              clamp: range.clamp,
            });
            if (nextValue === undefined || Math.abs(nextValue - dialValue) < 1e-12) return;
            const comp = liveComponent();
            if (!comp) return;
            dialValue = nextValue;
            dialChanged = true;
            setDialValue(comp, dragAngular, el, nextValue, true);
          };
          const onDialUp = () => {
            el.removeEventListener("pointermove", onDialMove);
            el.removeEventListener("pointerup", onDialUp);
            el.removeEventListener("pointercancel", onDialUp);
            isDraggingComponent = false;
            const comp = liveComponent();
            if (comp && dialChanged) {
              comp.properties[positionProp] = dialValue;
              send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: positionProp, value: dialValue });
            }
            persistState();
            render();
          };
          isDraggingComponent = true;
          el.setPointerCapture(event.pointerId);
          el.addEventListener("pointermove", onDialMove);
          el.addEventListener("pointerup", onDialUp, { once: true });
          el.addEventListener("pointercancel", onDialUp, { once: true });
          return;
        }
        const radPerStep = (2 * Math.PI) / stepsRev;
        let prevAngle = Math.atan2(dy0, dx0);
        let accumDelta = 0;
        let encoderValue = comp0 ? numericComponentProperty(comp0, positionProp, 0) : 0;
        let encoderChanged = false;
        const onEncoderMove = (moveEvent: PointerEvent) => {
          const dx = moveEvent.clientX - kx;
          const dy = moveEvent.clientY - ky;
          if (Math.hypot(dx, dy) < 3) return;
          let dAngle = Math.atan2(dy, dx) - prevAngle;
          if (dAngle >  Math.PI) dAngle -= 2 * Math.PI;
          if (dAngle < -Math.PI) dAngle += 2 * Math.PI;
          prevAngle = Math.atan2(dy, dx);
          accumDelta += dAngle / radPerStep;
          const steps = Math.trunc(accumDelta);
          if (steps !== 0) {
            accumDelta -= steps;
            const comp = liveComponent();
            if (comp) {
              const newPos = encoderValue + steps;
              encoderValue = newPos;
              encoderChanged = true;
              if (dragAngular) {
                setDialValue(comp, dragAngular, el, newPos, true);
              } else {
                comp.properties[positionProp] = newPos;
                send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestPreviewProperty", componentId: comp.id, name: positionProp, value: newPos });
                const indicator = el.querySelector<SVGElement>(".encoder-indicator");
                if (indicator) {
                  const angle = ((((newPos % stepsRev) + stepsRev) % stepsRev) / stepsRev) * 360;
                  indicator.setAttribute("transform", `rotate(${angle}, ${centerX}, ${centerY})`);
                }
              }
            }
          }
        };
        const onEncoderUp = () => {
          el.removeEventListener("pointermove", onEncoderMove);
          el.removeEventListener("pointerup", onEncoderUp);
          el.removeEventListener("pointercancel", onEncoderUp);
          isDraggingComponent = false;
          const comp = liveComponent();
          if (comp && encoderChanged) {
            comp.properties[positionProp] = encoderValue;
            send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: positionProp, value: encoderValue });
          }
          persistState();
          render();
        };
        isDraggingComponent = true;
        el.setPointerCapture(event.pointerId);
        el.addEventListener("pointermove", onEncoderMove);
        el.addEventListener("pointerup", onEncoderUp, { once: true });
        el.addEventListener("pointercancel", onEncoderUp, { once: true });
        return;
      }
      if (hitTouchpad) {
        const svgEl = el.querySelector<SVGSVGElement>(".component__symbol");
        if (!svgEl) { isDraggingComponent = false; return; }
        const indicatorEl = el.querySelector<SVGElement>(".touch-indicator");
        const xPixelRange = touchPoint?.x.pixelRange ?? [4, 116] as [number, number];
        const yPixelRange = touchPoint?.y.pixelRange ?? [4, 140] as [number, number];
        const touchMinX = Math.min(xPixelRange[0], xPixelRange[1]);
        const touchMaxX = Math.max(xPixelRange[0], xPixelRange[1]);
        const touchMinY = Math.min(yPixelRange[0], yPixelRange[1]);
        const touchMaxY = Math.max(yPixelRange[0], yPixelRange[1]);
        const touchPropX = touchPoint?.x.prop ?? "touch_x";
        const touchPropY = touchPoint?.y.prop ?? "touch_y";
        const pressedProp = touchPoint?.pressedProp ?? "pressed";
        const pointFromEvent = (pointerEvent: PointerEvent): { x: number; y: number } => {
          const svgRect = svgEl.getBoundingClientRect();
          const viewBoxParts = svgEl.getAttribute("viewBox")?.split(/\s+/) ?? [];
          const vbX = parseFloat(viewBoxParts[0] ?? "0");
          const vbY = parseFloat(viewBoxParts[1] ?? "0");
          const vbW = parseFloat(viewBoxParts[2] ?? String(svgRect.width || Math.max(1, touchMaxX - touchMinX)));
          const vbH = parseFloat(viewBoxParts[3] ?? String(svgRect.height || Math.max(1, touchMaxY - touchMinY)));
          const localX = vbX + ((pointerEvent.clientX - svgRect.left) / Math.max(1, svgRect.width)) * vbW;
          const localY = vbY + ((pointerEvent.clientY - svgRect.top) / Math.max(1, svgRect.height)) * vbH;
          return {
            x: Math.max(touchMinX, Math.min(touchMaxX, localX)),
            y: Math.max(touchMinY, Math.min(touchMaxY, localY)),
          };
        };
        const applyTouch = (pointerEvent: PointerEvent, pressed: boolean) => {
          const point = pointFromEvent(pointerEvent);
          const comp = liveComponent();
          if (!comp) return;
          const widthPx = Math.max(1, Number(comp.properties.width) || 240);
          const heightPx = Math.max(1, Number(comp.properties.height) || 320);
          const xOutputRange = touchPropX === "touch_x" ? [0, widthPx] as [number, number] : (touchPoint?.x.propRange ?? [0, widthPx] as [number, number]);
          const yOutputRange = touchPropY === "touch_y" ? [0, heightPx] as [number, number] : (touchPoint?.y.propRange ?? [0, heightPx] as [number, number]);
          const touchX = Math.round(mapLinear(point.x, xPixelRange, xOutputRange));
          const touchY = Math.round(mapLinear(point.y, yPixelRange, yOutputRange));
          comp.properties[touchPropX] = touchX;
          comp.properties[touchPropY] = touchY;
          comp.properties[pressedProp] = pressed;
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: touchPropX, value: touchX });
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: touchPropY, value: touchY });
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: pressedProp, value: pressed });
          if (indicatorEl) {
            const dx = mapLinear(touchX, xOutputRange, [0, 112]);
            const dy = mapLinear(touchY, yOutputRange, [0, 136]);
            indicatorEl.setAttribute("transform", `translate(${dx.toFixed(2)},${dy.toFixed(2)})`);
            indicatorEl.style.display = pressed ? "" : "none";
          }
        };
        const onTouchpadMove = (moveEvent: PointerEvent) => {
          applyTouch(moveEvent, true);
          persistState();
        };
        const onTouchpadUp = (upEvent: PointerEvent) => {
          el.removeEventListener("pointermove", onTouchpadMove);
          el.removeEventListener("pointerup", onTouchpadUp);
          el.removeEventListener("pointercancel", onTouchpadUp);
          applyTouch(upEvent, false);
          isDraggingComponent = false;
          persistState();
          render();
        };
        isDraggingComponent = true;
        el.setPointerCapture(event.pointerId);
        applyTouch(event, true);
        persistState();
        el.addEventListener("pointermove", onTouchpadMove);
        el.addEventListener("pointerup", onTouchpadUp, { once: true });
        el.addEventListener("pointercancel", onTouchpadUp, { once: true });
        return;
      }
      if (hitSw) {
        const pressProp = press?.prop ?? "sw_pressed";
        const pressedValue = press?.pressedValue ?? true;
        const releasedValue = press?.releasedValue ?? false;
        const comp = liveComponent();
        if (comp) {
          comp.properties[pressProp] = pressedValue;
          send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: pressProp, value: pressedValue });
        }
        const onSwUp = () => {
          el.removeEventListener("pointerup", onSwUp);
          el.removeEventListener("pointercancel", onSwUp);
          isDraggingComponent = false;
          const comp = liveComponent();
          if (comp) {
            comp.properties[pressProp] = releasedValue;
            send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: comp.id, name: pressProp, value: releasedValue });
          }
          persistState();
          render();
        };
        persistState();
        el.addEventListener("pointerup", onSwUp, { once: true });
        el.addEventListener("pointercancel", onSwUp, { once: true });
        return;
      }
    }

    const clickedToggleZone = event.target instanceof Element && Boolean(event.target.closest(".toggle-hit-zone"));
    const canToggle = (isPushButton || isToggleClickable || isFixedVolt || isRunToggle) && clickedToggleZone;

    const DRAG_THRESHOLD_PX = 4;
    let dragStarted = false;
    if (isPushButton && canToggle) setPushClosed(component, true);

    const startDragging = (): void => {
      dragStarted = true;
      el.classList.add("dragging");
      if (isPushButton && canToggle) setPushClosed(component, false); // movimento detectado -- isto era arrasto, não aperto
      if (isDuplicateDragGesture) {
        // NUNCA chama render() aqui -- reparentear `el` (o elemento sendo arrastado, com
        // `setPointerCapture` já ativo) no meio do gesto libera a captura implicitamente (mesmo
        // bug documentado acima sobre `componentElementsById`/telemetria), quebrando o resto do
        // arrasto. Insere os componentes/fios duplicados diretamente no DOM/estado, sem tocar `el`.
        const duplicateSources = dragTargets.map((target) => target.component);
        const { components: duplicatedRaw, wires: duplicatedWires } = duplicateComponentsForDrag(duplicateSources);
        const { components: duplicated, newTunnels } = subcircuitEditorMode === "hmi"
          ? { components: duplicatedRaw, newTunnels: [] as WebviewComponentModel[] }
          : remintPinIdsAndBuildTunnels(duplicatedRaw);
        if (duplicated.length > 0 && canvasContentElement) {
          if (subcircuitEditorMode === "hmi" && hmiSceneCache) {
            duplicateSources.forEach((source, index) => {
              const sourceId = hmiSceneCache!.sourceByElementId.get(source.id);
              if (sourceId && duplicated[index]) hmiSceneCache!.sourceByElementId.set(duplicated[index]!.id, sourceId);
            });
          }
          setActiveSceneComponents([...activeSceneComponents(), ...duplicated]);
          state = subcircuitEditorMode === "hmi"
            ? { ...state, selectedComponentIds: duplicated.map((dup) => dup.id), selectedWireIds: [] }
            : { ...state, components: [...state.components, ...newTunnels], topology: { ...state.topology, conductors: [...state.topology.conductors, ...duplicatedWires] } };
          for (const dup of duplicated) {
            const dupEl = createComponentElement(dup);
            componentElementsById.set(dup.id, dupEl);
            canvasContentElement.appendChild(dupEl);
          }
          dragTargets = duplicated.map((dup) => {
            const offset = componentDivOffset(dup);
            // Duplicata recém-criada nunca tem overlay de Modo Placa AINDA (precisaria de um
            // `requestBoardOverlayData` novo, que só chega depois -- ver `ensureBoardOverlayData`)
            // nem alça de redimensionar (as alças ainda apontam para o ORIGINAL até o próximo
            // `render()`, e arrastá-las junto com a cópia as deixaria na posição errada).
            return { component: dup, startX: dup.x, startY: dup.y, offsetX: offset.x, offsetY: offset.y, siblingElements: [] };
          });
          if (subcircuitEditorMode !== "hmi") send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestInsertItems", scope: currentElementScope(), components: duplicated, wires: duplicatedWires });
          if (newTunnels.length > 0) send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestInsertItems", scope: "schematic", components: newTunnels, wires: [] });
        }
      }
    };

    const onMove = (moveEvent: PointerEvent) => {
      if (!dragStarted && Math.hypot(moveEvent.clientX - dragStartX, moveEvent.clientY - dragStartY) > DRAG_THRESHOLD_PX) {
        startDragging();
      }
      if (!dragStarted) return;
      const zoom = state.viewport.zoom || 1;
      // No circuito o deslocamento anda em passos de grade (como no SimulIDE): pinos que estavam
      // alinhados continuam alinhados e os fios não ganham degraus de poucos pixels. Alt solta o
      // passo; fora do circuito (Símbolo/Ícone/IHM) o movimento continua livre.
      const snapMove = subcircuitEditorMode === "circuit" && !moveEvent.altKey;
      const rawDx = (moveEvent.clientX - dragStartX) / zoom;
      const rawDy = (moveEvent.clientY - dragStartY) / zoom;
      const dx = snapMove ? snapCoordinate(rawDx, WIRE_GRID_SIZE) : rawDx;
      const dy = snapMove ? snapCoordinate(rawDy, WIRE_GRID_SIZE) : rawDy;
      if (!carriedTopology && subcircuitEditorMode === "circuit") {
        carriedTopology = computeCarriedTopology(
          new Set(dragTargets.map((target) => target.component.id)),
          new Set(state.selectedWireIds),
          new Set(groupWireMoveTargets?.nodes.map((entry) => entry.nodeId) ?? [])
        );
      }
      // Antes do laço: os fios dos componentes são redesenhados lá, já com os cantos transladados.
      if (carriedTopology) applyCarriedTopologyDelta(carriedTopology, dx, dy);
      for (const target of dragTargets) {
        target.component.x = target.startX + dx;
        target.component.y = target.startY + dy;
        // Lookup O(1) via `componentElementsById` (UI-2/UI-3) -- percorrido por alvo arrastado a
        // cada `pointermove`, potencialmente muitas vezes por segundo com vários componentes selecionados.
        const targetEl = componentElementsById.get(target.component.id);
        if (targetEl) {
          targetEl.style.left = `${target.component.x + target.offsetX}px`;
          targetEl.style.top = `${target.component.y + target.offsetY}px`;
        }
        // Overlay de Modo Placa e alças de redimensionar acompanham pelo MESMO delta -- fix real
        // 2026-07-18, ver comentário na declaração de `dragTargets`.
        for (const child of target.siblingElements) {
          child.el.style.left = `${child.startLeft + dx}px`;
          child.el.style.top = `${child.startTop + dy}px`;
        }
        updateWiresTouchingComponent(target.component.id);
        positionMathEmbedFor(target.component);
      }
      if (groupWireDragTarget) applyGroupWireDelta(groupWireDragTarget, dx, dy);
      if (groupWireMoveTargets) applyGroupMoveWireDelta(groupWireMoveTargets, dx, dy);
    };

    const onUp = () => {
      el.removeEventListener("pointermove", onMove);
      el.removeEventListener("pointerup", onUp);
      el.removeEventListener("pointercancel", onUp);
      el.classList.remove("dragging");
      isDraggingComponent = false;
      // Depois de um `Ctrl+Shift`-drag, a seleção passa a ser a CÓPIA recém-solta (não os
      // originais, que ficaram parados) -- mesmo resultado esperado de "duplicar e mover".
      if (dragStarted && isDuplicateDragGesture && dragTargets.length > 0) {
        state.selectedComponentIds = dragTargets.map((target) => target.component.id);
      }
      const draggedComponentIds = dragStarted ? dragTargets.map((target) => target.component.id) : [];
      if (dragStarted && subcircuitEditorMode === "circuit") {
        bakeWiresTouching([...draggedComponentIds, ...(carriedTopology?.nodes.map((entry) => entry.node.id) ?? [])]);
      }
      dragTargets = [];
      groupWireDragTarget = undefined;
      groupWireMoveTargets = undefined;
      carriedTopology = undefined;
      if (!dragStarted && !isDuplicateDragGesture) noteScreenButtonTap(component);
      if (!dragStarted && canToggle) {
        if (isPushButton) setPushClosed(component, false);
        else if (isToggleClickable) setSwitchClosed(component, component.properties.closed !== true);
        else if (isFixedVolt) setFixedVoltOut(component, component.properties.out !== true);
        else if (isRunToggle) setSourceRunning(component, component.properties.running !== true);
      }
      persistState();
      render();
      // Roda DEPOIS de persistir/renderizar o movimento em si -- é um bônus best-effort (conectar
      // automaticamente se algum pino ficou em cima de um fio), nunca pode arriscar deixar o
      // movimento em si sem persistir se algo aqui der errado.
      if (draggedComponentIds.length > 0) {
        try {
          maybeAutoJunctionForDraggedComponents(draggedComponentIds);
        } catch (err) {
          console.error("maybeAutoJunctionForDraggedComponents falhou (movimento já persistido, sem impacto)", err);
        }
      }
    };

    el.addEventListener("pointermove", onMove);
    el.addEventListener("pointerup", onUp, { once: true });
    el.addEventListener("pointercancel", onUp, { once: true });
  });

  updateComponentElement(el, component);
  return el;
}

/** Mirror the device and terminals while keeping every SVG reading legible.
 * A wrapper preserves any rotation/transform already defined on the text itself. */
function keepSvgReadoutsUpright(root: SVGElement, flipH: boolean, flipV: boolean): void {
  if (!flipH && !flipV) return;
  root.querySelectorAll<SVGElement>("text, foreignObject").forEach((readout) => {
    if (readout.tagName.toLowerCase() === "text" && readout.closest("foreignObject")) return;
    const parent = readout.parentNode;
    if (!parent) return;
    const wrapper = document.createElementNS(SVG_NS, "g");
    wrapper.classList.add("component__readable-overlay");
    wrapper.style.transformBox = "fill-box";
    wrapper.style.transformOrigin = "center";
    wrapper.style.transform = `scale(${flipH ? -1 : 1}, ${flipV ? -1 : 1})`;
    parent.insertBefore(wrapper, readout);
    wrapper.appendChild(readout);
  });
}

/** Atualização VISUAL pura do `.component` já existente -- roda em TODO `render()` (ver
 * `componentElementsById`), nunca toca os listeners de `createComponentElement`. Reconstrói o
 * `<svg>` inteiro (símbolo/pinos/seleção) porque rotação/flip/propriedades podem ter mudado desde a
 * última chamada; os listeners dos PINOS (clique pra iniciar/terminar fio) são recriados aqui junto
 * do resto do SVG -- sempre frescos, sem risco de capturar `component` desatualizado (diferente dos
 * listeners de `el`, que sobrevivem a vários renders). */
/** Última montagem do `<svg>` de cada `.component` -- ver `onlyIfChanged` em `updateComponentElement`. */
const componentRenderMemo = new WeakMap<HTMLElement, { component: WebviewComponentModel; key: string }>();

/** Um patch direto no DOM do símbolo (imagem de runtime, texto "…" de um botão) deixa a última montagem
 * diferente do que está na tela: a próxima atualização da telemetria precisa remontar. */
function forgetComponentRender(el: HTMLElement): void {
  componentRenderMemo.delete(el);
}

/** `onlyIfChanged`: caminho da telemetria (20 Hz). Se o símbolo sairia idêntico ao que já está na
 * tela -- mesmo objeto de componente, mesma marcação, mesma caixa, seleção e pinos --, não recria o
 * `<svg>` (recriar invalida estilo, layout e pintura do símbolo inteiro e desfaz foco/edição em
 * campos dentro dele). `render()` e as interações continuam remontando sempre. Ver docs/70. */
function updateComponentElement(el: HTMLElement, component: WebviewComponentModel, onlyIfChanged = false): void {
  // Componentes da cena (circuito interno/Símbolo/Ícone) sempre renderizam no esquemático normal --
  // a variante "board" (`catalogEntry.boardPackage`) só se aplica ao overlay de uma INSTÂNCIA
  // colocada no circuito principal (`renderBoardOverlaysFor`, cálculo próprio e independente).
  const boardVariant: "board" | undefined = undefined;
  let symbolProperties = runtimeSymbolProperties(component);
  if (boardVariant === "board" && (component.boardWidth !== undefined || component.boardHeight !== undefined)) {
    const naturalBoardBox = componentBox(component.typeId, symbolProperties, boardVariant);
    symbolProperties = {
      ...symbolProperties,
      ...(component.boardWidth !== undefined && naturalBoardBox.width > 0 ? { __simulideSceneScaleX: component.boardWidth / naturalBoardBox.width } : {}),
      ...(component.boardHeight !== undefined && naturalBoardBox.height > 0 ? { __simulideSceneScaleY: component.boardHeight / naturalBoardBox.height } : {}),
    };
  }
  const box = componentBox(component.typeId, symbolProperties, boardVariant);
  // Bloco genérico de subcircuito por caminho cujo `.lssubcircuit` não foi encontrado (arquivo
  // movido/apagado, ver `chooseSubcircuitFileCommand`/carregamento de projeto) -- `subcircuitRef`
  // presente mas o typeId atual não tem entrada no catálogo desta sessão.
  const {
    catalogEntry, isPushButton, isSwitchToggle, isFixedVolt, isRail, isTunnel, isMeter, isVoltmeter, hasPackageVisual, isMissingSubcircuitRef, isMissingDeviceRef,
  } = componentVisualFlags(component);
  // `symbol.pin` (Modo Símbolo) é deliberadamente ausente do catálogo geral (nenhum typeId de pino na
  // paleta, pedido original) -- sem esta exceção, TODO pino do Símbolo caía em `isUnknownComponent`
  // e desenhava o placeholder "?" tracejado vermelho de componente desconhecido (bug real: o pino
  // nunca mostrava seu lead+círculo simples, só o marcador de erro).
  const isUnknownComponent = !catalogEntry && !component.subcircuitRef && !component.deviceRef && component.typeId !== SYMBOL_PIN_TYPE_ID && component.typeId !== "mcu.checked";
  const meterClass = isMeter ? `component--meter component--${component.typeId.replace(/[._]/g, "-")}` : "";

  // CSS aplica da direita pra esquerda: scale (flip) primeiro, rotate depois -- mesma ordem usada
  // em flipPoint/rotatePoint pra calcular posição de pino, ver componentPinLocalPosition.
  const localOrigin = componentLocalOrigin(component.typeId, symbolProperties);
  // Caixa REAL (canvas-local, já rotacionada/espelhada) -- usada pro hit-box do `<div>` (o que o
  // navegador de fato considera clicável) e pro `viewBox`, ver `rotatedComponentLocalBox`. `bodyGroup`
  // continua desenhando na caixa CANÔNICA de sempre (rotation=0) -- só a JANELA em volta dele (`div`+
  // `viewBox`) passa a acompanhar a rotação, então nenhuma posição de pino/fio muda.
  const rotatedBox = rotatedComponentLocalBox(box, component.rotation, Boolean(component.flipH), Boolean(component.flipV), localOrigin);

  const isHmiOperator = isGraphicalActionTypeId(component.typeId);
  const operatorClass = isHmiOperator
    ? `component--hmi-operator ${simulationStatus === "running" ? "component--hmi-operator-run" : "component--hmi-operator-edit"} ${graphicalActionTarget(component) ? "" : "component--hmi-operator-unconfigured"}`
    : "";
  el.className = `component ${isComponentSelected(component.id) ? "selected" : ""} ${hasPackageVisual ? "component--package" : ""} ${isVoltmeter ? "component--voltmeter" : ""} ${isPushButton ? "component--push" : ""} ${isSwitchToggle ? "component--switch" : ""} ${isFixedVolt ? "component--fixed-volt" : ""} ${isRail ? "component--rail" : ""} ${isTunnel ? "component--tunnel" : ""} ${meterClass} ${operatorClass} ${isMissingSubcircuitRef || isMissingDeviceRef ? "component--subcircuit-missing" : ""} ${isUnknownComponent ? "component--unknown" : ""}`;
  // Slider de parâmetro matemático: interativo na operação, como os operadores HMI (pointer-events).
  if (component.typeId === MATH_PARAMETER_TYPE_ID || INTERACTIVE_LAB_WIDGET_TYPE_IDS.includes(component.typeId)) el.classList.add("component--math-interactive");
  el.style.left = `${component.x + rotatedBox.x}px`;
  el.style.top = `${component.y + rotatedBox.y}px`;
  el.style.width = `${rotatedBox.width}px`;
  el.style.height = `${rotatedBox.height}px`;
  // Opacidade por INSTÂNCIA -- propriedade genérica (`properties.opacity`), não um campo novo do
  // modelo nem algo exclusivo de um typeId: hoje quem declara é a biblioteca de supervisório
  // (`graphics.*`), mas qualquer device pode. Ausente/inválida/1 == opaco, exatamente como antes.
  const instanceOpacity = symbolProperties.opacity;
  el.style.opacity = typeof instanceOpacity === "number" && Number.isFinite(instanceOpacity) && instanceOpacity >= 0 && instanceOpacity < 1
    ? String(instanceOpacity)
    : "";
  el.title = isMissingSubcircuitRef || isMissingDeviceRef
    ? `${component.label} -- ${isMissingDeviceRef ? t("locateDeviceFile") : t("locateSubcircuitFile")}\n${component.deviceRef?.path ?? component.subcircuitRef?.path ?? ""}`
    : isUnknownComponent
      ? `${component.label} -- ${t("unknownComponent")}\n${component.typeId}`
      : `${component.label} (${component.typeId})${isHmiOperator && !graphicalActionTarget(component) ? " — configure Alvo e Propriedade na seção Ação" : ""}`;

  const viewBox = `${rotatedBox.x} ${rotatedBox.y} ${rotatedBox.width} ${rotatedBox.height}`;
  const bodyTransform = svgBodyTransform(box, component.rotation, Boolean(component.flipH), Boolean(component.flipV), localOrigin);
  // `symbol.pin` em Modo Símbolo: o corpo consolidado (`renderSymbolCanvasBackground`,
  // `compileLiveSymbolPins`) já desenha lead+rótulo pelo MESMO pipeline de um dispositivo colocado --
  // o conteúdo visível individual do componente fica VAZIO (só hit-box/seleção/arrasto continuam
  // funcionando, mesmo princípio de `isLivePackageAuthoringVisual` do antigo `other.package`, `.spec`
  // seção 21.5). Fora do Modo Símbolo (ex: `other.package_pin` legado, se algum dia reaparecer fora
  // de uma sessão), continua desenhando seu lead simples de sempre.
  const isLiveSymbolPin = component.typeId === SYMBOL_PIN_TYPE_ID && subcircuitEditorMode === "symbol";
  const bodyMarkup = isLiveSymbolPin
    ? ""
    : isMissingSubcircuitRef || isUnknownComponent
      ? missingSubcircuitPlaceholderSvg(box)
      : packageSymbolSvg(component.typeId, symbolProperties, component.id, boardVariant) ?? (catalogEntry?.symbolSvg !== undefined ? compactImageUrlsInMarkup(catalogEntry.symbolSvg) : undefined) ?? componentSymbolSvg(component.typeId, symbolProperties);
  const isSelected = isComponentSelected(component.id);
  const pending = state.pendingConnection;
  const activePinId = pending && pending.kind !== "wire" && pending.componentId === component.id ? pending.pinId : undefined;
  const isEditingTerminals = editingTerminalsComponentId === component.id;
  // Pino elétrico real sem lead físico no encapsulamento (ex: GPIO20/24/28-31/UART0_RX/TX do chip
  // ESP32 nu) -- nunca desenha terminal genérico por cima do desenho real dos outros, ver
  // `componentSymbols.ts::hasRealPinPosition`. Continua existindo em `component.pins[]` (contrato
  // posicional com o Core), só não fica clicável/visível -- fiel ao hardware real, que também não
  // tem ponto de solda aí.
  const pinPlacements = component.pins.map((pin, index) =>
    hasRealPinPosition(component.typeId, pin.id, component.properties) ? componentPinLocalPosition(component, index) : undefined);
  const renderKey = [
    viewBox, bodyTransform, isFixedVolt ? 1 : 0, isSelected ? 1 : 0, activePinId ?? "",
    isEditingTerminals ? `T${editingTerminalsPinId ?? ""}` : "", activeDialComponentId === component.id ? 1 : 0, component.label,
    component.pins.map((pin, index) => `${pin.id}@${pinPlacements[index] ? `${pinPlacements[index]!.x},${pinPlacements[index]!.y}` : "-"}`).join(";"),
    bodyMarkup,
  ].join("\u0001");
  const memo = componentRenderMemo.get(el);
  if (onlyIfChanged && memo && memo.component === component && memo.key === renderKey && el.querySelector(":scope > svg.component__symbol")) return;
  componentRenderMemo.set(el, { component, key: renderKey });

  const svg = document.createElementNS(SVG_NS, "svg");
  svg.classList.add("component__symbol");
  svg.setAttribute("viewBox", viewBox);
  const bodyGroup = document.createElementNS(SVG_NS, "g");
  bodyGroup.classList.add("component__symbol-body");
  bodyGroup.setAttribute("transform", bodyTransform);
  // Estado aberto/fechado de push/switch/switch_dip agora vem de `stateFill`/`stateVisible` no
  // `package.simulidePaint` (primitivas diferentes por valor de `properties.closed`, reconstruídas a
  // cada `packageSymbolSvg` abaixo) -- não precisa mais de uma classe CSS `--push-pressed`/
  // `--switch-closed` alternada aqui pra trocar a aparência.
  if (isFixedVolt) {
    svg.classList.add("component__symbol--fixed-volt");
  }
  bodyGroup.innerHTML = bodyMarkup;
  keepSvgReadoutsUpright(bodyGroup, Boolean(component.flipH), Boolean(component.flipV));
  const dialInteraction = viewSpecInteractionFor(component.typeId, "dragAngular");
  const dialFocusTarget = bodyGroup.querySelector<SVGElement>(".viewspec-interaction-dragAngular");
  if (dialInteraction && dialFocusTarget) {
    const range = resolvedAngularDial(component, dialInteraction);
    const value = numericComponentProperty(component, dialInteraction.prop, range.minimum);
    dialFocusTarget.setAttribute("tabindex", "0");
    dialFocusTarget.setAttribute("role", "slider");
    dialFocusTarget.setAttribute("aria-label", `${component.label}: ${dialInteraction.prop}`);
    dialFocusTarget.setAttribute("aria-valuemin", String(Math.min(range.minimum, range.maximum)));
    dialFocusTarget.setAttribute("aria-valuemax", String(Math.max(range.minimum, range.maximum)));
    dialFocusTarget.setAttribute("aria-valuenow", String(value));
    dialFocusTarget.classList.toggle("dial-control-focused", activeDialComponentId === component.id);
    if (activeDialComponentId === component.id) {
      queueMicrotask(() => {
        if (dialFocusTarget.isConnected && document.activeElement !== dialFocusTarget) {
          dialFocusTarget.focus({ preventScroll: true });
        }
      });
    }
  }
  if (component.typeId === "peripherals.lasecplot") {
    bodyGroup.querySelectorAll<SVGTextElement>(".serial-toggle-hit-zone").forEach((text) => {
      text.style.cursor = "pointer";
      text.style.pointerEvents = "all";
      text.addEventListener("click", (event: MouseEvent) => {
        event.stopPropagation();
        // Mesmo feedback imediato do botão do painel de Propriedades (achado 2026-07-18) -- o
        // próximo `render()` (disparado pela resposta `lasecPlotStatus`) reconstrói este texto do
        // zero a partir de `__serial_button_label`, substituindo este "…" transitório.
        text.textContent = "…";
        forgetComponentRender(el);
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestToggleLasecPlot", componentId: component.id });
      });
    });
  }
  if (component.typeId === "peripherals.serialterm") {
    bodyGroup.querySelectorAll<SVGTextElement>(".serial-toggle-hit-zone").forEach((text) => {
      text.style.cursor = "pointer"; text.style.pointerEvents = "all";
      text.addEventListener("click", (event: MouseEvent) => {
        event.stopPropagation(); send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestToggleSerialTerminal", componentId: component.id });
      });
    });
  }
  if (component.typeId === "peripherals.serialport" || component.typeId === "protocol.hart.modem") {
    bodyGroup.querySelectorAll<SVGTextElement>(".serial-toggle-hit-zone").forEach((text) => {
      text.style.cursor = "pointer"; text.style.pointerEvents = "all";
      text.addEventListener("click", (event: MouseEvent) => {
        event.stopPropagation(); send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestToggleSerialPort", componentId: component.id });
      });
    });
  }
  bodyGroup.querySelectorAll<HTMLInputElement>(".meter-channel-input").forEach((input) => {
    const stopComponentGesture = (event: Event) => event.stopPropagation();
    input.addEventListener("pointerdown", stopComponentGesture);
    input.addEventListener("click", stopComponentGesture);
    input.addEventListener("dblclick", stopComponentGesture);
    input.addEventListener("keydown", (event) => {
      event.stopPropagation();
      if (event.key === "Enter") input.blur();
      if (event.key === "Escape") {
        const count = instrumentHistoryKind(component.typeId) === "channelHistory" ? 4 : 8;
        input.value = instrumentTunnelNames(component, count)[Number(input.dataset.instrumentChannel ?? 0)] ?? "";
        input.blur();
      }
    });
    input.addEventListener("change", () => {
      const channel = Number(input.dataset.instrumentChannel);
      const count = instrumentHistoryKind(component.typeId) === "channelHistory" ? 4 : 8;
      if (Number.isInteger(channel) && channel >= 0 && channel < count) updateInstrumentTunnel(component, channel, count, input.value);
    });
  });
  if (component.typeId === "mcu.checked") component.pins.forEach((pin, index) => {
    const point = pinLocalPosition(pin.id, index, component.pins.length, component.typeId, component.properties);
    const left = index % 2 === 0, label = document.createElementNS(SVG_NS, "text");
    label.setAttribute("x", String(point.x + (left ? 10 : -10)));label.setAttribute("y", String(point.y));
    label.setAttribute("text-anchor", left ? "start" : "end");label.setAttribute("dominant-baseline", "middle");
    label.setAttribute("font-size", "11");label.setAttribute("fill", "currentColor");label.setAttribute("pointer-events", "none");
    label.setAttribute("class", "checked-mcu-pin-label checked-avr-pin-label");label.textContent = pin.id;bodyGroup.appendChild(label);
  });
  svg.appendChild(bodyGroup);

  if (isSelected) {
    // Coordenadas ABSOLUTAS de `rotatedBox` (não `0%/100%`) -- percentual de POSIÇÃO em SVG (`x`/`y`)
    // não compensa um `viewBox` com `minX`/`minY` deslocado: `x="0%"` sempre resolve pra coordenada
    // absoluta 0, não pro canto visível do viewport (só `width`/`height` percentual escalam certo
    // contra o tamanho do viewport -- posição não). Como o `viewBox` agora começa em
    // `rotatedBox.x/y` (não-zero pra qualquer rotação/flip real), um retângulo em `0%,0%` ficava
    // fora da janela visível -- exatamente o destaque cinza desalinhado relatado (2ª rodada). Usar os
    // MESMOS `rotatedBox.x/y/width/height` do `viewBox` cobre a janela inteira de verdade.
    const overlay = document.createElementNS(SVG_NS, "rect");
    overlay.setAttribute("x", String(rotatedBox.x));
    overlay.setAttribute("y", String(rotatedBox.y));
    overlay.setAttribute("width", String(rotatedBox.width));
    overlay.setAttribute("height", String(rotatedBox.height));
    overlay.setAttribute("class", "selection-overlay");
    svg.appendChild(overlay);
  }

  component.pins.forEach((pin, index) => {
    const local = pinPlacements[index];
    if (!local) return;
    const isActive = activePinId === pin.id;
    const circle = document.createElementNS(SVG_NS, "circle");
    circle.setAttribute("cx", String(local.x));
    circle.setAttribute("cy", String(local.y));
    circle.setAttribute("r", String(PIN_RADIUS));
    const isEditingTerminal = isEditingTerminals;
    circle.setAttribute("class", `pin-terminal ${isActive ? "pin-terminal--active" : ""} ${isEditingTerminal ? "pin-terminal--editing" : ""} ${isEditingTerminal && editingTerminalsPinId === pin.id ? "pin-terminal--selected" : ""}`);
    circle.dataset.componentId = component.id;
    circle.dataset.pinId = pin.id;
    const titleEl = document.createElementNS(SVG_NS, "title");
    titleEl.textContent = pin.id;
    circle.appendChild(titleEl);

    circle.addEventListener("click", (event) => {
      event.stopPropagation();
      if (editingTerminalsComponentId === component.id) return;
      // `handleWireGestureClick` já cobre a guarda de `placingTypeId` -- clique é descartado,
      // `stopPropagation` já rodou.
      const point = pinScenePosition(component, pin.id)!;
      handleWireGestureClick({ kind: "pin", componentId: component.id, pinId: pin.id, point });
    });
    circle.addEventListener("pointerdown", (event) => {
      if (editingTerminalsComponentId !== component.id) {
        startPinConnectionDrag(event, component, pin.id);
        return;
      }
      editingTerminalsPinId = pin.id;
      event.stopPropagation();
      svg.querySelectorAll(".pin-terminal--selected").forEach((element) => element.classList.remove("pin-terminal--selected"));
      circle.classList.add("pin-terminal--selected");
      if (event.button !== 0) return;
      event.preventDefault();
      circle.setPointerCapture(event.pointerId);
      const move = (pointer: PointerEvent): void => {
        const canvas = document.querySelector<HTMLElement>(".canvas");
        if (!canvas) return;
        const scene = eventToCanvasPoint(pointer, canvas);
        const size = componentBox(component.typeId, component.properties);
        const local = sceneToLocal(scene, { size, position: { x: component.x, y: component.y },
          rotation: component.rotation, flipH: Boolean(component.flipH), flipV: Boolean(component.flipV),
          origin: componentLocalOrigin(component.typeId, component.properties) });
        const x = Math.round(Math.max(0, Math.min(size.width, local.x)) * 10) / 10;
        const y = Math.round(Math.max(0, Math.min(size.height, local.y)) * 10) / 10;
        const preview = transformLocalPoint({ x, y }, { size, rotation: component.rotation,
          flipH: Boolean(component.flipH), flipV: Boolean(component.flipV),
          origin: componentLocalOrigin(component.typeId, component.properties) });
        circle.setAttribute("cx", String(preview.x));
        circle.setAttribute("cy", String(preview.y));
      };
      const finish = (pointer: PointerEvent): void => {
        circle.removeEventListener("pointermove", move);
        circle.removeEventListener("pointerup", finish);
        circle.removeEventListener("pointercancel", cancel);
        const canvas = document.querySelector<HTMLElement>(".canvas");
        if (!canvas) return;
        const scene = eventToCanvasPoint(pointer, canvas);
        const size = componentBox(component.typeId, component.properties);
        const local = sceneToLocal(scene, { size, position: { x: component.x, y: component.y },
          rotation: component.rotation, flipH: Boolean(component.flipH), flipV: Boolean(component.flipV),
          origin: componentLocalOrigin(component.typeId, component.properties) });
        const current = terminalPlacement(component, pin.id);
        if (!current) return;
        updateInstanceTerminal(component, pin.id, { x: Math.round(Math.max(0, Math.min(size.width, local.x)) * 10) / 10,
          y: Math.round(Math.max(0, Math.min(size.height, local.y)) * 10) / 10, angle: current.angle });
      };
      const cancel = (): void => { circle.removeEventListener("pointermove", move); circle.removeEventListener("pointerup", finish); circle.removeEventListener("pointercancel", cancel); render(); };
      circle.addEventListener("pointermove", move);
      circle.addEventListener("pointerup", finish);
      circle.addEventListener("pointercancel", cancel);
    });
    svg.appendChild(circle);
  });

  // No mesmo lugar do anterior: o bitmap da camada fixa (symbolLayers.ts) fica antes do `<svg>`, e o
  // raro bitmap "de cima", depois dele.
  const previousSymbol = el.querySelector(":scope > svg.component__symbol") ?? el.querySelector("svg");
  if (previousSymbol) previousSymbol.replaceWith(svg);
  else el.appendChild(svg);
  // Desenho por camadas (docs/70, etapa 2): o corpo fixo vira bitmap, só o que muda fica em SVG. As
  // classes de seleção/arrasto não mudam o corpo e ficam fora da chave.
  const layerClasses = el.className.split(/\s+/).filter((name) => name && name !== "selected" && name !== "dragging" && name !== "component--operator-active").join(" ");
  layerComponentSymbol(el, component.id, `${component.typeId}|${layerClasses}|${viewBox}|${bodyTransform}|${isFixedVolt ? 1 : 0}`, onlyIfChanged);
  el.querySelector(".pid-tuning-trigger")?.remove();
  if (component.typeId === "control.pid_station" && isComponentSelected(component.id)) {
    const trigger = document.createElement("button");
    trigger.type = "button";
    trigger.className = "pid-tuning-trigger";
    trigger.title = "Abrir Sintonia FOPDT";
    trigger.setAttribute("aria-label", "Abrir Sintonia FOPDT");
    trigger.textContent = "↗";
    trigger.addEventListener("pointerdown", (event) => {
      event.preventDefault();
      event.stopPropagation();
    });
    trigger.addEventListener("click", (event) => {
      event.preventDefault();
      event.stopPropagation();
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenPidTuning", componentId: component.id });
    });
    el.appendChild(trigger);
  }
}

// `PropertyFieldKind`/`PropertyField` agora moram em `batchProperties.ts` (roda em Node nos testes,
// sem DOM) -- este arquivo importa de lá em vez de duplicar, ver import no topo do arquivo.

interface PropertySheetOptions {
  titleText?: string;
  allowTitleEdit?: boolean;
  showVisibilityToggle?: boolean;
  onPropertyChange?: (key: string, value: string | number | boolean) => void;
  onClose?: () => void;
}

/** Valida/normaliza um hex de cor digitado à mão (`#RGB` ou `#RRGGBB`, `#` opcional) pro formato
 * `#rrggbb` que `<input type="color">` exige -- `undefined` pra qualquer entrada inválida (nunca
 * aplica lixo, ver `renderPropertyField`). */
function normalizeHexColor(value: string): string | undefined {
  const trimmed = value.trim().replace(/^#/, "");
  if (/^[0-9a-fA-F]{6}$/.test(trimmed)) return `#${trimmed.toLowerCase()}`;
  if (/^[0-9a-fA-F]{3}$/.test(trimmed)) return `#${trimmed.toLowerCase().split("").map((char) => char + char).join("")}`;
  return undefined;
}

function humanizePropertyName(name: string): string {
  return name
    .replace(/([a-z0-9])([A-Z])/g, "$1 $2")
    .replace(/[._-]+/g, " ")
    .replace(/\b\w/g, (char) => char.toUpperCase());
}

function inferPropertyGroup(name: string): string {
  const normalized = name.toLowerCase();
  if (normalized.includes("key") || normalized.includes("tecla")) return t("shortcut");
  if (normalized.includes("show") || normalized.includes("visible") || normalized.includes("title") || normalized.includes("label")) return t("visual");
  if (normalized.includes("pole") || normalized.includes("throw") || normalized.includes("close") || normalized.includes("open")) return t("principal");
  return t("principal");
}

/** Mesmo texto que `voltmeterReadoutText` produzia (hardcoded só pro voltímetro), generalizado pra
 * qualquer campo `showOnSymbol && editor==="display"`: valor medido ao vivo (telemetria, não uma
 * propriedade) enquanto a simulação roda, placeholder "..." até a primeira leitura chegar, "0.000"
 * quando parado. Não é mais inferência — é a única ponte documentada entre o schema (estático, por
 * typeId) e a telemetria (dinâmica, por instância, via `readoutsByComponentId`). */
function formatLiveReadout(schema: PropertySchemaEntry, component: WebviewComponentModel): string {
  const unit = schema.unit ? ` ${schema.unit}` : "";
  const live = numericReadout(component);
  if (typeof live === "number") return `${live.toFixed(3)}${unit}`;
  if (simulationStatus === "running") return `...${unit}`;
  return `0.000${unit}`;
}

/** Propriedade do typeId mostrada no rótulo de valor -- `component.valueLabelPropertyKey` (escolha
 * explícita da instância, ver `model.ts`) tem prioridade quando aponta pra um schema numérico
 * válido do typeId atual; senão cai pro default do catálogo (`showOnSymbol`). Mesma fonte
 * (`propertySchema` do catálogo) usada pelo diálogo de propriedades, ver `resolvePropertyFields`. */
function findShowOnSymbolSchema(component: WebviewComponentModel): PropertySchemaEntry | undefined {
  const schemas = catalogEntryFor(component.typeId)?.propertySchema;
  if (!schemas) return undefined;
  if (component.valueLabelPropertyKey) {
    const chosen = schemas.find(
      (schema) => schema.id === component.valueLabelPropertyKey && propertyFieldKindFromEditor(schema.editor) === "number"
    );
    if (chosen) return chosen;
  }
  return schemas.find((schema) => schema.showOnSymbol);
}

/** Propriedades numéricas do typeId elegíveis pro rótulo de valor -- usado só pra decidir SE mostra
 * o seletor de rádio "mostrar no símbolo" (`renderPropertyField`), não pra escolher a propriedade
 * em si (isso é `findShowOnSymbolSchema`). */
function numericFieldCandidates(component: WebviewComponentModel): PropertySchemaEntry[] {
  const schemas = catalogEntryFor(component.typeId)?.propertySchema;
  if (!schemas) return [];
  return schemas.filter((schema) => propertyFieldKindFromEditor(schema.editor) === "number" && !schema.hidden);
}

/** Texto do rótulo de valor (ex: "1 kΩ", ou a leitura ao vivo do voltímetro) — `undefined` quando o
 * typeId não tem propriedade `showOnSymbol` nenhuma (nada a mostrar). Generaliza o que antes era um
 * bloco hardcoded só pro voltímetro em `renderComponent`. */
function valueLabelText(component: WebviewComponentModel): string | undefined {
  if (isExternalProbeReadout(component.typeId)) {
    return formatProbeVoltage(numericReadout(component), simulationStatus === "running");
  }
  const schema = findShowOnSymbolSchema(component);
  if (!schema) return undefined;
  if (schema.editor === "display") return formatLiveReadout(schema, component);
  const raw = component.properties[schema.id] ?? schema.default;
  return typeof raw === "number" ? formatEngineeringValue(raw, schema.unit) : String(raw);
}

/** Valor realmente controlado pelo knob declarado pelo próprio ViewSpec. Não depende do typeId para
 * localizar a propriedade: qualquer device atual ou futuro que publique `dragAngular` ganha o
 * terceiro rótulo. A única apresentação especial é a posição normalizada 0..1 do potenciômetro,
 * mostrada como porcentagem, que é a leitura útil ao usuário em vez de uma fração sem unidade. */
function dialLabelText(component: WebviewComponentModel): string | undefined {
  const dial = viewSpecInteractionFor(component.typeId, "dragAngular");
  if (!dial) return undefined;
  const schema = catalogEntryFor(component.typeId)?.propertySchema?.find((entry) => entry.id === dial.prop);
  const raw = component.properties[dial.prop] ?? schema?.default;
  if (typeof raw !== "number" || !Number.isFinite(raw)) return raw === undefined ? undefined : String(raw);
  if (component.typeId === "passive.potentiometer") return `${Math.round(clampNumber(raw, 0, 1) * 100)} %`;
  return formatEngineeringValue(raw, schema?.unit ?? "");
}

function componentHasDialLabel(component: WebviewComponentModel): boolean {
  return viewSpecInteractionFor(component.typeId, "dragAngular") !== undefined;
}

/** `showValue` efetivo de um componente -- `false` incondicional pra typeId com mostrador embutido
 * no próprio SVG do símbolo (meters/voltímetro/readoutFormat, ver `usesEmbeddedValueLabel`), senão
 * o valor explícito da instância ou, na ausência, se o catálogo tem alguma propriedade
 * `showOnSymbol` (default "mostra se tem o que mostrar"). Ponto único -- calculado em dois lugares
 * antes (`externalLabelText`/`refreshReadouts`) sempre com a mesma expressão. */
function effectiveShowValue(component: WebviewComponentModel): boolean {
  // `showVolt` é a opção nativa do Probe. Projetos antigos receberam `showValue:false`
  // automaticamente quando o Probe era classificado incorretamente como mostrador embutido.
  if (isExternalProbeReadout(component.typeId)) return component.properties.showVolt !== false;
  if (usesEmbeddedValueLabel(component.typeId)) return false;
  return component.showValue ?? Boolean(findShowOnSymbolSchema(component));
}

/** Só faz sentido oferecer o checkbox "Mostrar valor" (`renderPropertySheet`) quando `showValue`
 * realmente controla algo: Probe tem seu próprio mecanismo (`showVolt`, fora de escopo aqui) e
 * typeIds com mostrador embutido no símbolo (`usesEmbeddedValueLabel`) nunca desenham o rótulo
 * externo de qualquer forma -- `effectiveShowValue` força `false`/lê `showVolt` antes de olhar
 * `component.showValue` nesses dois casos, então um checkbox ali seria inerte. */
function componentHasToggleableValueLabel(component: WebviewComponentModel): boolean {
  if (isExternalProbeReadout(component.typeId)) return false;
  if (usesEmbeddedValueLabel(component.typeId)) return false;
  return Boolean(findShowOnSymbolSchema(component));
}

function externalLabelText(component: WebviewComponentModel, kind: ExternalLabelKind): string | undefined {
  if (kind === "id") {
    // `symbol.pin` (Modo Símbolo) mostra o rótulo por padrão (`showId` ausente == visível, ao
    // contrário de um componente comum onde é opt-in) -- é a própria identidade elétrica exposta pro
    // usuário do subcircuito, então some só quando explicitamente ocultado (`showId===false`, ver
    // `PackagePin.labelHidden`/`symbolPinLabelPackageFields`), nunca por padrão.
    if (component.typeId === SYMBOL_PIN_TYPE_ID) return component.hidden || component.showId === false ? undefined : component.label;
    return !component.hidden && component.showId ? component.label : undefined;
  }
  if (kind === "value") return !component.hidden && effectiveShowValue(component) ? valueLabelText(component) : undefined;
  return !component.hidden && component.showDialValue === true ? dialLabelText(component) : undefined;
}

/** Espelha a fórmula de offset de `packagePinLeadSvg`/`defaultLabelPosition`
 * (`catalog/subcircuitSymbolScene.ts`, duplicada aqui pelo mesmo motivo de sempre -- este módulo
 * roda na Webview, sem acesso a código do host) -- posição PADRÃO do rótulo de um `symbol.pin`
 * (nenhum `__ui_idLabelX/Y` arrastado ainda), na direção OPOSTA à ponta do lead. Devolvida já como
 * DELTA relativo a `component.x/y` (canto superior-esquerdo da caixa), mesmo contrato de
 * `externalLabelOffset`/`setExternalLabelLayout`. */
function symbolPinDefaultLabelOffset(component: WebviewComponentModel): Point {
  const length = typeof component.properties.length === "number" ? component.properties.length : 8;
  const box = componentBox(component.typeId, component.properties);
  const anchor = { x: box.width / 2, y: box.height / 2 }; // relativo a component.x/y
  const fileAngle = (180 - component.rotation + 360) % 360;
  const offset = length + Math.max(2, 3.5); // labelSpace padrão = max(2, fontSize/2), fontSize fixo 7
  switch (fileAngle) {
    case 90: return { x: anchor.x, y: anchor.y + offset };
    case 180: return { x: anchor.x + offset, y: anchor.y };
    case 270: return { x: anchor.x, y: anchor.y - offset };
    default: return { x: anchor.x - offset, y: anchor.y }; // 0
  }
}

function defaultExternalLabelOffset(component: WebviewComponentModel, kind: ExternalLabelKind): Point {
  if (kind === "id" && component.typeId === SYMBOL_PIN_TYPE_ID) return symbolPinDefaultLabelOffset(component);
  return resolveDefaultExternalLabelOffset(
    kind,
    componentBox(component.typeId, component.properties),
    catalogEntryFor(component.typeId)?.package?.valueLabel
  );
}

function externalLabelOffset(component: WebviewComponentModel, kind: ExternalLabelKind): Point {
  const fallback = defaultExternalLabelOffset(component, kind);
  const x = component.properties[labelPropertyKey(kind, "x")];
  const y = component.properties[labelPropertyKey(kind, "y")];
  return {
    x: typeof x === "number" ? x : fallback.x,
    y: typeof y === "number" ? y : fallback.y,
  };
}

function externalLabelRotation(component: WebviewComponentModel, kind: ExternalLabelKind): 0 | 90 | 180 | 270 {
  const raw = component.properties[labelPropertyKey(kind, "rotation")];
  if (raw === undefined && kind === "value") {
    const packageRotation = catalogEntryFor(component.typeId)?.package?.valueLabel?.rotation;
    if (packageRotation === -90) return 270;
    if (packageRotation === 0 || packageRotation === 90 || packageRotation === 180 || packageRotation === 270) return packageRotation;
  }
  return raw === 90 || raw === 180 || raw === 270 ? raw : 0;
}

/** Caixa (mundo, não-rotacionada) de um rótulo externo, pra hit-test de marquee -- `undefined` se o
 * rótulo não mostra texto agora (mesmo critério de `renderExternalLabel`/`normalizeSelectedTextLabels`,
 * nunca um rótulo "fantasma" selecionável que não está nem desenhado). Mesma fórmula de tamanho já
 * usada pro `symbol.pin` ao vivo (`boxWidth`/`boxHeight` de `renderExternalLabel`); pro caso genérico
 * (`font-size:11px` fixo do CSS `.component-floating-label--id/--value`) usa a mesma fórmula de
 * estimativa de largura por caractere já estabelecida (`pinLabelBoxSize`/`renderPropertyField`), só
 * com folga um pouco maior (a caixa REAL do `<div>` genérico tem `padding:1px 2px`, nunca medida via
 * DOM aqui -- aproximação deliberada, suficiente pra um hit-test de marquee). */
function externalLabelWorldBox(component: WebviewComponentModel, kind: ExternalLabelKind): { left: number; top: number; right: number; bottom: number } | undefined {
  const text = externalLabelText(component, kind);
  if (!text) return undefined;
  const offset = externalLabelOffset(component, kind);
  const centerX = component.x + offset.x;
  const centerY = component.y + offset.y;
  const isLiveSymbolPinIdLabel = kind === "id" && component.typeId === SYMBOL_PIN_TYPE_ID && subcircuitEditorMode === "symbol";
  const fontSize = isLiveSymbolPinIdLabel
    ? (typeof component.properties.labelFontSize === "number" ? component.properties.labelFontSize : 7)
    : genericExternalLabelFontSize(kind, component.properties);
  const width = isLiveSymbolPinIdLabel ? Math.max(16, text.length * fontSize * 0.62 + 4) : Math.max(20, text.length * fontSize * 0.62 + 8);
  const height = fontSize + 6;
  return { left: centerX - width / 2, top: centerY - height / 2, right: centerX + width / 2, bottom: centerY + height / 2 };
}

function setExternalLabelLayout(component: WebviewComponentModel, kind: ExternalLabelKind, patch: Partial<{ x: number; y: number; rotation: 0 | 90 | 180 | 270 }>): void {
  if (patch.x !== undefined) {
    component.properties[labelPropertyKey(kind, "x")] = Math.round(patch.x);
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: labelPropertyKey(kind, "x"), value: Math.round(patch.x) });
  }
  if (patch.y !== undefined) {
    component.properties[labelPropertyKey(kind, "y")] = Math.round(patch.y);
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: labelPropertyKey(kind, "y"), value: Math.round(patch.y) });
  }
  if (patch.rotation !== undefined) {
    component.properties[labelPropertyKey(kind, "rotation")] = patch.rotation;
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: labelPropertyKey(kind, "rotation"), value: patch.rotation });
  }
}

/** Cor atual do rótulo externo -- `resolveExternalLabelColor` (`componentLabels.ts`) já devolve o
 * default correto POR KIND (`DEFAULT_ID_LABEL_COLOR`/`DEFAULT_VALUE_LABEL_COLOR`, batendo com o CSS
 * `.component-floating-label--id/--value`) quando a propriedade nunca foi customizada. */
function externalLabelColor(component: WebviewComponentModel, kind: ExternalLabelKind): string {
  return resolveExternalLabelColor(kind, component.properties);
}

/** Fonte atual do rótulo do `symbol.pin` ao vivo em Modo Símbolo (única propriedade `labelFontSize`,
 * SEM kind -- mecanismo separado, renderiza via SVG consolidado do símbolo, ver
 * `compileLiveSymbolPins`/`packagePinLeadSvg`). Rótulos genéricos (qualquer outro componente/kind)
 * usam `genericExternalLabelFontSize` (`componentLabels.ts`), com propriedade própria por kind. */
function externalLabelFontSize(component: WebviewComponentModel): number {
  return typeof component.properties.labelFontSize === "number" ? component.properties.labelFontSize : 7;
}

/** Monta os campos (cor sempre; tamanho da fonte sempre, exceto pro `symbol.pin` ao vivo que já tem
 * seu próprio campo `labelFontSize` dedicado -- ver `externalLabelFontSize` acima) pro diálogo de
 * propriedades de um rótulo externo (id/value) -- `field.key` já é a chave REAL de
 * `component.properties` (ver `labelPropertyKey`/`compileLiveSymbolPins`), então `renderPropertyField`
 * aplica direto via seu caminho padrão (`component.properties[key]=value` + `requestUpdateProperty`),
 * sem precisar de `onPropertyChange` customizado. Fix "tamanho de fonte não configurável pra label
 * comum" (2026-07-18): antes só `symbol.pin` ganhava este campo; todo outro componente (ex: os
 * switches relatados) nunca tinha como ajustar o tamanho do próprio rótulo. */
function externalLabelPropertyFields(component: WebviewComponentModel, kind: ExternalLabelKind): PropertyField[] {
  const fields: PropertyField[] = [
    { key: labelPropertyKey(kind, "color"), label: t("labelColor"), kind: "color", value: externalLabelColor(component, kind), group: t("visual") },
  ];
  if (kind === "id" && component.typeId === SYMBOL_PIN_TYPE_ID) {
    fields.push({ key: "labelFontSize", label: t("labelFontSize"), kind: "number", value: externalLabelFontSize(component), min: 4, max: 32, step: 1, group: t("visual") });
    // Fix "alinhamento não configurável em Editar Símbolo" (2026-07-18) -- ausente == "middle"
    // (mesmo default que `packagePinLeadSvg` já assume quando a chave não está em `properties`,
    // ver `symbolPinLabelPackageFields`). Só `symbol.pin` tem esse conceito -- rótulo genérico de
    // componente comum não expõe alinhamento, é sempre centralizado no ponto de ancoragem.
    fields.push({
      key: SYMBOL_PIN_LABEL_ALIGN_KEY,
      label: t("labelAlignment"),
      kind: "select",
      value: typeof component.properties[SYMBOL_PIN_LABEL_ALIGN_KEY] === "string" ? (component.properties[SYMBOL_PIN_LABEL_ALIGN_KEY] as string) : "middle",
      options: [
        { value: "start", label: t("labelAlignStart") },
        { value: "middle", label: t("labelAlignCenter") },
        { value: "end", label: t("labelAlignEnd") },
      ],
      group: t("visual"),
    });
  } else {
    fields.push({
      key: labelPropertyKey(kind, "size"),
      label: t("labelFontSize"),
      kind: "number",
      value: genericExternalLabelFontSize(kind, component.properties),
      min: 4,
      max: 32,
      step: 1,
      group: t("visual"),
    });
  }
  return fields;
}

/** Diálogo de propriedades de um rótulo externo (id/value) -- pedido real: "nem o botão de
 * propriedades deles aparece para eu mudar a cor"/"digitar a cor... ou escolher na paleta, mas poder
 * mudar o tamanho também igual era antes". Reaproveita o MESMO `renderPropertyField`/`propertyDialog`
 * de qualquer outro componente (nunca um widget novo por fora do fluxo já existente), só com uma
 * lista de campos menor (o rótulo não é um componente de catálogo próprio). */
function renderExternalLabelPropertySheet(component: WebviewComponentModel, kind: ExternalLabelKind, options: PropertySheetOptions = {}): HTMLElement {
  const shell = document.createElement("section");
  shell.className = "property-sheet";
  const titleBar = document.createElement("div");
  titleBar.className = "property-sheet__titlebar";
  const uid = document.createElement("div");
  uid.className = "property-sheet__uid";
  uid.textContent = options.titleText ?? `${t("properties")}: ${component.label}`;
  const closeButton = document.createElement("button");
  closeButton.type = "button";
  closeButton.className = "property-sheet__window-close";
  closeButton.textContent = "x";
  closeButton.addEventListener("click", () => options.onClose?.() ?? propertyDialog.close());
  titleBar.append(uid, closeButton);
  const fieldset = document.createElement("fieldset");
  fieldset.className = "property-sheet__group";
  // `options` (pedido real: rótulo de um componente EXPOSTO em Modo Placa precisa persistir no
  // `.lssubcircuit`, nunca via `requestUpdateProperty`/Core -- ver `openExposedLabelPropertyDialog`)
  // -- rótulo comum continua usando o caminho padrão (`options={}`, mesmo comportamento de sempre).
  for (const field of externalLabelPropertyFields(component, kind)) fieldset.appendChild(renderPropertyField(component, field, options));
  shell.append(titleBar, fieldset);
  return shell;
}

function openExternalLabelPropertyDialog(component: WebviewComponentModel, kind: ExternalLabelKind): void {
  activePropertyTarget = { kind: "text-label", componentId: component.id, labelKind: kind };
  propertyDialog.innerHTML = "";
  propertyDialog.append(renderExternalLabelPropertySheet(component, kind));
  if (!propertyDialog.open) propertyDialog.showModal();
}

interface LabelRef { component: WebviewComponentModel; kind: ExternalLabelKind; }

function labelRefKey(ref: LabelRef): string {
  return textLabelSelectionKey(ref.component.id, ref.kind);
}

interface SharedLabelField {
  key: string;
  label: string;
  kind: PropertyFieldKind;
  min?: number;
  max?: number;
  step?: number;
  value: SharedFieldValue;
  refs: LabelRef[];
}

/** Interseção por `key`+`kind` dos campos (`externalLabelPropertyFields`) de CADA rótulo selecionado
 * -- MESMO princípio de `batchProperties.ts::computeSharedPropertyFields`, reimplementado aqui (não
 * reaproveitado direto) porque aquela função é indexada por `component.id` (1 entrada por
 * COMPONENTE) -- um rótulo "id" e um "value" do MESMO componente selecionados juntos colidiriam na
 * mesma chave. Indexado por `labelRefKey` (componente+kind) em vez disso. */
function computeSharedLabelPropertyFields(labels: LabelRef[]): SharedLabelField[] {
  if (labels.length === 0) return [];
  const perLabelFields = labels.map((ref) => {
    const fields = new Map<string, PropertyField>();
    for (const field of externalLabelPropertyFields(ref.component, ref.kind)) fields.set(field.key, field);
    return fields;
  });
  const [firstFields, ...restFields] = perLabelFields;
  const shared: SharedLabelField[] = [];
  for (const [key, referenceField] of firstFields!) {
    const perRef = new Map<string, PropertyField>();
    perRef.set(labelRefKey(labels[0]!), referenceField);
    let compatible = true;
    for (let i = 0; i < restFields.length; i++) {
      const candidate = restFields[i]!.get(key);
      if (!candidate || candidate.kind !== referenceField.kind) {
        compatible = false;
        break;
      }
      perRef.set(labelRefKey(labels[i + 1]!), candidate);
    }
    if (!compatible) continue;
    const values = labels.map((ref) => perRef.get(labelRefKey(ref))!.value);
    const first = values[0];
    shared.push({
      key,
      label: referenceField.label,
      kind: referenceField.kind,
      min: referenceField.min,
      max: referenceField.max,
      step: referenceField.step,
      value: values.every((value) => value === first) ? { state: "common", value: first! } : { state: "mixed" },
      refs: labels,
    });
  }
  return shared;
}

/** Aplica `value` de `field` a TODOS os rótulos do lote de uma vez -- mesmo princípio de
 * `applyBatchChange` (componentes): muta `properties[key]` de cada componente DONO e manda
 * `requestUpdateProperty` em loop (verbo já existente, reaproveitado), `persistState()` uma única
 * vez no final (1 passo de Undo/Redo pro lote inteiro). */
function applyLabelBatchChange(field: SharedLabelField, value: string | number): void {
  for (const ref of field.refs) {
    ref.component.properties[field.key] = value;
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: ref.component.id, name: field.key, value });
  }
  persistState();
  render();
  refreshOpenPropertyDialog();
}

function renderLabelBatchField(field: SharedLabelField): HTMLElement {
  const row = document.createElement("label");
  row.className = "property-sheet__field-row";
  const caption = document.createElement("span");
  caption.className = "property-sheet__field-label";
  caption.textContent = `${field.label}:`;

  if (field.kind === "color") {
    const group = document.createElement("div");
    group.className = "property-sheet__color-group";
    const swatch = document.createElement("input");
    swatch.type = "color";
    swatch.className = "property-sheet__color-swatch";
    const text = document.createElement("input");
    text.type = "text";
    text.className = "property-sheet__field-input";
    text.placeholder = field.value.state === "mixed" ? t("mixedValuePlaceholder") : "#RRGGBB";
    const currentValue = field.value.state === "common" ? String(field.value.value) : "";
    swatch.value = (field.value.state === "common" && normalizeHexColor(currentValue)) || "#000000";
    text.value = currentValue;
    swatch.addEventListener("input", () => {
      text.value = swatch.value;
      applyLabelBatchChange(field, swatch.value);
    });
    text.addEventListener("change", () => {
      const hex = normalizeHexColor(text.value);
      if (!hex) {
        text.value = currentValue;
        return;
      }
      swatch.value = hex;
      text.value = hex;
      applyLabelBatchChange(field, hex);
    });
    group.append(swatch, text);
    row.append(caption, group);
    return row;
  }

  const input = document.createElement("input");
  input.className = "property-sheet__field-input";
  input.type = "number";
  if (field.min !== undefined) input.min = String(field.min);
  if (field.max !== undefined) input.max = String(field.max);
  if (field.step !== undefined) input.step = String(field.step);
  if (field.value.state === "common") input.value = String(field.value.value);
  else input.placeholder = t("mixedValuePlaceholder");
  let userEdited = false;
  input.addEventListener("input", () => { userEdited = true; });
  input.addEventListener("change", () => {
    if (field.value.state === "mixed" && !userEdited) return;
    applyLabelBatchChange(field, Number(input.value));
  });
  row.append(caption, input);
  return row;
}

function renderTextLabelBatchPropertySheet(labels: LabelRef[]): HTMLElement {
  const shell = document.createElement("section");
  shell.className = "property-sheet";
  const titleBar = document.createElement("div");
  titleBar.className = "property-sheet__titlebar";
  const uid = document.createElement("div");
  uid.className = "property-sheet__uid";
  uid.textContent = `${labels.length} ${t("labelsSelected")}`;
  const closeButton = document.createElement("button");
  closeButton.type = "button";
  closeButton.className = "property-sheet__window-close";
  closeButton.textContent = "x";
  closeButton.addEventListener("click", () => propertyDialog.close());
  titleBar.append(uid, closeButton);
  const fieldset = document.createElement("fieldset");
  fieldset.className = "property-sheet__group";
  const fields = computeSharedLabelPropertyFields(labels);
  if (fields.length === 0) {
    const empty = document.createElement("p");
    empty.className = "property-sheet__empty";
    empty.textContent = t("batchNoSharedFields");
    fieldset.appendChild(empty);
  } else {
    for (const field of fields) fieldset.appendChild(renderLabelBatchField(field));
  }
  shell.append(titleBar, fieldset);
  return shell;
}

function openTextLabelBatchPropertyDialog(labels: LabelRef[]): void {
  activePropertyTarget = { kind: "text-label-batch", labels: labels.map((ref) => ({ componentId: ref.component.id, labelKind: ref.kind })) };
  propertyDialog.innerHTML = "";
  propertyDialog.append(renderTextLabelBatchPropertySheet(labels));
  if (!propertyDialog.open) propertyDialog.showModal();
}

function isMcuHostComponent(component: WebviewComponentModel): boolean {
  return component.typeId === "mcu.checked" || isMcuHostTypeId(component.typeId);
}

function isMcuHostTypeId(typeId: string): boolean {
  const entry = catalogEntryFor(typeId);
  return entry?.mcuHost === true;
}

function serialPortsForTypeId(typeId: string): McuSerialPortEntry[] {
  return catalogEntryFor(typeId)?.serialPorts ?? [];
}

function buildExposedComponentMenuItems(component: WebviewComponentModel): ContextMenuItem[] {
  const sourceId = catalogEntryFor(component.typeId)?.registeredSourceId;
  if (!sourceId) return [];
  ensureBoardOverlayData(component);
  const items = boardOverlayDataByComponentId.get(component.id) ?? [];
  // Filtra por `exported`, NUNCA `exposed` -- pedido real: "componente exposto e propriedade
  // exportada devem ser conceitos independentes. Tornar um componente exposto não pode exportar
  // automaticamente todas as suas propriedades." Um componente pode aparecer no Símbolo (exposto)
  // sem nunca aparecer aqui, e vice-versa.
  return items
    .filter((item) => item.exported)
    .map((item) => {
      const actions: ContextMenuItem[] = [];
      if (isMcuHostTypeId(item.typeId)) {
        actions.push(
          { label: t("loadFirmware"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestChooseExposedMcuFirmware", outerComponentId: component.id, innerComponentId: item.id }) },
          { label: t("debugFirmware"), onClick: () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestDebugMcuFirmware", componentId: component.id, innerComponentId: item.id }) },
          ...serialPortsForTypeId(item.typeId).map((port) => ({
            label: `${t("openSerialMonitor")} ${port.label}`,
            onClick: () => send({
              version: WEBVIEW_MESSAGE_VERSION,
              type: "requestOpenExposedMcuSerialMonitor",
              outerComponentId: component.id,
              innerComponentId: item.id,
              usartIndex: port.usartIndex,
            }),
          } satisfies ContextMenuItem)),
        );
      }
      actions.push({ label: t("properties"), icon: "properties", onClick: () => openExposedInternalPropertyDialog(component.id, sourceId, item) });
      return { label: item.label, items: actions } satisfies ContextMenuItem;
    });
}

function augmentRuntimePropertyFields(component: WebviewComponentModel, fields: PropertyField[]): PropertyField[] {
  if (!isMcuHostComponent(component)) return fields;
  const existingKeys = new Set(fields.map((field) => field.key));
  const augmented = [...fields];
  if (!existingKeys.has("firmwarePath")) {
    augmented.push({
      key: "firmwarePath",
      label: t("firmwarePath"),
      kind: "text",
      value: component.properties.firmwarePath ?? "",
      group: t("firmwareGroup"),
    });
  }
  if (component.typeId === "mcu.checked") return augmented.filter(field => field.key !== "qemuBinaryOverride")
    .map(field => field.key === "firmwarePath" ? { ...field, label: t("firmwarePath"), group: t("firmwareGroup") } : field);
  if (!existingKeys.has("qemuBinaryOverride")) {
    augmented.push({
      key: "qemuBinaryOverride",
      label: t("qemuBinary"),
      kind: "text",
      value: component.properties.qemuBinaryOverride ?? "",
      group: t("firmwareGroup"),
    });
  }
  return augmented;
}

/** Schema-driven: grupo/ordem/rótulo/editor/min/max/opções vêm do `propertySchema` que o Core
 * declarou pro typeId (built-in ou plugin, ver `getPropertySchemas`) em vez de inferidos do valor JS
 * (`typeof value`) e de heurística de nome -- isso é o que faz spinbox, select/enum, campo oculto e
 * rótulo customizado funcionarem de verdade. Cai pra `inferPropertyFields` (heurística antiga) só
 * quando o Core ainda não tem schema pra este typeId (registrado-mas-desabilitado, por exemplo) --
 * degradação graciosa, nunca quebra o diálogo. */
function resolvePropertyFields(component: WebviewComponentModel): PropertyField[] {
  const catalogEntry = catalogEntryFor(component.typeId);
  const schema = catalogEntry?.propertySchema;
  if (!schema || schema.length === 0) return augmentRuntimePropertyFields(component, inferPropertyFields(component));

  const fields: PropertyField[] = [];
  // HART modem: only the fields of the chosen PC link; the serial port is
  // picked from the ports present on this computer.
  const hartModem = component.typeId === "protocol.hart.modem";
  const modemOverUdp = hartModem && String(component.properties.pc_link ?? "serial") === "udp";
  // Serial Port: list too, but a free text field while there is nothing to list or create (e.g. a
  // Linux PC with no serial port yet), so a name can still be typed.
  const hostPortPicker = hartModem
    || (component.typeId === "peripherals.serialport" && (hostSerialPorts.length > 0 || hostCanCreateVirtualPort));
  if ((hartModem || component.typeId === "peripherals.serialport") && Date.now() - hostSerialPortsRequestedAt > 5000) {
    hostSerialPortsRequestedAt = Date.now();
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestHostSerialPorts" });
  }
  // Campos condicionais (diálogo do Simulink: limites só com "Limit output" marcado...): vale o
  // valor atual da instância, completado pelos padrões do catálogo.
  const effectiveProperties = { ...(catalogEntry?.defaultProperties ?? {}), ...component.properties };
  for (const propSchema of schema) {
    if (propSchema.hidden && !propertyDialogShowAll) continue;
    if (propSchema.visibleWhen && !propertyDialogShowAll && !conditionsHold(propSchema.visibleWhen, effectiveProperties)) continue;
    if (hartModem && (modemOverUdp ? propSchema.id === "port_name" : propSchema.id === "udp_address" || propSchema.id === "udp_port")) continue;
    if (hostPortPicker && propSchema.id === "port_name") {
      const current = String(component.properties.port_name ?? propSchema.default ?? "");
      const names = [...new Set([...(current ? [current] : []), ...hostSerialPorts])];
      const virtualPorts = new Set(hostVirtualSerialPorts.map((name) => name.toUpperCase()));
      const options = names.map((name) => ({
        value: name,
        label: virtualPorts.has(name.toUpperCase()) ? `${name} (${t("virtualPortTag")})` : name,
      }));
      if (hostCanCreateVirtualPort) options.push({ value: CREATE_VIRTUAL_PORT_OPTION, label: t("createVirtualPort") });
      fields.push({
        key: propSchema.id, label: propSchema.label, kind: "select", value: current, readonly: propSchema.readOnly,
        group: propSchema.group || t("principal"), options,
      });
      continue;
    }
    const bindingSourceField = (subcircuitEditorMode === "circuit" || subcircuitEditorMode === "hmi")
      && isGraphicalTypeId(component.typeId)
      && /^bindSource(?:B|C)?$/.test(propSchema.id);
    const bindingChannelOptions = (subcircuitEditorMode === "circuit" || subcircuitEditorMode === "hmi")
      && isGraphicalTypeId(component.typeId)
      ? graphicalBindingChannelOptions(component, propSchema.id)
      : undefined;
    const actionTargetField = (subcircuitEditorMode === "circuit" || subcircuitEditorMode === "hmi")
      && isGraphicalActionTypeId(component.typeId)
      && propSchema.id === "actionTarget";
    const actionPropertyOptions = (subcircuitEditorMode === "circuit" || subcircuitEditorMode === "hmi")
      && isGraphicalActionTypeId(component.typeId)
      && propSchema.id === "actionProperty"
      ? graphicalActionPropertyOptions(component)
      : undefined;
    const kind = bindingSourceField || bindingChannelOptions || actionTargetField || actionPropertyOptions
      ? "select"
      : propertyFieldKindFromEditor(propSchema.editor);
    const isLiveReadout = kind === "readonly" && Boolean(propSchema.showOnSymbol);
    // "filePath" tem 2 fontes possíveis: o caso especial único `subcircuitPath` (bloco genérico de
    // subcircuito por caminho) nunca guarda o caminho em `properties` -- vem de
    // `component.subcircuitRef.path` (ver model.ts), a mesma referência usada pra resolver
    // pinos/package/relink, nunca duplicada num segundo lugar. Qualquer OUTRO campo `filePath`
    // (ex: `graphics.image.path`) é genérico e guarda direto em `properties[id]`, como qualquer
    // outra propriedade -- ver `renderPropertyField`/`requestChooseFile`.
    const value = isLiveReadout
      ? formatLiveReadout(propSchema, component)
      : kind === "filePath"
        ? propSchema.id === "subcircuitPath"
          ? (component.subcircuitRef?.path ?? "")
          : propSchema.id === "devicePath"
            ? (component.deviceRef?.path ?? "")
          : (component.properties[propSchema.id] ?? propSchema.default ?? "")
        : component.properties[propSchema.id] ?? propSchema.default;
    const options = bindingSourceField
      ? graphicalBindingSourceOptions(component, String(value ?? ""))
      : actionTargetField
        ? graphicalActionTargetOptions(String(value ?? ""))
        : actionPropertyOptions ?? bindingChannelOptions ?? propSchema.options;
    fields.push({
      key: propSchema.id,
      label: propSchema.label,
      kind,
      value,
      readonly: propSchema.readOnly || isLiveReadout,
      group: propSchema.group || t("principal"),
      min: propSchema.min,
      max: propSchema.max,
      step: propSchema.step,
      options,
      unit: propSchema.unit,
    });
  }
  return augmentRuntimePropertyFields(component, fields);
}

/** Fonte de binding é uma identidade de componente, então oferecemos os componentes da cena que
 * publicam leitura decodificável pelo contrato ABI (`readoutFormat`). IDs ficam visíveis para
 * desambiguar tags repetidas; uma referência antiga também permanece selecionável até o usuário
 * corrigir ou limpar o binding. */
function graphicalBindingSourceOptions(
  component: WebviewComponentModel,
  currentSourceId: string,
): Array<{ value: string; label: string }> {
  const noBindingLabel = currentLocale() === "pt-BR" ? "— sem binding —" : "— no binding —";
  const options: Array<{ value: string; label: string }> = [{ value: "", label: noBindingLabel }];
  const candidates = state.components
    .filter((candidate) => candidate.id !== component.id && Boolean(catalogEntryFor(candidate.typeId)?.readoutFormat))
    .sort((a, b) => a.label.localeCompare(b.label) || a.id.localeCompare(b.id));
  for (const candidate of candidates) {
    const shortId = candidate.id.length > 12 ? `${candidate.id.slice(0, 8)}…` : candidate.id;
    options.push({ value: candidate.id, label: `${candidate.label} (${candidate.typeId}) · ${shortId}` });
  }
  if (currentSourceId && !options.some((option) => option.value === currentSourceId)) {
    const existingSource = state.components.find((candidate) => candidate.id === currentSourceId);
    const issueLabel = existingSource
      ? currentLocale() === "pt-BR" ? "fonte não publica leitura compatível" : "source has no compatible readout"
      : currentLocale() === "pt-BR" ? "fonte não encontrada" : "source not found";
    options.push({ value: currentSourceId, label: `${issueLabel} · ${currentSourceId}` });
  }
  return options;
}

function graphicalBindingChannelOptions(
  component: WebviewComponentModel,
  propertyId: string,
): Array<{ value: string; label: string }> | undefined {
  const match = /^bindChannel(B|C)?$/.exec(propertyId);
  if (!match) return undefined;
  const sourceId = component.properties[`bindSource${match[1] ?? ""}`];
  if (typeof sourceId !== "string" || sourceId.length === 0) return undefined;
  const source = state.components.find((candidate) => candidate.id === sourceId);
  const format = source ? catalogEntryFor(source.typeId)?.readoutFormat : undefined;
  if (!format) return undefined;
  if (source?.typeId === "python.programmable") {
    try {
      const ports = JSON.parse(String(source.properties.ports ?? "{}")) as { outputs?: Array<{ name?: string; type?: string; unit?: string }> };
      return (ports.outputs ?? []).map((port, index) => ({
        value: String(index),
        label: [port.name || `Saída ${index + 1}`, port.type, port.unit].filter(Boolean).join(" · "),
      }));
    } catch { return []; }
  }
  const count = format.kind === "scalar" ? 1 : format.channels;
  if (!Number.isInteger(count) || count < 1) return undefined;
  return Array.from({ length: count }, (_, index) => ({
    value: String(index),
    label: currentLocale() === "pt-BR" ? `Canal ${index + 1} (índice ${index})` : `Channel ${index + 1} (index ${index})`,
  }));
}

function graphicalActionTargetOptions(currentTargetId: string): Array<{ value: string; label: string }> {
  const noTargetLabel = currentLocale() === "pt-BR" ? "— selecione um alvo —" : "— select a target —";
  const options: Array<{ value: string; label: string }> = [{ value: "", label: noTargetLabel }];
  const candidates = state.components
    .filter((candidate) => graphicalActionPropertyNames(candidate).length > 0)
    .sort((a, b) => a.label.localeCompare(b.label) || a.id.localeCompare(b.id));
  for (const candidate of candidates) {
    const shortId = candidate.id.length > 12 ? `${candidate.id.slice(0, 8)}…` : candidate.id;
    options.push({ value: candidate.id, label: `${candidate.label} (${candidate.typeId}) · ${shortId}` });
  }
  if (currentTargetId && !options.some((option) => option.value === currentTargetId)) {
    const missingLabel = currentLocale() === "pt-BR" ? "alvo inválido ou sem propriedades editáveis" : "invalid target or no editable properties";
    options.push({ value: currentTargetId, label: `${missingLabel} · ${currentTargetId}` });
  }
  return options;
}

function graphicalActionPropertyNames(target: WebviewComponentModel): Array<{ id: string; label: string }> {
  const schema = catalogEntryFor(target.typeId)?.propertySchema ?? [];
  const writable = new Map<string, string>();
  const blocked = new Set<string>();
  for (const field of schema) {
    if (field.readOnly || field.hidden || field.affectsPinCount || propertyFieldKindFromEditor(field.editor) === "readonly") {
      blocked.add(field.id);
      continue;
    }
    writable.set(field.id, field.label || field.id);
  }
  for (const key of Object.keys(target.properties)) {
    if (key.startsWith("__") || blocked.has(key) || writable.has(key)) continue;
    writable.set(key, humanizePropertyName(key));
  }
  return [...writable].map(([id, label]) => ({ id, label })).sort((a, b) => a.label.localeCompare(b.label) || a.id.localeCompare(b.id));
}

function graphicalActionPropertyOptions(component: WebviewComponentModel): Array<{ value: string; label: string }> | undefined {
  const targetId = component.properties.actionTarget;
  if (typeof targetId !== "string" || targetId.length === 0) return undefined;
  const target = state.components.find((candidate) => candidate.id === targetId);
  if (!target) return undefined;
  const propertyNames = graphicalActionPropertyNames(target);
  if (propertyNames.length === 0) return undefined;
  const options = [{
    value: "",
    label: currentLocale() === "pt-BR" ? "— selecione uma propriedade —" : "— select a property —",
  }, ...propertyNames.map((property) => ({ value: property.id, label: `${property.label} (${property.id})` }))];
  const currentProperty = component.properties.actionProperty;
  if (typeof currentProperty === "string" && currentProperty.length > 0 && !options.some((option) => option.value === currentProperty)) {
    options.push({
      value: currentProperty,
      label: `${currentLocale() === "pt-BR" ? "propriedade indisponível" : "property unavailable"} (${currentProperty})`,
    });
  }
  return options;
}

function inferPropertyFields(component: WebviewComponentModel): PropertyField[] {
  const fields: PropertyField[] = [];
  for (const [key, value] of Object.entries(component.properties)) {
    if (key.startsWith("__ui_")) continue;
    // `@<filho>.<prop>`: edição por instância de uma propriedade exportada -- já aparece (com o
    // rótulo e o editor certos) em "Propriedades exportadas", nunca como campo cru aqui.
    if (isChildPropertyKey(key)) continue;
    // `pinId` de `symbol.pin` é a identidade ELÉTRICA (join key com o túnel interno, ver
    // `renamePinIdCascade`) -- rótulo genérico "Pin Id" ficava fácil de confundir com "Titulo"
    // (`component.label`, só o texto exibido). Label explícito, mesmo termo do diálogo real do
    // SimulIDE ("id" do `PackagePin`).
    const label = component.typeId === SYMBOL_PIN_TYPE_ID && key === "pinId" ? t("pinElectricalId") : humanizePropertyName(key);
    fields.push({
      key,
      label,
      kind: typeof value === "boolean" ? "boolean" : typeof value === "number" ? "number" : "text",
      value,
      group: inferPropertyGroup(key),
    });
  }

  if (component.typeId === "instruments.voltmeter") {
    fields.push({
      key: "__meter_readout__",
      label: t("measuredVoltage"),
      kind: "readonly",
      value: voltmeterReadoutText(component),
      readonly: true,
      group: t("reading"),
    });
  }

  return augmentRuntimePropertyFields(component, fields);
}

function groupFields(fields: PropertyField[]): Map<string, PropertyField[]> {
  const groups = new Map<string, PropertyField[]>();
  for (const field of fields) {
    const list = groups.get(field.group) ?? [];
    list.push(field);
    groups.set(field.group, list);
  }
  return groups;
}

/** Renomeia o `pinId` de um `symbol.pin` e cascateia pro(s) túnel(s) internos ligados a ele --
 * editar `properties.pinId` como um campo de propriedade GENÉRICO qualquer (`requestUpdateProperty`
 * comum) mudaria só o pino, deixando o(s) túnel(s) internos (`state.components`, ainda com o pinId
 * ANTIGO) órfãos -- exatamente o erro bloqueante "Pino sem túnel" que `subcircuitValidation.ts`
 * detectaria só no próximo save, tarde demais pro usuário entender o que quebrou. Ignora silenciosamente
 * (mantém o valor anterior) se o novo id for vazio ou já usado por outro pino da mesma cena -- mesmo
 * espírito de `createPin`/`subcircuitPinModel.ts`, nunca dois pinos com o mesmo id. */
function renamePinIdCascade(pinComponent: WebviewComponentModel, rawNewPinId: string): void {
  const newPinId = rawNewPinId.trim();
  const oldPinId = typeof pinComponent.properties.pinId === "string" ? pinComponent.properties.pinId : "";
  if (!newPinId || newPinId === oldPinId) {
    refreshOpenPropertyDialog();
    return;
  }
  const collidesWithAnotherPin = state.symbolElements.some(
    (el) => el.id !== pinComponent.id && el.typeId === SYMBOL_PIN_TYPE_ID && el.properties.pinId === newPinId
  );
  if (collidesWithAnotherPin) {
    refreshOpenPropertyDialog();
    return;
  }
  pinComponent.properties.pinId = newPinId;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: pinComponent.id, name: "pinId", value: newPinId });
  for (const tunnel of state.components) {
    if (tunnel.typeId !== TUNNEL_TYPE_ID || tunnel.properties.pinId !== oldPinId) continue;
    tunnel.properties.pinId = newPinId;
    // `properties.name` é corrigido pra bater com o novo `pinId` automaticamente no próximo save
    // (`renameCanonicalTunnelNames`, rodado incondicionalmente por `finalizeSubcircuitDocumentForSave`)
    // -- nunca precisa ser escrito aqui, evita duplicar a regra nos dois lados.
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: tunnel.id, name: "pinId", value: newPinId });
  }
  regenerateCurrentGenericSymbol();
  persistState();
  render();
  refreshOpenPropertyDialog();
}

function renderPropertyField(component: WebviewComponentModel, field: PropertyField, options: PropertySheetOptions = {}): HTMLElement {
  const applyChange = (value: string | number | boolean): void => {
    if (component.typeId === SYMBOL_PIN_TYPE_ID && field.key === "pinId" && typeof value === "string") {
      renamePinIdCascade(component, value);
      return;
    }
    component.properties[field.key] = value;
    // A manual slider's current OUT must stay inside its configured process
    // range, including immediately after an inspector edit to either limit.
    let clampedSliderValue: number | undefined;
    if (component.typeId === "graphics.slider" &&
        (field.key === "value" || field.key === "actionMin" || field.key === "actionMax")) {
      const minimum = Number(component.properties.actionMin ?? 0);
      const maximum = Number(component.properties.actionMax ?? 100);
      const current = Number(component.properties.value ?? 50);
      if (Number.isFinite(minimum) && Number.isFinite(maximum) && minimum <= maximum && Number.isFinite(current)) {
        const clamped = Math.max(minimum, Math.min(maximum, current));
        if (clamped !== current) {
          component.properties.value = clamped;
          if (field.key === "value") value = clamped;
          else clampedSliderValue = clamped;
        }
      }
    }
    if (options.onPropertyChange) {
      options.onPropertyChange(field.key, value);
      if (clampedSliderValue !== undefined) options.onPropertyChange("value", clampedSliderValue);
    } else {
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: field.key, value });
      if (clampedSliderValue !== undefined) {
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty",
          componentId: component.id, name: "value", value: clampedSliderValue });
      }
      persistState();
      // Sem isto, o corpo do símbolo (curva do gate, bolha de inversão, etc. -- tudo que depende de
      // `properties` mas não de `pins[]`) só reaparecia depois de ALGUM outro gatilho de render
      // (clicar noutro componente, mover o mouse) -- a mutação local de `component.properties` acima
      // já é o dado certo, só faltava mandar o canvas redesenhar com ele (mesmo padrão de
      // `applyLabelBatchChange`/`renamePinIdCascade`, que já chamam `render()` aqui perto). O eco
      // `syncStatePatch` do host (que traz `pins[]` recalculado p/ propriedades `affectsPinCount`)
      // ainda chega depois e re-renderiza de novo -- este `render()` só cobre o intervalo até lá.
      render();
    }
    refreshOpenPropertyDialog();
  };
  if (field.kind === "filePath") {
    // Bloco genérico de subcircuito por caminho (`field.key === "subcircuitPath"`) -- NUNCA edita
    // `component.properties[field.key]` direto (o campo é só leitura + botão), o caminho de verdade
    // mora em `component.subcircuitRef` (ver `resolvePropertyFields`). Escolher/trocar arquivo é um
    // fluxo assíncrono no host (parse + troca de typeId/pinos/package + registro no Core) -- mesmo
    // comando usado pelo menu de contexto "Localizar arquivo do subcircuito...". Qualquer OUTRO
    // campo `filePath` (ex: `graphics.image.path`, usado pela Figura/ícone da autoria de Package,
    // `.spec/archive/legacy-v2/lasecsimul.spec`) é genérico: `requestChooseFile` lê o arquivo no host e grava o
    // resultado direto em `properties[propertyKey]` -- sem trocar typeId/pinos/nada mais.
    const isSubcircuitRefPath = field.key === "subcircuitPath";
    const isDeviceRefPath = field.key === "devicePath";
    const row = document.createElement("label");
    row.className = "property-sheet__field-row";
    const caption = document.createElement("span");
    caption.className = "property-sheet__field-label";
    caption.textContent = `${field.label}:`;
    const fileGroup = document.createElement("div");
    fileGroup.className = "property-sheet__file-group";
    const pathText = document.createElement("input");
    pathText.className = "property-sheet__field-input";
    pathText.type = "text";
    pathText.readOnly = true;
    const isPlcProgram = component.typeId === "plc.instance" && field.key === "plcIecProjectRef";
    pathText.value = String(field.value) || (isPlcProgram ? t("plcProgramNone") : t("noSubcircuitFileChosen"));
    pathText.title = String(field.value);
    const browseButton = document.createElement("button");
    browseButton.type = "button";
    browseButton.className = "property-sheet__file-browse-button";
    browseButton.textContent = t("chooseSubcircuitFile");
    browseButton.addEventListener("click", () => {
      if (isPlcProgram) {
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestChooseFile", componentId: component.id, propertyKey: field.key });
      } else if (isSubcircuitRefPath) {
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestChooseSubcircuitFile", componentId: component.id });
      } else if (isDeviceRefPath) {
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestChooseDeviceFile", componentId: component.id });
      } else {
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestChooseFile", componentId: component.id, propertyKey: field.key });
      }
    });
    fileGroup.append(pathText, browseButton);
    if (isPlcProgram) {
      const actions = document.createElement("div");
      actions.className = "property-sheet__plc-actions";
      const newButton = document.createElement("button");
      newButton.type = "button";
      newButton.textContent = t("plcNewProject");
      newButton.addEventListener("click", () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestCreatePlcProject", componentId: component.id }));
      const openButton = document.createElement("button");
      openButton.type = "button";
      openButton.textContent = t("plcOpenProgram");
      openButton.addEventListener("click", () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenPlcProgram", componentId: component.id }));
      actions.append(newButton, openButton);
      row.append(caption, fileGroup, actions);
    } else {
      row.append(caption, fileGroup);
    }
    return row;
  }
  if (field.kind === "boolean") {
    const row = document.createElement("label");
    row.className = "property-sheet__check-row";
    const input = document.createElement("input");
    input.type = "checkbox";
    input.checked = Boolean(field.value);
    input.disabled = field.readonly ?? false;
    input.addEventListener("change", () => {
      applyChange(input.checked);
      const visualFlags = componentVisualFlags(component);
      if (visualFlags.isToggleClickable && field.key === "closed") updateRenderedToggleState(component);
      if (visualFlags.isFixedVolt && field.key === "out") updateRenderedFixedVoltState(component);
    });
    const text = document.createElement("span");
    text.textContent = field.label;
    row.append(input, text);
    return row;
  }

  const row = document.createElement("label");
  row.className = "property-sheet__field-row";
  const caption = document.createElement("span");
  caption.className = "property-sheet__field-label";
  caption.textContent = `${field.label}:`;

  // Campos numéricos internos do HART (endereço, código de alarme, data e
  // número de montagem) compartilham o mesmo modo Human/HEX das variáveis
  // configuradas abaixo. Em Human, enums exibem a descrição normativa; em
  // HEX, o usuário edita exatamente o código de fio, sem mudar o valor
  // canônico persistido.
  const isHartInternalNumber = component.typeId.startsWith("protocol.hart.") && field.group === "HART" && field.kind === "number";
  if (isHartInternalNumber) {
    const presentation = hartPresentationFor(component);
    const table = field.key === "alarmSelectionCode" ? hartCommonTableForType("ENUM06") : undefined;
    const width = field.key === "finalAssemblyNumber" ? 3 : 1;
    if (presentation === "human" && table?.kind === "enum") {
      const select = document.createElement("select");
      select.className = "property-sheet__field-input";
      select.disabled = Boolean(field.readonly);
      const current = typeof field.value === "number" ? Math.trunc(field.value) : Number(field.value) || 0;
      if (table.values[current] === undefined) {
        const unknown = document.createElement("option");
        unknown.value = String(current);
        unknown.textContent = `${formatHartHex(current, width)} — Código não catalogado`;
        select.appendChild(unknown);
      }
      for (const [code, description] of Object.entries(table.values)) {
        const option = document.createElement("option");
        option.value = code;
        option.textContent = `${formatHartHex(Number(code), width)} — ${description}`;
        select.appendChild(option);
      }
      select.value = String(current);
      select.addEventListener("change", () => applyChange(Number(select.value)));
      row.append(caption, select);
      return row;
    }
    if (presentation === "hex") {
      const input = document.createElement("input");
      input.className = "property-sheet__field-input";
      input.type = "text";
      input.value = formatHartHex(field.value, width);
      input.readOnly = Boolean(field.readonly);
      input.title = "Código hexadecimal HART";
      if (!input.readOnly) {
        input.addEventListener("change", () => {
          const parsed = Number.parseInt(input.value.trim().replace(/^0x/i, ""), 16);
          if (!Number.isFinite(parsed)) { input.value = formatHartHex(field.value, width); return; }
          const value = clampNumber(parsed, field.min ?? 0, field.max ?? (2 ** (width * 8) - 1));
          applyChange(value);
        });
      }
      row.append(caption, input);
      return row;
    }
  }

  if (field.kind === "select") {
    const select = document.createElement("select");
    select.className = "property-sheet__field-input";
    select.disabled = Boolean(field.readonly);
    for (const option of field.options ?? []) {
      const optionEl = document.createElement("option");
      optionEl.value = option.value;
      optionEl.textContent = option.label;
      optionEl.selected = option.value === String(field.value);
      select.appendChild(optionEl);
    }
    select.addEventListener("change", () => {
      applyChange(typeof field.value === "number" ? Number(select.value) : select.value);
    });
    row.append(caption, select);
    return row;
  }

  if (field.kind === "textarea") {
    const textarea = document.createElement("textarea");
    textarea.className = "property-sheet__field-input property-sheet__field-input--textarea";
    textarea.value = String(field.value);
    textarea.readOnly = Boolean(field.readonly);
    if (!textarea.readOnly) {
      textarea.addEventListener("change", () => applyChange(textarea.value));
    }
    row.append(caption, textarea);
    return row;
  }

  if (field.kind === "color") {
    // Antes só existia a paleta nativa (`<input type="color">`, sem jeito de digitar um hex direto)
    // -- pedido real: "digitar a cor tipo #FAFAC8 ou escolher na paleta". Texto + paleta lado a lado,
    // sincronizados nos dois sentidos: escolher na paleta atualiza o texto; digitar um hex válido
    // atualiza a paleta; hex inválido volta pro valor anterior (nunca aplica lixo).
    const group = document.createElement("div");
    group.className = "property-sheet__color-group";
    const swatch = document.createElement("input");
    swatch.type = "color";
    swatch.className = "property-sheet__color-swatch";
    const text = document.createElement("input");
    text.type = "text";
    text.className = "property-sheet__field-input";
    text.placeholder = "#RRGGBB";
    const currentHex = normalizeHexColor(String(field.value)) ?? "#000000";
    swatch.value = currentHex;
    text.value = String(field.value);
    const isReadonly = Boolean(field.readonly);
    swatch.disabled = isReadonly;
    text.readOnly = isReadonly;
    if (!isReadonly) {
      swatch.addEventListener("input", () => {
        text.value = swatch.value;
        applyChange(swatch.value);
      });
      text.addEventListener("change", () => {
        const hex = normalizeHexColor(text.value);
        if (!hex) { text.value = String(field.value); return; }
        swatch.value = hex;
        text.value = hex;
        applyChange(hex);
      });
    }
    group.append(swatch, text);
    row.append(caption, group);
    return row;
  }

  const hartTextCodec = component.typeId.startsWith("protocol.hart.") && field.group === "HART"
    ? hartTextWireCodecByProperty[field.key]
    : undefined;
  if (field.kind === "text" && hartTextCodec && hartPresentationFor(component) === "hex") {
    const input = document.createElement("input");
    input.className = "property-sheet__field-input";
    input.type = "text";
    input.value = hartTextAsHex(field.value, hartTextCodec);
    input.readOnly = Boolean(field.readonly);
    input.title = hartTextCodec === "deviceId"
      ? "Identificador HART de três bytes"
      : "Bytes HART codificados; altere pares hexadecimais";
    if (!input.readOnly) {
      input.addEventListener("change", () => {
        const decoded = hartTextFromHex(input.value, hartTextCodec);
        if (decoded === undefined) { input.value = hartTextAsHex(field.value, hartTextCodec); return; }
        applyChange(decoded);
      });
    }
    row.append(caption, input);
    return row;
  }

  const fieldIsReadonly = field.kind === "readonly" || Boolean(field.readonly);
  if (field.kind === "number" && field.unit && !fieldIsReadonly) {
    // Seletor de múltiplo de unidade (pF/nF/µF/.../k/M/G) -- valor ARMAZENADO sempre em unidade base
    // (sem mudança nenhuma no schema/Core, `applyChange` continua recebendo o número em unidade
    // base); só a EXIBIÇÃO é escalada. Trocar o múltiplo RE-ESCALA o número mostrado mantendo o
    // valor absoluto (mesmo comportamento de `NumVal` real do SimulIDE), não multiplica o valor.
    const baseValue = typeof field.value === "number" ? field.value : Number(field.value) || 0;
    let currentFactor = defaultSiPrefixFactor(baseValue);

    const numberInput = document.createElement("input");
    numberInput.className = "property-sheet__field-input";
    numberInput.type = "number";
    numberInput.step = field.step !== undefined ? String(field.step) : "any";
    numberInput.value = String(baseValue / currentFactor);

    const multiplierSelect = document.createElement("select");
    multiplierSelect.className = "property-sheet__field-unit-select";
    for (const [factor, prefix] of SI_PREFIXES) {
      const optionEl = document.createElement("option");
      optionEl.value = String(factor);
      optionEl.textContent = `${prefix}${field.unit}`;
      optionEl.selected = factor === currentFactor;
      multiplierSelect.appendChild(optionEl);
    }
    multiplierSelect.addEventListener("change", () => {
      const displayed = Number(numberInput.value);
      const base = Number.isFinite(displayed) ? displayed * currentFactor : baseValue;
      currentFactor = Number(multiplierSelect.value);
      numberInput.value = String(base / currentFactor);
    });
    numberInput.addEventListener("change", () => {
      const displayed = Number(numberInput.value);
      applyChange(Number.isFinite(displayed) ? displayed * currentFactor : 0);
    });

    const unitGroup = document.createElement("div");
    unitGroup.className = "property-sheet__unit-group";
    unitGroup.append(numberInput, multiplierSelect);

    // "Mostrar no símbolo" por propriedade -- achado de auditoria de UI 2026-07-09: SimulIDE deixa
    // escolher QUAL propriedade aparece perto do símbolo quando há mais de uma candidata numérica;
    // LasecSimul só permitia a única marcada `showOnSymbol` no catálogo, fixa por typeId. Só faz
    // sentido mostrar o seletor quando há MAIS de 1 candidato -- com só 1, a pergunta "qual" não
    // existe. Rádio, não checkbox: só um rótulo de valor por componente (mesma limitação de sempre).
    const candidates = numericFieldCandidates(component);
    if (candidates.length > 1) {
      const radioLabel = document.createElement("label");
      radioLabel.className = "property-sheet__show-on-symbol";
      radioLabel.title = t("showValue");
      const radio = document.createElement("input");
      radio.type = "radio";
      radio.name = `show-on-symbol-${component.id}`;
      radio.checked = (findShowOnSymbolSchema(component)?.id ?? "") === field.key;
      radio.addEventListener("change", () => {
        component.valueLabelPropertyKey = field.key;
        component.showValue = true;
        send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateLabelVisibility", componentId: component.id, showId: Boolean(component.showId), showValue: true, showDialValue: component.showDialValue, valueLabelPropertyKey: field.key });
        persistState();
        render();
      });
      radioLabel.appendChild(radio);
      unitGroup.appendChild(radioLabel);
    }

    row.append(caption, unitGroup);
    return row;
  }

  const input = document.createElement("input");
  input.className = "property-sheet__field-input";
  input.type = field.kind === "number" ? "number" : "text";
  input.value = String(field.value);
  input.readOnly = fieldIsReadonly;
  if (field.kind === "number") {
    input.step = field.step !== undefined ? String(field.step) : "any";
    if (field.min !== undefined) input.min = String(field.min);
    if (field.max !== undefined) input.max = String(field.max);
  }
  if (!input.readOnly) {
    input.addEventListener("change", () => {
      let value: number | string = field.kind === "number" ? Number(input.value) : input.value;
      // `<input min/max>` só afeta as setas do spinner e o `:invalid` do CSS -- não impede o usuário
      // de digitar um valor fora do range e ele ser persistido do mesmo jeito (achado real
      // 2026-08-19: `Entradas` da AND aceitava 10 mesmo com `max:8` declarado). Clampa aqui quando
      // min/max estão declarados, pra QUALQUER propriedade numérica, não só a AND/OR.
      if (typeof value === "number" && Number.isFinite(value) && (field.min !== undefined || field.max !== undefined)) {
        value = clampNumber(value, field.min ?? -Infinity, field.max ?? Infinity);
      }
      applyChange(value);
    });
  }
  row.append(caption, input);
  return row;
}

function componentTypeLabel(component: WebviewComponentModel): string {
  return catalogEntryFor(component.typeId)?.label ?? component.typeId;
}

function renderPropertySheet(component: WebviewComponentModel, options: PropertySheetOptions = {}): HTMLElement {
  const shell = document.createElement("section");
  shell.className = "property-sheet";

  const titleBar = document.createElement("div");
  titleBar.className = "property-sheet__titlebar";
  const uid = document.createElement("div");
  uid.className = "property-sheet__uid";
  uid.textContent = options.titleText ?? `${t("uid")}: ${component.label}`;
  const closeButton = document.createElement("button");
  closeButton.type = "button";
  closeButton.className = "property-sheet__window-close";
  closeButton.textContent = "x";
  closeButton.addEventListener("click", () => options.onClose?.() ?? propertyDialog.close());
  titleBar.append(uid, closeButton);

  const toolbar = document.createElement("div");
  toolbar.className = "property-sheet__toolbar";
  const typeText = document.createElement("div");
  typeText.className = "property-sheet__type";
  typeText.textContent = `${t("type")}: ${componentTypeLabel(component)}`;
  const toolbarActions = document.createElement("div");
  toolbarActions.className = "property-sheet__actions";
  const catalogEntry = catalogEntryFor(component.typeId);
  const helpInfo = catalogEntry?.help;
  const helpButton = document.createElement("button");
  helpButton.type = "button";
  helpButton.className = "property-sheet__button";
  helpButton.textContent = t("help");
  helpButton.disabled = false;
  // Painel inline expansível (achado de auditoria de UI 2026-07-09, paridade com o painel de ajuda
  // do `PropDialog` real do SimulIDE) -- antes o botão só abria a URL externa direto (sem handler
  // NENHUM se o typeId só tinha `help.description`, sem `help.url` -- botão habilitado mas morto,
  // achado de brinde corrigido aqui). `help.file` (Markdown local) continua fora de escopo -- exige
  // I/O de arquivo (Webview não tem `fs`) e um parser Markdown->HTML sanitizado, feature maior
  // separada; `help.description` já é texto simples, seguro de mostrar via `textContent` puro.
  const helpPanel = document.createElement("div");
  helpPanel.className = "property-sheet__help-panel";
  helpPanel.hidden = true;
  if (helpInfo?.description) {
    const helpText = document.createElement("p");
    helpText.textContent = helpInfo.description;
    helpPanel.appendChild(helpText);
  }
  if (helpInfo?.url) {
    const helpLink = document.createElement("button");
    helpLink.type = "button";
    helpLink.className = "property-sheet__help-link";
    helpLink.textContent = helpInfo.url;
    helpLink.addEventListener("click", () => {
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenExternal", url: helpInfo.url! });
    });
    helpPanel.appendChild(helpLink);
  } else {
    const helpLink = document.createElement("button");
    helpLink.type = "button";
    helpLink.className = "property-sheet__help-link";
    helpLink.textContent = currentLocale() === "pt-BR" ? "Abrir referência do componente" : "Open component reference";
    helpLink.addEventListener("click", () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenExternal", url: helpCenterUrl(component.typeId) }));
    helpPanel.appendChild(helpLink);
  }
  helpButton.addEventListener("click", () => {
    helpPanel.hidden = !helpPanel.hidden;
  });
  const showLabel = document.createElement("label");
  showLabel.className = "property-sheet__show-toggle";
  const showText = document.createElement("span");
  showText.textContent = t("show");
  const showCheckbox = document.createElement("input");
  showCheckbox.type = "checkbox";
  showCheckbox.checked = Boolean(component.showId);
  showCheckbox.addEventListener("change", () => {
    component.showId = showCheckbox.checked;
    const showValue = component.showValue ?? Boolean(findShowOnSymbolSchema(component));
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateLabelVisibility", componentId: component.id, showId: component.showId, showValue, showDialValue: component.showDialValue });
    persistState();
    render();
    refreshOpenPropertyDialog();
  });
  showLabel.append(showText, showCheckbox);
  toolbarActions.append(helpButton);
  if (component.typeId.startsWith("protocol.hart.")) {
    const presentationButton = document.createElement("button");
    presentationButton.type = "button";
    presentationButton.className = "property-sheet__button";
    const presentation = hartPresentationFor(component);
    presentationButton.textContent = presentation === "human" ? "HEX" : "Human";
    presentationButton.title = presentation === "human"
      ? "Mostrar todos os códigos HART em hexadecimal"
      : "Mostrar os valores HART de forma legível";
    presentationButton.addEventListener("click", () => toggleHartPresentation(component));
    toolbarActions.append(presentationButton);
  }
  if (options.showVisibilityToggle !== false) toolbarActions.append(showLabel);
  // Rótulo de NOME (acima) e de VALOR (aqui) são independentes -- achado real (2026-07-18): o único
  // jeito de ligar `showValue` era o rádio "mostrar no símbolo" por propriedade (abaixo, dentro de
  // `renderPropertyField`), que só aparece com 2+ propriedades numéricas candidatas E só liga, nunca
  // desliga. Resistor/capacitor/indutor (1 candidata só) não tinham NENHUM controle -- `showValue`
  // ficava sempre implicitamente `true` (default de `effectiveShowValue`) sem jeito de desmarcar.
  // Este checkbox fecha a lacuna reusando o mesmo campo/mensagem/persistência de sempre, sem tocar
  // em `valueLabelPropertyKey` (preserva a escolha de QUAL propriedade quando há mais de uma).
  if (options.showVisibilityToggle !== false && componentHasToggleableValueLabel(component)) {
    const showValueLabel = document.createElement("label");
    showValueLabel.className = "property-sheet__show-toggle";
    const showValueText = document.createElement("span");
    showValueText.textContent = t("showValue");
    const showValueCheckbox = document.createElement("input");
    showValueCheckbox.type = "checkbox";
    showValueCheckbox.checked = effectiveShowValue(component);
    showValueCheckbox.addEventListener("change", () => {
      component.showValue = showValueCheckbox.checked;
      send({
        version: WEBVIEW_MESSAGE_VERSION,
        type: "requestUpdateLabelVisibility",
        componentId: component.id,
        showId: Boolean(component.showId),
        showValue: component.showValue,
        showDialValue: component.showDialValue,
        ...(component.valueLabelPropertyKey !== undefined ? { valueLabelPropertyKey: component.valueLabelPropertyKey } : {}),
      });
      persistState();
      render();
      refreshOpenPropertyDialog();
    });
    showValueLabel.append(showValueText, showValueCheckbox);
    toolbarActions.append(showValueLabel);
  }
  if (options.showVisibilityToggle !== false && componentHasDialLabel(component)) {
    const showDialLabel = document.createElement("label");
    showDialLabel.className = "property-sheet__show-toggle";
    const showDialText = document.createElement("span");
    showDialText.textContent = t("showDialValue");
    const showDialCheckbox = document.createElement("input");
    showDialCheckbox.type = "checkbox";
    showDialCheckbox.checked = component.showDialValue === true;
    showDialCheckbox.addEventListener("change", () => {
      component.showDialValue = showDialCheckbox.checked;
      send({
        version: WEBVIEW_MESSAGE_VERSION,
        type: "requestUpdateLabelVisibility",
        componentId: component.id,
        showId: Boolean(component.showId),
        showValue: component.showValue ?? Boolean(findShowOnSymbolSchema(component)),
        showDialValue: component.showDialValue,
        ...(component.valueLabelPropertyKey !== undefined ? { valueLabelPropertyKey: component.valueLabelPropertyKey } : {}),
      });
      persistState();
      render();
      refreshOpenPropertyDialog();
    });
    showDialLabel.append(showDialText, showDialCheckbox);
    toolbarActions.append(showDialLabel);
  }
  toolbar.append(typeText, toolbarActions);

  let titleRow: HTMLElement | undefined;
  if (options.allowTitleEdit !== false) {
    titleRow = document.createElement("label");
    titleRow.className = "property-sheet__title-row";
    const titleCaption = document.createElement("span");
    titleCaption.textContent = t("title");
    const titleInput = document.createElement("input");
    titleInput.type = "text";
    titleInput.value = component.label;
    titleInput.addEventListener("change", () => {
      component.label = titleInput.value.trim() || component.label;
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRenameComponent", componentId: component.id, label: component.label });
      if (component.typeId === SYMBOL_PIN_TYPE_ID) regenerateCurrentGenericSymbol();
      persistState();
      render();
      refreshOpenPropertyDialog();
    });
    titleRow.append(titleCaption, titleInput);
  }

  const usesSchema = Boolean(catalogEntryFor(component.typeId)?.propertySchema?.length);
  const groups = groupFields(resolvePropertyFields(component));
  // One shared inspector engine for every component.  Groups are sections in
  // one scrollable sheet, not navigation tabs: the user can see and expand
  // Communication, HART, Serial, or any device-specific group in one place.
  const orderedGroupNames = usesSchema ? [...groups.keys()] : [...new Set([t("principal"), ...groups.keys()])];
  const sections = document.createElement("div");
  sections.className = "property-sheet__sections";
  for (const groupName of orderedGroupNames) {
    const fields = groups.get(groupName) ?? [];
    if (fields.length === 0 && !propertyDialogShowAll) continue;
    const section = document.createElement("details");
    section.className = "property-sheet__section";
    section.open = true;
    const summary = document.createElement("summary");
    summary.textContent = groupName;
    const fieldset = document.createElement("fieldset");
    fieldset.className = "property-sheet__group";
    if (fields.length === 0) {
      const empty = document.createElement("p");
      empty.className = "property-sheet__empty";
      empty.textContent = t("noProperties");
      fieldset.appendChild(empty);
    } else for (const field of fields) fieldset.appendChild(renderPropertyField(component, field, options));
    section.append(summary, fieldset);
    sections.appendChild(section);
  }
  shell.append(titleBar, toolbar, helpPanel);
  if (titleRow) shell.append(titleRow);
  shell.append(sections);
  if (component.typeId === "digital.generic_fpga") {
    const fpgaPanel = document.createElement("fieldset");
    fpgaPanel.className = "property-sheet__group";
    const legend = document.createElement("legend");
    legend.textContent = "FPGA / GHDL";
    const summary = document.createElement("p");
    summary.textContent = component.fpga
      ? `${t("fpgaTop")}: ${component.fpga.top} · ${t("fpgaStandard")}: ${component.fpga.standard} · ${t("fpgaSources")}: ${component.fpga.sources.map((source) => source.split(/[\\/]/).pop()).join(", ")}`
      : t("fpgaUnconfigured");
    const actions = document.createElement("div");
    actions.className = "property-sheet__actions";
    const addAction = (label: string, onClick: () => void): void => {
      const action = document.createElement("button");
      action.type = "button";
      action.className = "property-sheet__button";
      action.textContent = label;
      action.addEventListener("click", onClick);
      actions.appendChild(action);
    };
    if (component.fpga) {
      addAction(t("fpgaOpenSource"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestOpenFpgaSource", componentId: component.id }));
      addAction(t("fpgaConfigure"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestConfigureFpga", componentId: component.id }));
      addAction(t("fpgaAnalyzeVhdl"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestReanalyzeFpga", componentId: component.id }));
      addAction(t("fpgaRun"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRunFpga", componentId: component.id }));
      addAction(t("fpgaStop"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestStopFpga", componentId: component.id }));
      addAction(t("fpgaRestart"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestRestartFpga", componentId: component.id }));
      addAction(t("fpgaShowLogs"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestShowFpgaLogs", componentId: component.id }));
    } else {
      addAction(t("fpgaLoadCode"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestConfigureFpga", componentId: component.id }));
    }
    addAction(t("fpgaConfigureGhdl"), () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestConfigureGhdl" }));
    fpgaPanel.append(legend, summary, actions);
    shell.append(fpgaPanel);
  }
  if (component.typeId === "peripherals.lasecplot") {
    const action = document.createElement("button");
    action.type = "button";
    action.className = "property-sheet__button";
    const wasOpen = lasecPlotRuntime.get(component.id)?.opened === true;
    action.textContent = wasOpen ? "Fechar" : "Abrir";
    const status = document.createElement("span");
    const runtime = lasecPlotRuntime.get(component.id);
    status.textContent = runtime?.error ? `⚠ Erro — ${runtime.error}` : runtime?.opened
      ? runtime.clients > 0 ? `● ${runtime.clients} cliente(s) conectado(s)` : "● Aberto — aguardando cliente"
      : "○ Fechado";
    action.addEventListener("click", () => {
      // Feedback IMEDIATO (achado 2026-07-18: usuário via "nada acontecer" ao clicar) -- não espera
      // o roundtrip host/Core pra mostrar que o clique foi registrado; `refreshOpenPropertyDialog`
      // reconstrói este painel do zero assim que `lasecPlotStatus` responder (sucesso OU erro),
      // substituindo este estado transitório pelo real. Se ficar preso em "Abrindo…"/"Fechando…" sem
      // nunca voltar, o roundtrip travou antes de responder -- ver canal "LasecSimul: Simulação"
      // (comando "LasecSimul: List LasecPlot Endpoints" mostra o estado real do broker).
      action.disabled = true;
      action.textContent = wasOpen ? "Fechando…" : "Abrindo…";
      status.textContent = "…";
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestToggleLasecPlot", componentId: component.id });
    });
    const row = document.createElement("div"); row.className = "property-sheet__actions"; row.append(action, status); shell.append(row);
  }
  if (component.typeId === "peripherals.serialterm") {
    const action = document.createElement("button"); action.type = "button"; action.className = "property-sheet__button";
    action.textContent = serialTerminalRuntime.get(component.id)?.opened ? "Fechar terminal" : "Abrir terminal";
    action.addEventListener("click", () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestToggleSerialTerminal", componentId: component.id }));
    const row = document.createElement("div"); row.className = "property-sheet__actions"; row.append(action); shell.append(row);
  }
  if (component.typeId === "peripherals.serialport" || component.typeId === "protocol.hart.modem") {
    const runtime = serialPortRuntime.get(component.id);
    const action = document.createElement("button"); action.type = "button"; action.className = "property-sheet__button";
    action.textContent = runtime?.opened ? "Fechar porta" : "Abrir porta";
    action.disabled = simulationStatus === "stopped";
    action.addEventListener("click", () => send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestToggleSerialPort", componentId: component.id }));
    const status = document.createElement("span");
    status.textContent = runtime?.error ? `⚠ Erro — ${runtime.error}` : runtime?.opened ? "● Porta aberta" : runtime?.online ? "○ Porta fechada" : "○ Inicie a simulação";
    const row = document.createElement("div"); row.className = "property-sheet__actions"; row.append(action, status); shell.append(row);
  }
  return shell;
}

/** Rótulo dos campos genéricos (`source: "instance"`, ver `batchProperties.ts`) -- só existem aqui
 * (nunca em `properties[key]`), então nunca vêm de `propertySchema`/i18n do catálogo; reaproveita as
 * chaves de tradução já existentes pra flip (mesmo texto do menu de contexto) e adiciona só as novas
 * (X/Y/Rotação/Bloqueado/Oculto). */
function genericFieldLabel(key: string): string {
  switch (key) {
    case "x": return t("genericFieldX");
    case "y": return t("genericFieldY");
    case "rotation": return t("genericFieldRotation");
    case "flipH": return t("flipHorizontal");
    case "flipV": return t("flipVertical");
    case "locked": return t("genericFieldLocked");
    case "hiddenByUser": return t("genericFieldHidden");
    default: return key;
  }
}

/** Widget de UM campo compartilhado no diálogo de edição em lote -- variante simplificada de
 * `renderPropertyField` (mesmas classes CSS, mesmo `kind`), sem os 2 recursos que só fazem sentido
 * pra UM componente por vez (seletor de múltiplo de unidade SI, rádio "mostrar no símbolo" -- aqui
 * `number` é sempre um input plano). `boolean` usa `indeterminate` nativo pro estado misto; `select`
 * ganha uma opção sintética "(vários valores)"; `number`/`text`/`color` mostram vazio/placeholder
 * quando misto, mas só aplicam de fato se o usuário REALMENTE tocou o campo (`userEdited` -- `<input
 * type=color>` nunca fica vazio de verdade, então "valor vazio == intocado" não é confiável pra ele;
 * o mesmo rastreamento explícito cobre todos os kinds sem precisar de um caso especial só pra cor,
 * ver rule 9 do pedido original). Cada edição chama `applyBatchChange` -- rule 4/6: aplica no
 * `change` (não em cada tecla), rule 7: `applyBatchChange` já re-renderiza o diálogo depois. */
function renderBatchPropertyField(components: WebviewComponentModel[], field: SharedPropertyField): HTMLElement {
  const label = field.source === "instance" ? genericFieldLabel(field.key) : field.label;

  if (field.kind === "boolean") {
    const row = document.createElement("label");
    row.className = "property-sheet__check-row";
    const input = document.createElement("input");
    input.type = "checkbox";
    if (field.value.state === "common") input.checked = field.value.value === true;
    else input.indeterminate = true;
    input.addEventListener("change", () => applyBatchChange(components, field, input.checked));
    const text = document.createElement("span");
    text.textContent = label;
    row.append(input, text);
    return row;
  }

  const row = document.createElement("label");
  row.className = "property-sheet__field-row";
  const caption = document.createElement("span");
  caption.className = "property-sheet__field-label";
  caption.textContent = `${label}:`;

  if (field.kind === "select") {
    const select = document.createElement("select");
    select.className = "property-sheet__field-input";
    if (field.value.state === "mixed") {
      const mixedOption = document.createElement("option");
      mixedOption.value = "";
      mixedOption.textContent = t("mixedValuePlaceholder");
      mixedOption.selected = true;
      select.appendChild(mixedOption);
    }
    for (const option of field.options ?? []) {
      const optionEl = document.createElement("option");
      optionEl.value = option.value;
      optionEl.textContent = option.label;
      optionEl.selected = field.value.state === "common" && option.value === String(field.value.value);
      select.appendChild(optionEl);
    }
    select.addEventListener("change", () => {
      if (select.value === "") return; // ainda na opção sintética de "misto" -- usuário não escolheu nada de verdade
      const isNumeric = [...field.perComponent.values()].every((ownField) => typeof ownField.value === "number");
      applyBatchChange(components, field, isNumeric ? Number(select.value) : select.value);
    });
    row.append(caption, select);
    return row;
  }

  const input = document.createElement("input");
  input.className = "property-sheet__field-input";
  input.type = field.kind === "number" ? "number" : field.kind === "color" ? "color" : "text";
  if (field.value.state === "common") {
    input.value = String(field.value.value);
  } else {
    input.value = field.kind === "color" ? "#000000" : "";
    if (field.kind !== "color") input.placeholder = t("mixedValuePlaceholder");
  }
  if (field.kind === "number") {
    if (field.step !== undefined) input.step = String(field.step);
    if (field.min !== undefined) input.min = String(field.min);
    if (field.max !== undefined) input.max = String(field.max);
  }
  let userEdited = false;
  input.addEventListener("input", () => { userEdited = true; });
  input.addEventListener("change", () => {
    if (field.value.state === "mixed" && !userEdited) return;
    const value = field.kind === "number" ? Number(input.value) : input.value;
    applyBatchChange(components, field, value);
  });
  row.append(caption, input);
  return row;
}

/** Diálogo de Propriedades pra N (>1) componentes selecionados (rule 1-9). Campos genéricos
 * (`computeGenericInstanceFields`) sempre aparecem primeiro (disponíveis pra qualquer typeId);
 * campos específicos por typeId (`computeSharedPropertyFields`, reaproveitando `resolvePropertyFields`
 * -- mesma resolução de schema/inferência de sempre, nunca duplicada) só aparecem quando TODOS os
 * componentes selecionados os têm, com o MESMO `kind`. Mesmas classes CSS de `renderPropertySheet`
 * (sem tabs -- lote não tem grupos ricos o bastante pra justificar, um `<fieldset>` por grupo já
 * basta). */
function renderBatchPropertySheet(components: WebviewComponentModel[]): HTMLElement {
  const shell = document.createElement("section");
  shell.className = "property-sheet";

  const titleBar = document.createElement("div");
  titleBar.className = "property-sheet__titlebar";
  const uid = document.createElement("div");
  uid.className = "property-sheet__uid";
  uid.textContent = `${components.length} ${t("componentsSelected")}`;
  const closeButton = document.createElement("button");
  closeButton.type = "button";
  closeButton.className = "property-sheet__window-close";
  closeButton.textContent = "x";
  closeButton.addEventListener("click", () => propertyDialog.close());
  titleBar.append(uid, closeButton);

  const toolbar = document.createElement("div");
  toolbar.className = "property-sheet__toolbar";
  const typeText = document.createElement("div");
  typeText.className = "property-sheet__type";
  const typeIds = new Set(components.map((component) => component.typeId));
  typeText.textContent = typeIds.size === 1
    ? `${t("type")}: ${componentTypeLabel(components[0]!)}`
    : `${t("type")}: ${typeIds.size} ${t("multipleTypesLabel")}`;
  toolbar.append(typeText);

  const errorBanner = document.createElement("p");
  errorBanner.className = "property-sheet__batch-error";
  if (activeBatchPropertyError) {
    errorBanner.textContent = activeBatchPropertyError;
  } else {
    errorBanner.hidden = true;
  }

  const genericFields = computeGenericInstanceFields(components);
  const sharedFields = computeSharedPropertyFields(components, resolvePropertyFields);
  const allFields = [...genericFields, ...sharedFields];

  const groups = new Map<string, SharedPropertyField[]>();
  for (const field of allFields) {
    const list = groups.get(field.group) ?? [];
    list.push(field);
    groups.set(field.group, list);
  }

  const pages = document.createElement("div");
  pages.className = "property-sheet__pages";
  if (allFields.length === 0) {
    const empty = document.createElement("p");
    empty.className = "property-sheet__empty";
    empty.textContent = t("batchNoSharedFields");
    pages.appendChild(empty);
  } else {
    for (const [groupName, fields] of groups) {
      const fieldset = document.createElement("fieldset");
      fieldset.className = "property-sheet__group";
      const legend = document.createElement("legend");
      legend.textContent = groupName === "generic" ? t("genericFieldGroup") : groupName;
      fieldset.appendChild(legend);
      for (const field of fields) fieldset.appendChild(renderBatchPropertyField(components, field));
      pages.appendChild(fieldset);
    }
  }

  shell.append(titleBar, toolbar, errorBanner, pages);
  return shell;
}

/** Aplica `value` de `field` a TODOS os `components` de uma vez (rule 4/6): valida contra o campo
 * PRÓPRIO de cada componente primeiro (`planBatchPropertyChange`, tudo ou nada -- rule 10/11); se
 * `ok:false`, mostra o erro inline (sem toast genérico na Webview, ver `activeBatchPropertyError`) e
 * NÃO toca em nada. Se `ok:true`, aplica cada patch diretamente no `state.components` VIVO -- campo
 * `source:"instance"` muta o campo top-level direto (mesmo estilo de `moveSelectedComponentsByArrow`,
 * sem verbo IPC -- a sincronização `"projectChanged"` genérica já persiste/reconcilia esses campos,
 * mesma prova usada hoje por `flipH`/`showId`); campo `source:"properties"` muta
 * `component.properties[key]` E manda `requestUpdateProperty` (verbo já existente, reaproveitado em
 * loop -- mesmo princípio de `deleteSelectedItems`, nunca um verbo em lote novo) pra rodar
 * `affectsPinCount`/renomeação de túnel no host igual a uma edição de 1 componente só. `persistState()`
 * roda UMA vez no final -- vira 1 único passo de Undo/Redo pro lote inteiro (rule 6), mesmo mecanismo
 * de diff-de-conteúdo já usado por qualquer edição de propriedade hoje. */
function applyBatchChange(components: WebviewComponentModel[], field: SharedPropertyField, value: string | number | boolean): void {
  const plan = planBatchPropertyChange(components, field, value);
  if (!plan.ok) {
    activeBatchPropertyError = t("batchApplyRejected");
    renderBatchDialogContents(components);
    return;
  }
  activeBatchPropertyError = undefined;

  const patchesByComponentId = new Map<string, BatchPropertyPatch>(plan.patches.map((patch) => [patch.componentId, patch]));
  for (const component of activeSceneComponents()) {
    const patch = patchesByComponentId.get(component.id);
    if (!patch) continue;
    if (patch.source === "instance") {
      applyGenericInstanceFieldPatch(component, patch.key, patch.value);
    } else {
      component.properties[patch.key] = patch.value;
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: patch.key, value: patch.value });
    }
  }
  persistState();
  render();
  refreshOpenPropertyDialog();
}

/** Escreve um patch `source:"instance"` no campo TOP-LEVEL correspondente -- `key` já vem restrito
 * aos 7 campos declarados em `GENERIC_INSTANCE_FIELD_SPECS` (`batchProperties.ts`), então o `switch`
 * cobre todo caso possível sem precisar de um cast genérico (`Record<string,unknown>`) pro
 * `WebviewComponentModel` inteiro. */
function applyGenericInstanceFieldPatch(component: WebviewComponentModel, key: string, value: string | number | boolean): void {
  switch (key) {
    case "x":
      if (typeof value === "number") component.x = value;
      return;
    case "y":
      if (typeof value === "number") component.y = value;
      return;
    case "rotation": {
      const rotation = Number(value);
      if (rotation === 0 || rotation === 90 || rotation === 180 || rotation === 270) component.rotation = rotation;
      return;
    }
    case "flipH":
      if (typeof value === "boolean") component.flipH = value;
      return;
    case "flipV":
      if (typeof value === "boolean") component.flipV = value;
      return;
    case "locked":
      if (typeof value === "boolean") component.locked = value;
      return;
    case "hiddenByUser":
      if (typeof value === "boolean") component.hiddenByUser = value;
      return;
  }
}

window.addEventListener("message", (event: MessageEvent<HostToWebviewMessage>) => {
  const message = event.data;
  if (!message || message.version !== WEBVIEW_MESSAGE_VERSION) return;

  if (message.type === "pidDialogOpen") {
    showPidDialog(message.componentId, message.html);
    return;
  }
  if (message.type === "pidDialogSeries") {
    pidDialogIframe?.contentWindow?.postMessage({ type: "pidSeries", reset: message.reset, t: message.t, pv: message.pv, sp: message.sp, mv: message.mv }, "*");
  }
  if (message.type === "pidDialogSnapshot") {
    pidDialogIframe?.contentWindow?.postMessage({ type: "pidSnapshot", values: message.values, dt: message.dt }, "*");
    return;
  }

  if (message.type === "init" || message.type === "syncState") {
    // `syncState` é como o Host confirma mutações que NUNCA passam por `state` local antes (ex:
    // `deleteSelectedItems` só manda `requestRemoveComponent`/`Wire` -- sem este registro aqui,
    // apagar um componente/fio no circuito principal nunca viraria undoable). `"init"` (1ª carga)
    // nunca deveria virar uma entrada de undo -- reseta o histórico pro estado recém-carregado em
    // vez de registrar transição.
    if (message.type === "syncState") {
      recordUndoTransition(undoContentKey(message.project), () => snapshotOfProjectState(message.project));
    }
    const previousSubcircuitEditingContext = state.subcircuitEditingContext;
    const localPendingConnection = state.pendingConnection;
    // Zoom por scroll ainda não persistido: o viewport do Host é de ANTES do gesto -- aceitá-lo
    // faria a imagem pular de volta e o próximo `wheel` ancorar no ponto errado. Só vale dentro da
    // MESMA sessão; `"init"`/troca de sessão trazem uma cena nova, com o viewport dela.
    const keepLocalViewport = message.type === "syncState" && viewportPersistTimer !== undefined &&
      previousSubcircuitEditingContext?.sourceId === message.project.subcircuitEditingContext?.sourceId;
    state = keepLocalViewport ? { ...message.project, viewport: state.viewport } : message.project;
    hmiSceneCache = undefined;
    if (subcircuitEditorMode === "hmi" && !state.hmiApplication?.pages.length) {
      subcircuitEditorMode = "circuit";
      hmiPresentationMode = false;
    }
    // Sempre volta pra Subcircuito ao entrar/sair/trocar de sessão de edição (pedido original: "sempre
    // começa em Subcircuito") -- nunca reseta à toa em cada `syncState` de dentro da MESMA sessão (ex:
    // reconciliação de revisão de topologia, `requestConnectEndpoints`), senão editar em Modo Símbolo
    // seria interrompido por qualquer resync incidental.
    if (message.type === "init" || previousSubcircuitEditingContext?.sourceId !== state.subcircuitEditingContext?.sourceId) {
      subcircuitEditorMode = "circuit";
      hmiPresentationMode = false;
    }
    if (visualRole) {
      subcircuitEditorMode = "hmi";
      lastSentVisualDocumentKey = state.hmiApplication ? JSON.stringify(state.hmiApplication) : undefined;
      if (message.type === "init") {
        visualStats.initBytes = JSON.stringify(message.project).length;
        visualStats.boot.init = performance.now();
      }
    }
    syncPackageRegistry(state.catalog);
    // O fio em desenho é estado só da Webview (o Host nunca o conhece): uma ressincronização dentro
    // da mesma sessão não o derruba, desde que a origem dele ainda exista.
    if (message.type === "syncState" && localPendingConnection && !state.pendingConnection &&
        previousSubcircuitEditingContext?.sourceId === state.subcircuitEditingContext?.sourceId) {
      state.pendingConnection = localPendingConnection;
      if (!pendingConnectionPosition()) state.pendingConnection = undefined;
    }
    pendingWireDockIndex = undefined; // posições de pino podem ter mudado
    if (!state.pendingConnection) {
      wireDraft = undefined;
      pendingWireDockTarget = undefined;
      pendingWireWireTarget = undefined;
    }
    if (message.type === "init") resetUndoHistory(mainUndoHistory);
    storeWebviewState();
    render();
    refreshOpenPropertyDialog();
  }

  // PC-1/EX-7: versão incremental de "syncState" -- `patch` só tem os campos de `WebviewProjectState`
  // que mudaram desde o último sync (ver `extension.ts::computeProjectStatePatch`), nunca substitui
  // `state` por inteiro (campo ausente == sem mudança, não "esvaziar"). Mesmo pós-processamento do
  // handler de "syncState" acima, exceto `resetUndoHistory` (nunca é um "1º load") -- COM UMA
  // EXCEÇÃO, ver `enteringOrLeavingSubcircuitSession` abaixo. `syncPackageRegistry` só roda quando
  // `catalog` de fato veio no patch -- reduz ainda mais o retrabalho quando só posição/propriedade de
  // componente mudou.
  if (message.type === "syncStatePatch") {
    // `pendingConnection: null` é o sentinela de "limpar" (ver `extension.ts::computeProjectStatePatch`
    // -- `undefined` não sobrevive a um JSON.stringify, a chave some sem deixar rastro) -- convertido
    // de volta pra `undefined` aqui, único jeito de `WebviewProjectState` continuar tipado certo.
    if (subcircuitEditorMode === "hmi") commitHmiSceneToPage();
    const merged: WebviewProjectState = {
      ...state,
      ...message.patch,
      hmiApplication: message.patch.hmiApplication === null ? undefined : message.patch.hmiApplication ?? state.hmiApplication,
      pendingConnection: message.patch.pendingConnection === null ? undefined : message.patch.pendingConnection ?? state.pendingConnection,
      subcircuitEditingContext: message.patch.subcircuitEditingContext === null ? undefined : message.patch.subcircuitEditingContext ?? state.subcircuitEditingContext,
      symbolCanvas: message.patch.symbolCanvas === null ? undefined : message.patch.symbolCanvas ?? state.symbolCanvas,
      iconCanvas: message.patch.iconCanvas === null ? undefined : message.patch.iconCanvas ?? state.iconCanvas,
    };
    // `openSubcircuitForEditingCommand`/`closeSubcircuitEditorCommand` (`extension.ts`) trocam
    // `components`/`wires` por um circuito INTERNO completamente diferente via `syncStatePatch` (não
    // `"init"`, que é só pra 1ª carga do painel) -- sem este caso especial, `recordUndoTransition`
    // empilharia essa troca de contexto como se fosse uma edição normal, e um Ctrl+Z dentro da sessão
    // pularia de volta pro circuito de FORA (mesma pilha única, ver seção 17.3 do spec) com
    // `subcircuitEditingContext` ainda apontando pra dentro -- tela mostrando um circuito, faixa
    // dizendo outro, e o próximo "Voltar ao Circuito Principal" salvaria o conteúdo ERRADO no
    // arquivo.
    //
    // **Bug real corrigido**: a checagem original era `"subcircuitEditingContext" in message.patch`
    // (chave PRESENTE, nunca comparava o VALOR) -- qualquer patch incremental que por algum motivo
    // reincluísse `subcircuitEditingContext` com o MESMO `sourceId` de sempre (ex: editar o texto de
    // um `symbol.pin`/`graphics.text` dentro do Modo Símbolo, achado real testando esta sessão) já
    // bastava pra disparar "entrando/saindo" -- resetava `subcircuitEditorMode` pra `"circuit"` (a
    // ComboBox pulava de volta sozinha pro Modo Subcircuito) E `resetUndoHistory` (desfazer parava de
    // funcionar) a CADA edição, nunca só ao entrar/sair de verdade. Comparar o `sourceId` de fato
    // (antes vs. depois do merge) distingue "sessão realmente trocou" de "o campo só veio de novo no
    // patch com o mesmo conteúdo".
    const previousSubcircuitSourceId = state.subcircuitEditingContext?.sourceId;
    const previousSubcircuitDepth = editingDepth(state.subcircuitEditingContext);
    const enteringOrLeavingSubcircuitSession = previousSubcircuitSourceId !== merged.subcircuitEditingContext?.sourceId;
    // Mesmo motivo do `keepLocalViewport` do handler de "syncState" acima.
    if (viewportPersistTimer !== undefined && !enteringOrLeavingSubcircuitSession) merged.viewport = state.viewport;
    if (!enteringOrLeavingSubcircuitSession) recordUndoTransition(undoContentKey(merged), () => snapshotOfProjectState(merged));
    state = merged;
    if ("components" in message.patch || "hmiApplication" in message.patch || enteringOrLeavingSubcircuitSession) hmiSceneCache = undefined;
    if (subcircuitEditorMode === "hmi" && !state.hmiApplication?.pages.length) {
      subcircuitEditorMode = "circuit";
      hmiPresentationMode = false;
    }
    // Mesmo motivo do handler de "init"/"syncState" acima: sempre volta pra Subcircuito ao
    // entrar/sair da sessão, nunca num patch incremental dentro da MESMA sessão.
    if (enteringOrLeavingSubcircuitSession) {
      subcircuitEditorMode = "circuit";
      hmiPresentationMode = false;
    }
    if (visualRole) {
      subcircuitEditorMode = "hmi";
      if ("hmiApplication" in message.patch && state.hmiApplication) lastSentVisualDocumentKey = JSON.stringify(state.hmiApplication);
    }
    if (enteringOrLeavingSubcircuitSession) switchUndoHistoryLevel(previousSubcircuitDepth, editingDepth(merged.subcircuitEditingContext));
    // Ao SAIR de uma sessão de "Abrir Subcircuito" de volta pro circuito principal, o overlay de
    // Modo Placa (`renderBoardOverlaysFor`) de QUALQUER instância deste subcircuito no circuito de
    // fora precisa refletir o que acabou de ser salvo -- mas `ensureBoardOverlayData` só busca uma
    // vez por `componentId` e nunca mais (cache pra sempre, ver comentário lá), então sem limpar
    // aqui o overlay continuava mostrando a posição/exposição ANTIGA (de antes de abrir a sessão)
    // até a Webview inteira recarregar -- achado real relatado (posição arrastada em Modo Símbolo
    // "não mudou" no circuito principal). Só ao SAIR (não ao entrar) -- entrar não tem overlay
    // nenhum pra invalidar ainda.
    if (enteringOrLeavingSubcircuitSession && !merged.subcircuitEditingContext) boardOverlayDataByComponentId.clear();
    if (message.patch.catalog) syncPackageRegistry(state.catalog);
    pendingWireDockIndex = undefined; // posições de pino podem ter mudado
    if (state.pendingConnection && !pendingConnectionPosition()) state.pendingConnection = undefined;
    if (!state.pendingConnection) {
      wireDraft = undefined;
      pendingWireDockTarget = undefined;
      pendingWireWireTarget = undefined;
    }
    storeWebviewState();
    // `syncStatePatch` é o eco de QUALQUER `requestUpdateProperty`/`projectChanged` que a própria
    // Webview acabou de mandar (ver `persistState`) -- um arrasto contínuo (dial/joystick/touchpad)
    // dispara isso a cada `pointermove`. `render()` incondicional aqui reconstruiria o DOM do
    // componente NO MEIO do gesto (mesmo risco de `componentReadout`/`boardOverlayReadouts`, que já
    // usam este mesmo guard), fazendo o valor visivelmente avançar-e-recuar ("vai e volta", bug
    // relatado 2026-07-18) sempre que o eco chegasse atrasado/fora de ordem. `state` já foi mesclado
    // acima -- só adia o repaint até o solte do mouse, que já chama `render()` no fim do gesto.
    if (!isInteractiveGestureInProgress()) render();
    refreshOpenPropertyDialog();
    // Ao ENTRAR numa sessão de "Abrir Subcircuito" (nunca ao sair, que já volta pro viewport
    // estabelecido do circuito de fora) -- mesmo pedido de auto-enquadrar do combobox de modo, ver
    // `setSubcircuitEditorMode`. A sessão sempre começa em Modo Subcircuito (linha acima), então isto
    // enquadra o circuito interno logo na abertura.
    if (enteringOrLeavingSubcircuitSession && merged.subcircuitEditingContext) zoomToFitAllDeferred();
    // "Editar Painel": a sessão abre direto na cena do Painel (símbolo do sistema).
    if (enteringOrLeavingSubcircuitSession && merged.subcircuitEditingContext?.initialMode === "symbol") setSubcircuitEditorMode("symbol");
  }

  // Número de revisão novo depois de um `"projectChanged"` nosso que mexeu na topologia. É só o
  // contador: o conteúdo já é o que está em `state` (ver `extension.ts`, caso "projectChanged").
  if (message.type === "topologyRevision") {
    state.topology.revision = message.revision;
    return;
  }

  if (message.type === "visualState") {
    applyVisualState(message.session, message.window, message.history);
    return;
  }

  if (message.type === "visualClipboard") {
    if (message.catalogEntries) mergeCatalogEntries(message.catalogEntries);
    sharedVisualClipboard = { at: message.at, components: message.components, ...(message.faceplateInstanceId ? { faceplateInstanceId: message.faceplateInstanceId } : {}) };
    return;
  }

  if (message.type === "plantSeries") {
    plantFeedFor(message.componentId).buffer.ingest(message.delta);
    schedulePlantRepaint(message.componentId);
    return;
  }

  if (message.type === "plantParameters") {
    const feed = plantFeedFor(message.componentId);
    feed.parameters = message.values;
    feed.error = message.error;
    // A planta confirmou: os sliders soltos voltam a mostrar o valor dela.
    for (const component of activeSceneComponents()) {
      if (component.id !== activePlantDrag && plantComponentIdOf(component) === message.componentId) plantParameterDrag.delete(component.id);
    }
    schedulePlantRepaint(message.componentId);
    return;
  }

  if (message.type === "plantParameterRejected") {
    for (const component of activeSceneComponents()) {
      if (plantComponentIdOf(component) !== message.componentId || component.properties.parameterId !== message.parameterId) continue;
      plantParameterErrors.set(component.id, { reason: message.reason, until: Date.now() + 4000 });
      plantParameterDrag.delete(component.id);
    }
    schedulePlantRepaint(message.componentId);
    setTimeout(() => schedulePlantRepaint(message.componentId), 4100);
    return;
  }

  if (message.type === "labEmbedBundle") {
    labBundle = { script: message.script, style: message.style };
    render();
    return;
  }

  if (message.type === "labEmbedMessage") {
    mathEmbeds.get(message.elementId)?.iframe.contentWindow?.postMessage(message.message, "*");
    return;
  }

  if (message.type === "screenStates") {
    screenStatesById = message.states;
    for (const component of state.components) {
      if (component.typeId !== HMI_SCREEN_TYPE_ID) continue;
      const element = componentElementsById.get(component.id);
      if (element) updateComponentElement(element, component);
    }
    return;
  }

  if (message.type === "beginComponentPlacement") {
    if (message.catalogEntries) mergeCatalogEntries(message.catalogEntries);
    enterPlacementMode(message.typeId);
  }

  if (message.type === "insertIdentifiedModel") {
    const component = makeComponentFromTypeId(message.typeId);
    component.label = message.label;
    component.properties = { ...component.properties, ...message.properties };
    recordUndoSnapshotIfChanged();
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestInsertItems", scope: "schematic", components: [component], wires: [] });
  }

  if (message.type === "selectComponent") {
    state.selectedComponentIds = message.componentId ? [message.componentId] : [];
    state.selectedWireIds = [];
    if (!isInteractiveGestureInProgress()) render();
  }
  if (message.type === "inspectorUpdateProperty") {
    send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: message.componentId, name: message.name, value: message.value });
  }

  if (message.type === "componentReadout") {
    const previousReadoutIds = new Set(Object.keys(readoutsByComponentId));
    const transportStatusChanged = readoutTransportStatus !== (message.transportStatus ?? "connected");
    readoutsByComponentId = message.readoutsByComponentId;
    readoutTransportStatus = message.transportStatus ?? "connected";
    readoutSampleTimestampNs = message.sampleTimestampNs;
    if (readoutTransportStatus === "connected") telemetryLastFrameReceivedAtMs = Date.now();
    updateTelemetryStaleness();
    const changedReadoutIds = new Set([...previousReadoutIds, ...Object.keys(message.readoutsByComponentId)]);
    updateReadoutHistories(message.readoutsByComponentId);
    recordMathTrendSamples();
    // `render()` reconstrói o DOM inteiro -- chamado SEM CONDIÇÃO a cada poll de telemetria (~50 ms com o padrão de 20 Hz
    // durante a simulação) destruiria um arrasto em andamento (ver doc de
    // `isInteractiveGestureInProgress`). Os dados (`readoutsByComponentId`) já ficaram atualizados
    // acima; só a TELA fica momentaneamente atrasada até o usuário soltar o mouse (que já atualiza).
    // Com um arrasto em curso, o solte do mouse já redesenha tudo (ver `isInteractiveGestureInProgress`).
    if (!isInteractiveGestureInProgress()) {
      for (const id of changedReadoutIds) deferredTelemetryRepaint.readoutIds.add(id);
      deferredTelemetryRepaint.readoutTransportChanged ||= transportStatusChanged;
      deferredTelemetryRepaint.readouts = true;
      scheduleTelemetryRepaint();
    }
    if (activePropertyDialogNeedsReadoutRefresh()) refreshOpenPropertyDialog();
  }

  if (message.type === "componentVisualState") {
    const previousVisualStates = visualStatesByComponentId;
    const changedComponentIds = new Set(
      new Set([...Object.keys(previousVisualStates), ...Object.keys(message.statesByComponentId)])
        .values()
    );
    for (const componentId of [...changedComponentIds]) {
      if (previousVisualStates[componentId] === message.statesByComponentId[componentId]) changedComponentIds.delete(componentId);
    }
    visualStatesByComponentId = message.statesByComponentId;
    // Mesmo backpressure dos instrumentos: troca somente os símbolos afetados, preservando drag,
    // seleção, inputs e popups em vez de reconstruir o canvas inteiro a cada framebuffer.
    if (changedComponentIds.size > 0 && !isInteractiveGestureInProgress()) {
      for (const id of changedComponentIds) deferredTelemetryRepaint.visualStateIds.add(id);
      scheduleTelemetryRepaint();
    }
  }

  if (message.type === "instrumentHistory") {
    // Mesmo histórico e mesma profundidade da janela "Expande" (ver `scopeMirror.ts`): a tela
    // pequena é aquela tela, só menor. Deltas entram sem repetir amostra.
    if (message.oscope) {
      const previous = realScopeHistoryByComponentId.get(message.componentId);
      realScopeHistoryByComponentId.set(message.componentId, mergeScopeHistory(previous, message.oscope.channels, Boolean(message.append)));
    }
    if (message.logic) realLogicHistoryByComponentId.set(message.componentId, message.logic);
    refreshInstrumentPopupPlots();
    if (message.oscope && !isInteractiveGestureInProgress()) {
      deferredTelemetryRepaint.instrumentIds.add(message.componentId);
      scheduleTelemetryRepaint();
    }
  }

  if (message.type === "pauseConditionValidation") {
    const popup = instrumentPopups.get(message.componentId);
    if (popup?.kind === "logic") {
      popup.pauseValidationError = message.valid ? undefined : message.error ?? "Condição inválida";
      renderInstrumentPopups();
    }
  }

  if (message.type === "pauseConditionTriggered") {
    const popup = instrumentPopups.get(message.ownerId);
    if (popup?.kind === "logic") {
      popup.pauseEvent = { simulationTimeNs: message.simulationTimeNs, expression: message.expression, resolvedValues: message.resolvedValues, error: message.error };
      renderInstrumentPopups();
    }
  }

  if (message.type === "boardOverlayData") {
    boardOverlayDataByComponentId.set(message.componentId, message.items);
    if (!isInteractiveGestureInProgress()) render();
    if (state.selectedComponentIds.length === 1 && state.selectedComponentIds[0] === message.componentId) renderPropertyDock();
  }

  if (message.type === "boardOverlayReadouts") {
    boardOverlayReadoutsByKey = message.readoutsByKey;
    boardOverlayVisualStatesByKey = message.visualStatesByKey ?? {};
    boardOverlayTransportStatus = message.transportStatus ?? "connected";
    boardOverlaySampleTimestampNs = message.sampleTimestampNs;
    // Fix real 2026-07-18 ("Parar" ficava sem resposta durante a simulação): NUNCA `render()` aqui
    // -- reconstruiria o esquemático INTEIRO a cada ~50 ms com o padrão de 20 Hz só pra atualizar o brilho de 1 LED.
    // `patchBoardOverlayRuntimeVisuals` faz o patch pontual (mesmo princípio de `componentReadout`/
    // `wireVoltages` abaixo, que já evitavam `render()` incondicional por este MESMO motivo).
    // Elementos de tela ligados por caminho `<instância>:<interno>` leem desta mesma mensagem.
    if (subcircuitEditorMode === "hmi") recordMathTrendSamples(true);
    if (!isInteractiveGestureInProgress()) {
      deferredTelemetryRepaint.boardOverlays = true;
      scheduleTelemetryRepaint();
    }
  }

  if (message.type === "wireVoltages") {
    voltagesByWireId = reconcileWireVoltages(
      voltagesByWireId,
      message.voltagesByWireId,
      new Set(state.topology.conductors.map((wire) => wire.id)),
      message.clear === true || simulationStatus === "stopped"
    );
    if (!isInteractiveGestureInProgress()) {
      deferredTelemetryRepaint.wires = true;
      scheduleTelemetryRepaint();
    }
  }

  if (message.type === "simulationStatus") {
    // O Host reenvia o status a CADA `syncSchematicPanel()` (toda edição de topologia), quase sempre
    // sem mudança nenhuma. Redesenhar o canvas inteiro aqui sem condição reinseria os elementos no
    // DOM e soltava a captura de ponteiro de um arrasto em andamento -- o componente "largava" do
    // mouse logo depois de criar um fio (bug real, medido em `measure-wire-interaction.cjs`).
    const statusChanged = simulationStatus !== message.status;
    if (simulationStatus === "stopped" && message.status === "running") trendSamplesByElement.clear();
    simulationStatus = message.status;
    updateTelemetryStaleness();
    if (!statusChanged) return;
    if (message.status === "stopped") {
      // Stop é a única transição que apaga o snapshot visual. Uma amostra de telemetria
      // vazia durante Run/Pause é apenas uma falha transitória e preserva a última cor válida.
      voltagesByWireId = {};
      readoutsByComponentId = {};
      visualStatesByComponentId = {};
      scopeHistoryByComponentId = {};
      logicHistoryByComponentId = {};
      realScopeHistoryByComponentId.clear();
      realLogicHistoryByComponentId.clear();
      simulationRate = undefined;
      mcuRealTimeRatio = undefined;
      dcMotorAnglesDeg.clear();
      dcMotorSpeedRatios.clear();
    }
    // Com um arrasto em curso, o solte do mouse já redesenha tudo (ver `isInteractiveGestureInProgress`).
    if (!isInteractiveGestureInProgress()) render();
    renderInstrumentPopups();
    refreshOpenPropertyDialog();
  }

  if (message.type === "lasecPlotStatus") {
    lasecPlotRuntime.set(message.componentId, { opened: message.opened, clients: message.clients, error: message.error });
    render();
    refreshOpenPropertyDialog();
  }

  if (message.type === "serialTerminalStatus") {
    const previous = serialTerminalRuntime.get(message.componentId);
    serialTerminalRuntime.set(message.componentId, { opened: message.opened, online: message.online, error: message.error,
      receiveFormat: previous?.receiveFormat ?? "ASCII", sendFormat: previous?.sendFormat ?? "ASCII",
      chunks: previous?.chunks ?? [], inputText: previous?.inputText ?? "", rxActivityUntil: previous?.rxActivityUntil, txActivityUntil: previous?.txActivityUntil,
      x: previous?.x, y: previous?.y });
    // Esquemático e diálogo só mostram `opened` ("Abrir"/"Fechar"); o texto de erro vive só na janela.
    // `render()` recria a barra inteira -- feito a cada aviso, o botão Parar sumia no meio do clique.
    if (!previous || previous.opened !== message.opened || previous.online !== message.online) { render(); refreshOpenPropertyDialog(); }
    renderSerialTerminalWindows();
  }

  if (message.type === "serialTerminalData") {
    const runtime = serialTerminalRuntime.get(message.componentId);
    if (runtime) {
      const bytes = Array.from(Uint8Array.from(message.dataHex.match(/../g)?.map((pair) => parseInt(pair, 16)) ?? []));
      runtime.chunks.push({ direction: "rx", bytes }); runtime.rxActivityUntil = Date.now() + 180;
      if (runtime.chunks.reduce((sum, chunk) => sum + chunk.bytes.length, 0) > 100_000) runtime.chunks.splice(0, Math.max(1, Math.floor(runtime.chunks.length / 10)));
      refreshRuntimeComponent(message.componentId);
      renderSerialTerminalWindows();
      setTimeout(() => refreshRuntimeComponent(message.componentId), 200);
    }
  }

  if (message.type === "serialTerminalLoadedFile") {
    const runtime = serialTerminalRuntime.get(message.componentId);
    if (runtime) { runtime.loadedFile = Uint8Array.from(message.dataHex.match(/../g)?.map((pair) => parseInt(pair, 16)) ?? []); renderSerialTerminalWindows(); }
  }

  if (message.type === "mcuSerialMonitorStatus") {
    if (!message.opened) { mcuSerialMonitorRuntime.delete(message.key); renderMcuSerialMonitorWindows(); return; }
    const previous = mcuSerialMonitorRuntime.get(message.key);
    mcuSerialMonitorRuntime.set(message.key, {
      label: message.label, portLabel: message.portLabel, opened: true, online: message.online, error: message.error,
      inputBytes: previous?.inputBytes ?? [], outputBytes: previous?.outputBytes ?? [],
      printFormat: previous?.printFormat ?? "ASCII", paused: previous?.paused ?? false,
      sendText: previous?.sendText ?? "", sendFormat: previous?.sendFormat ?? "ASCII",
      canWrite: message.canWrite,
    });
    renderMcuSerialMonitorWindows();
  }

  if (message.type === "mcuSerialMonitorData") {
    const runtime = mcuSerialMonitorRuntime.get(message.key);
    if (runtime && !runtime.paused) {
      const bytes = message.dataHex.match(/../g)?.map((pair) => parseInt(pair, 16)) ?? [];
      const target = message.direction === "tx" ? runtime.outputBytes : runtime.inputBytes;
      target.push(...bytes);
      if (target.length > 200_000) target.splice(0, target.length - 200_000);
      renderMcuSerialMonitorWindows();
    }
  }

  if (message.type === "hostSerialPorts") {
    hostSerialPorts = message.ports;
    hostVirtualSerialPorts = message.virtualPorts ?? [];
    hostCanCreateVirtualPort = message.canCreateVirtual === true;
    renderPropertyDock();
    refreshOpenPropertyDialog();
  }

  if (message.type === "serialPortStatus") {
    const previous = serialPortRuntime.get(message.componentId);
    const now = Date.now();
    serialPortRuntime.set(message.componentId, {
      opened: message.opened, online: message.online, error: message.error,
      rxBytes: message.rxBytes, txBytes: message.txBytes,
      rxActivityUntil: previous && message.rxBytes !== previous.rxBytes ? now + 180 : previous?.rxActivityUntil ?? 0,
      txActivityUntil: previous && message.txBytes !== previous.txBytes ? now + 180 : previous?.txActivityUntil ?? 0,
    });
    refreshRuntimeComponent(message.componentId); refreshOpenPropertyDialog();
    if ((message.rxBytes !== previous?.rxBytes || message.txBytes !== previous?.txBytes) && message.opened)
      setTimeout(() => refreshRuntimeComponent(message.componentId), 200);
  }

  if (message.type === "simulationRate") {
    simulationRate = message.rate;
    updateSimulationRateLabel();
  }

  if (message.type === "mcuRealTimeRatio") {
    mcuRealTimeRatio = message.rate;
    updateMcuRealTimeRatioLabel();
  }

  if (message.type === "requestRotateSelection") {
    const editedComponent = editingTerminalsComponentId
      ? activeSceneComponents().find((component) => component.id === editingTerminalsComponentId) : undefined;
    if (editedComponent && editingTerminalsPinId) transformEditedTerminal(editedComponent, editingTerminalsPinId, message.direction === "cw" ? "cw" : "ccw");
    else rotateSelectedComponents(message.direction === "cw" ? 1 : -1);
  }

  if (message.type === "requestFlipSelection") {
    const editedComponent = editingTerminalsComponentId
      ? activeSceneComponents().find((component) => component.id === editingTerminalsComponentId) : undefined;
    if (editedComponent && editingTerminalsPinId) transformEditedTerminal(editedComponent, editingTerminalsPinId, message.axis === "horizontal" ? "flipH" : "flipV");
    else flipSelectedComponents(message.axis);
  }

  if (message.type === "requestUndo") {
    if (!consumeLocalUndoRedoEcho("undo")) undo();
  }

  if (message.type === "requestRedo") {
    if (!consumeLocalUndoRedoEcho("redo")) redo();
  }

  if (message.type === "triggerCreateSubcircuitFromSelection") {
    if (state.selectedComponentIds.length > 1) {
      send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestCreateSubcircuitFromSelection", componentIds: state.selectedComponentIds });
    }
  }
});

function escapeRegExp(value: string): string {
  return value.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
}

/** Mesmo algoritmo de `extension.ts::nextIndexedLabel` (duplicado de propósito — são dois pontos de
 * criação de componente independentes, ver `.spec`/plano aprovado). Contador por `typeId`, nunca
 * persistido separado: sempre recalculado a partir de quem já existe em `state.components`. */
function nextIndexedLabel(typeId: string, baseLabel: string, components: WebviewComponentModel[] = activeSceneComponents()): string {
  const pattern = new RegExp(`^${escapeRegExp(baseLabel)}-(\\d+)$`);
  let maxIndex = 0;
  for (const component of components) {
    if (component.typeId !== typeId) continue;
    const match = pattern.exec(component.label);
    if (match) maxIndex = Math.max(maxIndex, Number(match[1]));
  }
  return `${baseLabel}-${maxIndex + 1}`;
}

/** Entra no modo de posicionamento de componente. A posição de rótulos de pinos do package vem do
 * próprio manifesto (`labelX`/`labelY`) e não é editada pelo esquemático. */
function enterPlacementMode(typeId: string): void {
  if (subcircuitEditorMode === "hmi" && !typeId.startsWith("graphics.")) {
    void askText(currentLocale() === "pt-BR" ? "No modo HMI, adicione elementos gráficos (graphics.*)." : "In HMI mode, place graphic elements (graphics.*).");
    return;
  }
  // Cancela qualquer derivação de fio em andamento primeiro -- as duas ferramentas nunca ficam
  // ativas ao mesmo tempo (ver `cancelActiveTool`). Sem isto, colocar um componente novo enquanto um
  // fio está em desenho deixava o preview/pino de origem pendurados na tela.
  if (state.pendingConnection) clearPendingWire();
  placingTypeId = typeId;
  if (!placementGhostEl) {
    placementGhostEl = document.createElement("div");
    placementGhostEl.className = "placement-ghost";
    document.body.appendChild(placementGhostEl);
  }
  const descriptor = catalogEntryFor(typeId);
  placementGhostEl.textContent = descriptor?.label ?? typeId;
  placementGhostEl.classList.add("visible");
  document.body.style.cursor = "crosshair";
}

function exitPlacementMode(): void {
  placingTypeId = null;
  placementGhostEl?.classList.remove("visible");
  document.body.style.cursor = "";
}

function componentsToAddForTypeId(typeId: string): WebviewComponentModel[] {
  return [makeComponentFromTypeId(typeId)];
}

function makeComponentFromTypeId(paletteTypeId: string): WebviewComponentModel {
  const descriptor = catalogEntryFor(paletteTypeId);
  // Preset de paleta (Add/Subtract são o bloco Sum com outros padrões): o componente nasce com o
  // typeId REAL e os padrões do preset.
  const typeId = descriptor?.instanceTypeId ?? paletteTypeId;
  const componentIndex = activeSceneComponents().length;
  const pinCount = descriptor?.pinCount ?? 2;
  const baseLabel = descriptor?.label ?? typeId;
  // `pinIds` (quando presente) é o id elétrico REAL de cada pino, casando por `id` com
  // `package.pins[]` em `pinLocalPosition` -- sem isso, o terminal de fio cai no algoritmo
  // genérico (esquerda/direita por índice), nunca na posição real desenhada do `package`. Ver
  // `model.ts::WebviewComponentCatalogEntry.pinIds`.
  const pins = descriptor?.pinIds && descriptor.pinIds.length === pinCount
    ? descriptor.pinIds.map((id, index) => ({ id, x: 0, y: index * 12 }))
    : Array.from({ length: pinCount }, (_, index) => ({ id: `pin-${index + 1}`, x: 0, y: index * 12 }));
  const label = nextIndexedLabel(typeId, baseLabel);
  const properties = { ...(descriptor?.defaultProperties ?? {}) };
  if (typeId === HMI_SCREEN_TYPE_ID) {
    // Cada botão é uma tela: id opaco e único; o Host cria o documento ao vê-lo (docs/62 §5.2).
    const titles = new Set(activeSceneComponents().filter((entry) => entry.typeId === HMI_SCREEN_TYPE_ID).map((entry) => String(entry.properties.title ?? "")));
    let title = "Tela HMI";
    for (let index = 2; titles.has(title); index += 1) title = `Tela HMI ${index}`;
    properties.screenId = newScreenUid();
    properties.title = title;
  }
  if (typeId === HMI_3D_SCREEN_TYPE_ID) properties.title = label;
  if (typeId === "peripherals.lasecplot") properties.source_name = label;
  return {
    id: `component-${Date.now()}-${Math.floor(Math.random() * 1_000_000)}`,
    typeId,
    label,
    hidden: descriptor?.hidden ?? false,
    showValue: usesEmbeddedValueLabel(typeId) ? false : Boolean(descriptor?.propertySchema?.some((schema) => schema.showOnSymbol)),
    showDialValue: false,
    x: 140 + componentIndex * 24,
    y: 140 + componentIndex * 24,
    rotation: 0,
    pins,
    properties,
  };
}

/** Atualiza só o texto do rótulo de valor (telemetria ao vivo, ex: leitura do voltímetro) sem
 * re-renderizar o componente inteiro — chamado a cada tick de `componentReadout` (alta frequência
 * enquanto a simulação roda); um re-render completo a cada tick seria desnecessariamente caro.
 *
 * Atualiza o MESMO `.component-floating-label--value` que `renderExternalLabel` já criou no
 * último `render()` completo (identificado por `data-component-id`) -- nunca cria um elemento
 * próprio. Antes desta correção criava um `<div class="component__value-label">` SEPARADO, filho
 * de `.component` (sem `left`/`top`, sem seguir offset/rotação do usuário), que nunca era removido
 * por um `render()` normal (só o `<svg>` é reconstruído, ver `updateComponentElement`) -- ficava
 * pra sempre sobreposto ao rótulo "oficial", mostrando o mesmo valor duas vezes (achado real:
 * usuário viu "1.00 kΩ" duplicado/embaralhado num resistor comum após parar a simulação uma vez,
 * o que já bastava pra `stopVoltageReadoutPolling` mandar um `componentReadout` e disparar isto). */
// ── Repintura da telemetria ─────────────────────────────────────────────────────────────────────
// Cada quadro de telemetria chega em até quatro mensagens (leituras, estados visuais, overlays de
// placa, fios). Os DADOS são guardados na hora; a TELA é repintada uma vez, no próximo quadro de
// animação, com tudo o que mudou junto (docs/70, item 1.7) -- e não é repintada enquanto a roda gira
// ou o botão do meio arrasta: uma repintura só quando o gesto assenta (item 1.6). Escondida, a Webview
// não recebe quadros de animação e nada é pintado à toa.
let telemetryRepaintFrame = 0;

function scheduleTelemetryRepaint(): void {
  if (telemetryRepaintFrame || isViewportGestureInProgress()) return;
  telemetryRepaintFrame = requestAnimationFrame(() => {
    telemetryRepaintFrame = 0;
    if (!isViewportGestureInProgress()) flushDeferredTelemetryRepaint();
  });
}

const VIEWPORT_GESTURE_SETTLE_MS = 160;
let viewportGestureTimer: ReturnType<typeof setTimeout> | undefined;
let viewportPanActive = false;
const deferredTelemetryRepaint = {
  readouts: false, readoutTransportChanged: false, readoutIds: new Set<string>(),
  visualStateIds: new Set<string>(), instrumentIds: new Set<string>(), boardOverlays: false, wires: false,
};

function isViewportGestureInProgress(): boolean {
  return viewportPanActive || viewportGestureTimer !== undefined;
}

/** Roda do mouse: o gesto "continua" até `VIEWPORT_GESTURE_SETTLE_MS` sem eventos. */
function noteViewportWheel(): void {
  if (viewportGestureTimer !== undefined) clearTimeout(viewportGestureTimer);
  viewportGestureTimer = setTimeout(() => {
    viewportGestureTimer = undefined;
    if (!viewportPanActive) flushDeferredTelemetryRepaint();
  }, VIEWPORT_GESTURE_SETTLE_MS);
}

function setViewportPanActive(active: boolean): void {
  viewportPanActive = active;
  if (!active && viewportGestureTimer === undefined) flushDeferredTelemetryRepaint();
}

function flushDeferredTelemetryRepaint(): void {
  const pending = { ...deferredTelemetryRepaint, readoutIds: new Set(deferredTelemetryRepaint.readoutIds), visualStateIds: new Set(deferredTelemetryRepaint.visualStateIds), instrumentIds: new Set(deferredTelemetryRepaint.instrumentIds) };
  deferredTelemetryRepaint.readouts = false;
  deferredTelemetryRepaint.readoutTransportChanged = false;
  deferredTelemetryRepaint.readoutIds.clear();
  deferredTelemetryRepaint.visualStateIds.clear();
  deferredTelemetryRepaint.instrumentIds.clear();
  deferredTelemetryRepaint.boardOverlays = false;
  deferredTelemetryRepaint.wires = false;
  // Um arrasto começou no meio do zoom: o solte dele já redesenha tudo.
  if (isInteractiveGestureInProgress()) return;
  if (pending.readouts) repaintReadoutComponents(pending.readoutIds, pending.readoutTransportChanged);
  if (pending.visualStateIds.size > 0) repaintVisualStateComponents(pending.visualStateIds);
  if (pending.instrumentIds.size > 0) repaintRuntimeComponents(pending.instrumentIds);
  if (pending.boardOverlays) repaintBoardOverlayRuntime();
  if (pending.wires) repaintWireVoltageClasses();
}

/** Só typeIds com `usesEmbeddedValueLabel` desenham a leitura DENTRO do próprio SVG do símbolo
 * (mostrador do voltímetro/amperímetro/frequencímetro/osciloscópio/analisador lógico, ver
 * `symbolReadoutNumber`/`symbolReadoutArray` em componentSymbols.ts) -- só esses exigem
 * reconstruir o SVG a cada tick (e só quando a marcação de fato mudou, `onlyIfChanged`). Qualquer
 * outro componente com leitura ao vivo usa só o rótulo de valor FORA do SVG (`refreshReadouts`,
 * texto simples), bem mais barato que um `render()` completo do canvas. */
function repaintReadoutComponents(changedReadoutIds: ReadonlySet<string>, transportStatusChanged: boolean): void {
  const currentReadoutIds = new Set(Object.keys(readoutsByComponentId));
  const readoutComponents = subcircuitEditorMode === "hmi" ? activeSceneComponents() : state.components;
  for (const component of readoutComponents) {
    if (!componentNeedsReadoutRepaint(component, currentReadoutIds) && !componentDependsOnReadout(component, changedReadoutIds, transportStatusChanged)) continue;
    const el = componentElementsById.get(component.id);
    if (el) updateComponentElement(el, component, true);
  }
  refreshReadouts();
}

/** Mesmo backpressure dos instrumentos: troca somente os símbolos afetados, preservando drag,
 * seleção, inputs e popups em vez de reconstruir o canvas inteiro a cada framebuffer. */
function repaintVisualStateComponents(changedComponentIds: ReadonlySet<string>): void {
  const visualStateComponents = subcircuitEditorMode === "hmi" ? activeSceneComponents() : state.components;
  for (const component of visualStateComponents) {
    if (!changedComponentIds.has(runtimeComponentIdForSceneItem(component))) continue;
    const element = componentElementsById.get(component.id);
    if (!element) continue;
    const runtimeImage = element.querySelector<SVGImageElement>('image[data-runtime-surface="bitmap"]');
    const nextHref = runtimeSurfaceImageHref(component.typeId, runtimeSymbolProperties(component));
    if (runtimeImage && nextHref) {
      runtimeImage.setAttribute("href", nextHref);
      forgetComponentRender(element);
    } else {
      updateComponentElement(element, component, true);
    }
  }
}

/** Símbolos cujo estado de runtime (histórico de instrumento, UART...) mudou. */
function repaintRuntimeComponents(runtimeIds: ReadonlySet<string>): void {
  for (const component of subcircuitEditorMode === "hmi" ? activeSceneComponents() : state.components) {
    if (!runtimeIds.has(runtimeComponentIdForSceneItem(component))) continue;
    const element = componentElementsById.get(component.id);
    if (element) updateComponentElement(element, component, true);
  }
}

/** Fix real 2026-07-18 ("Parar" ficava sem resposta durante a simulação): NUNCA `render()` aqui --
 * reconstruiria o esquemático INTEIRO a cada ~50 ms só pra atualizar o brilho de 1 LED.
 * `patchBoardOverlayRuntimeVisuals` faz o patch pontual. */
function repaintBoardOverlayRuntime(): void {
  patchBoardOverlayRuntimeVisuals();
  if (subcircuitEditorMode !== "hmi") return;
  for (const component of activeSceneComponents()) {
    if (!isGraphicalTypeId(component.typeId) || !bindsInstancePath(component)) continue;
    const element = componentElementsById.get(component.id);
    if (element) updateComponentElement(element, component, true);
  }
}

/** Cor de tensão dos fios: troca a classe só onde ela mudou (busca por id em mapa, não `find` por fio). */
function repaintWireVoltageClasses(): void {
  const wiresById = new Map(state.topology.conductors.map((wire) => [wire.id, wire]));
  for (const [wireId, polyline] of wirePolylineElementsById) {
    const wire = wiresById.get(wireId);
    if (!wire) continue;
    const lineClass = wireClass(wire);
    if (polyline.getAttribute("class") !== lineClass) polyline.setAttribute("class", lineClass);
    const outline = wireOutlineElementsById.get(wireId);
    if (outline) {
      const outlineClass = wireClass(wire, true);
      if (outline.getAttribute("class") !== outlineClass) outline.setAttribute("class", outlineClass);
    }
  }
}

function refreshReadouts(): void {
  if (!canvasContentElement) return;
  // Uma busca só por chamada (antes: uma `querySelector` no canvas inteiro por componente, a 20 Hz).
  const labels = new Map<string, HTMLElement>();
  canvasContentElement.querySelectorAll<HTMLElement>(".component-floating-label--value[data-component-id]").forEach((labelEl) => {
    labels.set(labelEl.dataset.componentId ?? "", labelEl);
  });
  if (labels.size === 0) return;
  const readoutComponents = subcircuitEditorMode === "hmi" ? activeSceneComponents() : state.components;
  for (const component of readoutComponents) {
    const labelEl = labels.get(component.id);
    if (!labelEl) continue;
    const text = externalLabelText(component, "value");
    if (text !== undefined && labelEl.textContent !== text) labelEl.textContent = text;
  }
}

/** Atualiza somente o símbolo cujo estado de runtime mudou (UART/porta serial), preservando o
 * restante do canvas e qualquer gesto em andamento. */
function refreshRuntimeComponent(componentId: string): void {
  if (isInteractiveGestureInProgress()) return;
  deferredTelemetryRepaint.instrumentIds.add(componentId);
  scheduleTelemetryRepaint();
}

function pushShortcutKey(component: WebviewComponentModel): string | undefined {
  if (component.typeId !== "switches.push") return undefined;
  const raw = component.properties.key;
  if (typeof raw !== "string") return undefined;
  const trimmed = raw.trim();
  return trimmed ? trimmed.toLowerCase() : undefined;
}

/** Repintura imediata (antes do `render()` de fim de gesto) pro feedback visual de apertar/soltar --
 * o estado aberto/fechado agora vem de `stateVisible`/`stateFill` no `package.simulidePaint` (não de
 * uma classe CSS alternada), então só um `classList.toggle` não muda mais QUAL primitiva aparece;
 * precisa reconstruir o SVG de verdade via `updateComponentElement`, a mesma função usada em todo
 * `render()`. Cobre push, switch E switch_dip (interactionKind "toggle" genérico). */
function updateRenderedToggleState(component: WebviewComponentModel): void {
  const el = document.querySelector<HTMLElement>(`.component[data-component-id="${component.id}"]`);
  if (el) updateComponentElement(el, component);
}

function updateRenderedFixedVoltState(component: WebviewComponentModel): void {
  const el = document.querySelector<HTMLElement>(`.component[data-component-id="${component.id}"]`);
  if (el) updateComponentElement(el, component);
}

function setPushClosed(component: WebviewComponentModel, closed: boolean): void {
  if (component.properties.closed === closed) return;
  component.properties.closed = closed;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "closed", value: closed });
  storeWebviewState();
  updateRenderedToggleState(component);
  refreshOpenPropertyDialog();
}

function setSwitchClosed(component: WebviewComponentModel, closed: boolean): void {
  if (component.properties.closed === closed) return;
  component.properties.closed = closed;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "closed", value: closed });
  storeWebviewState();
  updateRenderedToggleState(component);
  refreshOpenPropertyDialog();
}

function setFixedVoltOut(component: WebviewComponentModel, out: boolean): void {
  if (component.properties.out === out) return;
  component.properties.out = out;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "out", value: out });
  storeWebviewState();
  updateRenderedFixedVoltState(component);
  refreshOpenPropertyDialog();
}

/** Botão do Clock/gerador de onda: liga e desliga como no SimulIDE (`ClockBase::setRunning`). O
 * desenho do botão lê `running` (`stateFill` do catálogo) e é refeito pelo `render()` do clique. */
function setSourceRunning(component: WebviewComponentModel, running: boolean): void {
  if (component.properties.running === running) return;
  component.properties.running = running;
  send({ version: WEBVIEW_MESSAGE_VERSION, type: "requestUpdateProperty", componentId: component.id, name: "running", value: running });
  storeWebviewState();
  refreshOpenPropertyDialog();
}

function handlePushShortcut(event: KeyboardEvent, closed: boolean): boolean {
  const key = event.key.toLowerCase();
  let handled = false;
  for (const component of state.components) {
    if (pushShortcutKey(component) !== key) continue;
    if (closed) activePushShortcutIds.add(component.id);
    else if (!activePushShortcutIds.delete(component.id)) continue;
    setPushClosed(component, closed);
    handled = true;
  }
  return handled;
}

/** Junção (nó de topologia com 3+ fios) como elemento SVG interativo -- antes um `<div>` puramente
 * decorativo (`pointer-events:none`), impossível de clicar ou arrastar: não dava pra conectar um 4º
 * fio a uma junção existente (só por acidente via a borda de um segmento adjacente, quando dava
 * certo) nem mover a própria junção. `<g>` com dois círculos: um alvo de clique maior e invisível
 * (`r=8`, mesmo princípio de pino/canto -- "alvo de clique maior que a marca visual", ver
 * `docs/prompt_mestre_editor_esquematico_vscode.md` seção 9.2) e o marcador pequeno visível por
 * cima (`r=2.5`, tamanho fiel ao SimulIDE -- ver CSS). Clique passa pelo MESMO
 * `handleWireGestureClick` de pino/segmento/canto (`kind:"wire"`, usando qualquer fio que já toca a
 * junção -- `splitSegmentAtPoint`/`findExistingJunctionAt` reconhecem que o ponto já É a extremidade
 * daquele fio e resolvem pra este MESMO nó em vez de dividir, sem precisar de um `kind:"junction"`
 * separado no protocolo). Arrasto move `node.position` direto (mais simples que arrasto de
 * canto/segmento: não há `moveOrthogonalWireCorner` -- os fios tocando o nó se re-roteiam sozinhos,
 * `wirePolylinePoints`/`buildOrthogonalPath` já resolvem a posição do nó dinamicamente a cada
 * chamada, igual a mover um componente). */
function renderJunction(id: string, x: number, y: number): SVGGElement {
  const group = document.createElementNS(SVG_NS, "g");
  group.dataset.wireId = id; // reaproveita a mesma convenção de `dataset.wireId` pra limpeza incremental (ver `updateWireVisual`)
  group.setAttribute("class", "wire-layer__junction");

  const hitTarget = document.createElementNS(SVG_NS, "circle");
  hitTarget.setAttribute("cx", String(x));
  hitTarget.setAttribute("cy", String(y));
  hitTarget.setAttribute("r", "8");
  hitTarget.setAttribute("class", "wire-layer__junction-hit");
  group.appendChild(hitTarget);

  const dot = document.createElementNS(SVG_NS, "circle");
  dot.setAttribute("cx", String(x));
  dot.setAttribute("cy", String(y));
  // Bem maior que a espessura do fio (3): um "T" conectado tem que ser inconfundível com um
  // cruzamento sem conexão -- no SimulIDE o nó tem pouco mais que o dobro da largura da linha.
  dot.setAttribute("r", "4");
  dot.setAttribute("class", "wire-layer__junction-dot");
  group.appendChild(dot);

  const anyTouchingWireId = (): string | undefined => wiresByComponentId().get(id)?.[0]?.id;

  group.addEventListener("click", (event) => {
    event.stopPropagation();
    if (routePendingWireClick(event, group)) return;
    const wireId = anyTouchingWireId();
    if (!wireId) return; // nó sem fio de verdade não deveria existir (ver removeOrphanNodes), defensivo
    handleWireGestureClick({ kind: "wire", wireId, point: { x, y } });
  });

  group.addEventListener("contextmenu", (event) => {
    event.preventDefault();
    const touching = wiresByComponentId().get(id) ?? [];
    if (touching.length === 0) return;
    state.selectedComponentIds = [];
    state.selectedWireIds = touching.map((wire) => wire.id);
    selectedWireSegment = undefined;
    selectedWireCorner = undefined;
    selectedTextLabels = [];
    persistState();
    render();
    showContextMenu(event, [{ label: t("deleteSelectedItems"), onClick: () => deleteSelectedItems() }]);
  });

  group.addEventListener("pointerdown", (event) => {
    if (event.button !== 0 || state.pendingConnection || event.shiftKey || event.ctrlKey || event.metaKey) return;
    event.preventDefault();
    event.stopPropagation();

    const canvasEl = group.closest<HTMLElement>(".canvas");
    if (!canvasEl) return;

    const node = state.topology.nodes.find((entry) => entry.id === id);
    if (!node) return;
    const startX = node.position.x;
    const startY = node.position.y;
    let moved = false;

    const groupComponentTargets = getSelectedComponents().map((selected) => ({
      component: selected,
      startX: selected.x,
      startY: selected.y,
    }));
    const groupWireMoveTargets = computeGroupMoveWireTargets(undefined, id);
    const groupStartClientX = event.clientX;
    const groupStartClientY = event.clientY;

    const onMove = (moveEvent: PointerEvent): void => {
      // Passo relativo ao ponto de partida (não à grade global): um nó sobre um fio fora da grade
      // (pino em y=244,5) continua exatamente sobre ele quando desliza ao longo do fio.
      const step = moveEvent.shiftKey ? FINE_WIRE_STEP : WIRE_GRID_SIZE;
      const dragZoom = state.viewport.zoom || 1;
      node.position = {
        x: startX + snapCoordinate((moveEvent.clientX - groupStartClientX) / dragZoom, step),
        y: startY + snapCoordinate((moveEvent.clientY - groupStartClientY) / dragZoom, step),
      };
      moved = true;
      // `updateWiresTouchingComponent` só redesenha os FIOS tocando o nó -- a própria marca visual da
      // junção (este `<g>`) não é um fio, precisa ser movida à parte (senão o nó "salta" de volta pra
      // posição antiga no próximo render(), com os fios já mostrando a posição nova nesse meio-tempo).
      hitTarget.setAttribute("cx", String(node.position.x));
      hitTarget.setAttribute("cy", String(node.position.y));
      dot.setAttribute("cx", String(node.position.x));
      dot.setAttribute("cy", String(node.position.y));
      updateWiresTouchingComponent(id);

      const zoom = state.viewport.zoom || 1;
      applyGroupTagAlongDelta(
        groupComponentTargets,
        groupWireMoveTargets,
        (moveEvent.clientX - groupStartClientX) / zoom,
        (moveEvent.clientY - groupStartClientY) / zoom
      );
    };

    startWireDragListeners(onMove, () => {
      if (moved) {
        bakeWiresTouching([id]);
        persistState();
        suppressNextWireInteractionClick = true;
        // As alças dos fios tocados ainda estão na posição antiga (o arrasto só moveu as polilinhas).
        render();
      } else {
        node.position = { x: startX, y: startY }; // sem movimento real -- nunca deixa arredondamento residual
      }
    });
  });

  return group;
}

function renderExternalLabel(component: WebviewComponentModel, kind: ExternalLabelKind): HTMLElement | undefined {
  const text = externalLabelText(component, kind);
  if (!text) return undefined;
  const el = document.createElement("div");
  const offset = externalLabelOffset(component, kind);
  const rotation = externalLabelRotation(component, kind);
  el.className = `component-floating-label component-floating-label--${kind}${isTextLabelSelected(component.id, kind) ? " selected" : ""}`;
  el.textContent = text;
  el.style.left = `${component.x + offset.x}px`;
  el.style.top = `${component.y + offset.y}px`;
  const isLiveSymbolPinIdLabel = kind === "id" && component.typeId === SYMBOL_PIN_TYPE_ID && subcircuitEditorMode === "symbol";
  if (isLiveSymbolPinIdLabel) {
    // Texto de verdade agora é desenhado pelo pipeline REAL (`renderSymbolCanvasBackground`/
    // `compileLiveSymbolPins`, mesmo `packagePinLeadSvg` de um dispositivo colocado) -- 3 tentativas
    // de aproximar isto via CSS (font-size, ancoragem central, espessura de traço) sempre deixavam
    // uma diferença residual visível (esta em especial: motor de texto HTML/CSS transformado
    // sempre renderiza levemente diferente de texto SVG nativo, principalmente em fontes pequenas).
    // Este `<div>` continua existindo só como hit-box invisível (clicar/arrastar o rótulo real
    // continua funcionando, mesma posição/tamanho aproximados de antes) -- `color:transparent`
    // apaga só o texto, nunca o contorno/fundo de seleção (que deve continuar visível ao arrastar).
    const labelFontSize = typeof component.properties.labelFontSize === "number" ? component.properties.labelFontSize : 7;
    // Largura/altura EXPLÍCITAS (mesma fórmula de `catalog/subcircuitSymbolScene.ts::pinLabelBoxSize`,
    // duplicada aqui pelo mesmo motivo de sempre -- `main.ts` não importa do host) -- o tamanho
    // NATURAL do `<div>` (dependente de `line-height`/métricas de fonte do navegador, herdadas do
    // resto da árvore) produzia uma caixa bem mais ALTA que uma única linha de texto (achado real:
    // a caixa de seleção chegava a cobrir 3 pinos empilhados verticalmente, longe do texto de
    // verdade). Fixar `width`/`height`/`line-height` explicitamente elimina essa dependência de
    // herança -- a caixa (e o contorno tracejado de seleção) fica EXATAMENTE do tamanho calculado,
    // nunca maior.
    const boxWidth = Math.max(16, text.length * labelFontSize * 0.62 + 4);
    const boxHeight = labelFontSize + 4;
    el.style.fontSize = `${labelFontSize}px`;
    el.style.lineHeight = `${boxHeight}px`;
    el.style.width = `${boxWidth}px`;
    el.style.height = `${boxHeight}px`;
    el.style.textAlign = "center";
    el.style.color = "transparent";
    el.style.padding = "0px";
    el.style.transform = `translate(-50%, -50%)${rotation === 0 ? "" : ` rotate(${rotation}deg)`}`;
  } else {
    el.style.transform = rotation === 0 ? "" : `rotate(${rotation}deg)`;
    // Fix "tamanho de fonte não configurável" (2026-07-18) -- antes só o `symbol.pin` (branch acima)
    // aplicava um `font-size` explícito; qualquer outro rótulo caía sempre no `font-size:11px` fixo
    // do CSS, ignorando `__ui_idLabelSize`/`__ui_valueLabelSize` (ver `componentLabels.ts`).
    el.style.fontSize = `${genericExternalLabelFontSize(kind, component.properties)}px`;
  }
  // `__ui_idLabelColor`/`__ui_valueLabelColor` -- cor customizada do rótulo (usada por `symbol.pin`,
  // ver `catalog/subcircuitSymbolScene.ts`), genérica pra qualquer rótulo id/value (pedido real: menu
  // de contexto do rótulo não tinha NENHUMA via de mudar cor, ver `openExternalLabelPropertyDialog`).
  // Ausente == cor padrão do CSS (`component-floating-label--id/--value`), nunca sobrescrita. NUNCA
  // aplicada num `symbol.pin` ao vivo em Modo Símbolo -- o texto tem que continuar transparente (cor
  // real vem do SVG consolidado).
  if (!isLiveSymbolPinIdLabel) {
    const color = component.properties[labelPropertyKey(kind, "color")];
    if (typeof color === "string" && color) el.style.color = color;
  }
  el.dataset.componentId = component.id;
  el.dataset.labelKind = kind;

  el.addEventListener("click", (event) => {
    event.stopPropagation();
    // Ctrl+clique (pedido real, literal): alterna ESTE rótulo dentro/fora da seleção múltipla de
    // rótulos, preservando os demais (rótulos E componentes) -- clique simples substitui tudo por
    // só este rótulo, nunca seleciona o pino/componente dono junto (`selectOnlyTextLabel` já limpa
    // `state.selectedComponentIds`).
    if (event.ctrlKey) toggleTextLabelSelection(component.id, kind);
    else selectOnlyTextLabel(component.id, kind);
    persistState();
    render();
  });

  el.addEventListener("contextmenu", (event) => {
    // NUNCA stopPropagation() -- ver comentário equivalente no handler de componente.
    event.preventDefault();
    if (!isTextLabelSelected(component.id, kind)) selectOnlyTextLabel(component.id, kind);
    persistState();
    render();
    const selectedLabels = getSelectedTextLabels();
    const isLabelGroup = selectedLabels.length > 1;
    const combinedSelectionCount = getSelectedComponents().length + selectedLabels.length;
    showContextMenu(event, [
      {
        label: t("properties"),
        icon: "properties",
        onClick: () => (isLabelGroup ? openTextLabelBatchPropertyDialog(selectedLabels) : openExternalLabelPropertyDialog(component, kind)),
      },
      { kind: "separator" },
      { label: t("rotateCw"), icon: "rotateCw", shortcut: "Ctrl+R", onClick: () => rotateSelectedComponents(1) },
      { label: t("rotateCcw"), icon: "rotateCcw", shortcut: "Ctrl+Shift+R", onClick: () => rotateSelectedComponents(-1) },
      { label: t("rotate180"), icon: "rotate180", onClick: () => rotateSelectedComponents(2) },
      ...(combinedSelectionCount > 1
        ? [
            { kind: "separator" } satisfies ContextMenuItem,
            { label: t("alignHorizontal"), onClick: () => alignSelectedItemsHorizontally() },
            { label: t("alignVertical"), onClick: () => alignSelectedItemsVertically() },
            ...(combinedSelectionCount >= 3
              ? [
                  { label: t("distributeHorizontal"), onClick: () => distributeSelectedItemsHorizontally() },
                  { label: t("distributeVertical"), onClick: () => distributeSelectedItemsVertically() },
                ] satisfies ContextMenuItem[]
              : []),
            ...ipdGeometryMenuItems(getSelectedComponents().length),
          ]
        : []),
    ]);
  });

  let dragStartX = 0;
  let dragStartY = 0;
  // Arrastar QUALQUER rótulo selecionado move TODOS os rótulos selecionados juntos (pedido real:
  // "os textos selecionados devem poder ser movidos") -- capturado no início do arrasto (mesmo
  // padrão de `dragTargets` no pointerdown de componente), cada um com seu PRÓPRIO offset inicial
  // (rótulos de componentes diferentes têm posições/pais diferentes).
  let dragTargets: Array<{ component: WebviewComponentModel; kind: ExternalLabelKind; startOffset: Point }> = [];
  el.addEventListener("pointerdown", (event) => {
    if (event.button !== 0) return;
    event.preventDefault();
    event.stopPropagation();
    if (event.ctrlKey) {
      toggleTextLabelSelection(component.id, kind);
      persistState();
      render();
      return;
    }
    if (!isTextLabelSelected(component.id, kind)) selectOnlyTextLabel(component.id, kind);
    persistState();
    render();
    // Achado real (2026-07-19): `render()` acima recria TODO `<div>` de rótulo do zero a cada
    // chamada (`renderExternalLabel` não tem reconciliação por id, diferente do componente, que
    // reaproveita `el` via `componentElementsById`) -- o `el` original deste `pointerdown` fica
    // ÓRFÃO (removido do documento) assim que `render()` roda. `setPointerCapture` num elemento
    // desconectado do documento falha (`InvalidStateError`, silencioso dentro do listener) -- o
    // gesto morria bem aqui, mesmo com clique/seleção (contorno tracejado) funcionando normalmente,
    // reproduzindo exatamente "consigo selecionar mas não consigo arrastar". Rebusca o elemento
    // FRESCO recém-criado (mesmo `data-component-id`/`data-label-kind`) pra continuar o gesto nele.
    const freshEl = document.querySelector<HTMLElement>(
      `.component-floating-label[data-component-id="${component.id}"][data-label-kind="${kind}"]`
    );
    if (!freshEl) return;
    dragStartX = event.clientX;
    dragStartY = event.clientY;
    dragTargets = getSelectedTextLabels().map(({ component: selected, kind: selectedKind }) => ({
      component: selected,
      kind: selectedKind,
      startOffset: externalLabelOffset(selected, selectedKind),
    }));
    freshEl.setPointerCapture(event.pointerId);
    isDraggingComponent = true;

    const onMove = (moveEvent: PointerEvent): void => {
      const zoom = state.viewport.zoom || 1;
      const dx = (moveEvent.clientX - dragStartX) / zoom;
      const dy = (moveEvent.clientY - dragStartY) / zoom;
      for (const target of dragTargets) {
        const targetEl = document.querySelector<HTMLElement>(
          `.component-floating-label[data-component-id="${target.component.id}"][data-label-kind="${target.kind}"]`
        );
        if (!targetEl) continue;
        targetEl.style.left = `${target.component.x + target.startOffset.x + dx}px`;
        targetEl.style.top = `${target.component.y + target.startOffset.y + dy}px`;
      }
    };

    const onUp = (upEvent: PointerEvent): void => {
      freshEl.removeEventListener("pointermove", onMove);
      freshEl.removeEventListener("pointerup", onUp);
      freshEl.removeEventListener("pointercancel", onUp);
      isDraggingComponent = false;
      const zoom = state.viewport.zoom || 1;
      const dx = (upEvent.clientX - dragStartX) / zoom;
      const dy = (upEvent.clientY - dragStartY) / zoom;
      for (const target of dragTargets) {
        setExternalLabelLayout(target.component, target.kind, { x: target.startOffset.x + dx, y: target.startOffset.y + dy });
      }
      dragTargets = [];
      persistState();
      render();
    };

    freshEl.addEventListener("pointermove", onMove);
    freshEl.addEventListener("pointerup", onUp, { once: true });
    freshEl.addEventListener("pointercancel", onUp, { once: true });
  });

  return el;
}

/** Seleciona todo componente/fio não oculto (`Ctrl+A`, `circuit.cpp::keyPressEvent` do SimulIDE). */
function selectAll(): void {
  activeDialComponentId = undefined;
  state.selectedComponentIds = activeSceneComponents().filter((component) => !component.hidden && !component.hiddenByUser).map((component) => component.id);
  state.selectedWireIds = state.topology.conductors.map((wire) => wire.id);
  syncPropertyInspectorSelection();
  persistState();
  render();
}

/** Ctrl+Z/Ctrl+Y tratados aqui mesmo quando o foco está no canvas: desfazer é instantâneo, sem
 * depender da volta `keybinding do VS Code -> comando -> Host -> "requestUndo"` (centenas de ms sob
 * carga, e às vezes o comando nem chegava). O keybinding continua existindo pra quando o foco está
 * no painel mas fora do documento da Webview; se o VS Code também despachar o comando pra ESTA
 * mesma tecla, o `"requestUndo"`/`"requestRedo"` correspondente é descartado. */
const localUndoRedoKeys: { kind: "undo" | "redo"; at: number }[] = [];

function consumeLocalUndoRedoEcho(kind: "undo" | "redo"): boolean {
  const now = performance.now();
  while (localUndoRedoKeys.length > 0 && now - localUndoRedoKeys[0]!.at > 3000) localUndoRedoKeys.shift();
  const index = localUndoRedoKeys.findIndex((entry) => entry.kind === kind);
  if (index < 0) return false;
  localUndoRedoKeys.splice(index, 1);
  return true;
}

window.addEventListener("keydown", (event) => {
  if (hmiPresentationMode || !(event.ctrlKey || event.metaKey) || event.altKey) return;
  const key = event.key.toLowerCase();
  if (key !== "z" && key !== "y") return;
  const target = event.target;
  // Dentro de um campo de texto, Ctrl+Z é do próprio campo.
  if (target instanceof HTMLInputElement || target instanceof HTMLTextAreaElement || (target instanceof HTMLElement && target.isContentEditable)) return;
  event.preventDefault();
  event.stopPropagation();
  const kind = key === "y" || event.shiftKey ? "redo" : "undo";
  localUndoRedoKeys.push({ kind, at: performance.now() });
  if (kind === "redo") redo();
  else undo();
}, { capture: true });

window.addEventListener("keydown", (event) => {
  if (hmiPresentationMode) {
    // Tela HMI (Painel Visual): Esc sai da tela cheia; entrar em edição é pelo menu de contexto.
    if (event.key === "Escape" && !visualRole) {
      event.preventDefault();
      setHmiPresentationMode(false);
    }
    return;
  }
  if (document.activeElement instanceof HTMLInputElement || document.activeElement instanceof HTMLTextAreaElement) {
    return;
  }
  const ctrl = event.ctrlKey || event.metaKey; // metaKey: paridade com Mac (Cmd em vez de Ctrl)

  // Ctrl+R/Ctrl+Shift+R NÃO são tratados aqui de propósito -- o VSCode intercepta esses dois antes
  // de chegarem na Webview (Ctrl+R nativo é "Abrir recente"), então a sobreposição é feita por
  // `contributes.keybindings` (when: activeWebviewPanelId == 'lasecsimul.schematic') + comando que
  // manda `requestRotateSelection` (ver handler de mensagem abaixo e `.spec` seção 13.4) -- tratar
  // aqui TAMBÉM rotacionaria em dobro nos casos em que o evento ainda chega na Webview.

  // Z-ORDER: `Ctrl+]`/`Ctrl+[` movem um passo; com `Shift`, vão até o fim da pilha. Convenção de
  // Figma/Illustrator/PowerPoint. Não conflita com o VSCode: `editor.action.indentLines` usa as
  // MESMAS teclas, mas com `when: editorTextFocus`, que é falso dentro de um painel de Webview --
  // diferente de `Ctrl+R`, que o VSCode captura antes e por isso precisa de `contributes.keybindings`.
  //
  // O casamento é pelo GLIFO, não por `event.code`: com Shift o layout US entrega `}` no lugar de
  // `]`, e no ABNT2 os colchetes não ficam na posição física `BracketLeft`/`BracketRight`. Aceitar
  // os quatro glifos cobre os dois layouts sem depender da geometria do teclado.
  const zOrderMode = ctrl ? zOrderModeForKey(event.key, event.shiftKey) : undefined;
  if (zOrderMode) {
    event.preventDefault();
    reorderSelectedComponents(zOrderMode);
    return;
  }

  if (ctrl && event.key.toLowerCase() === "a") {
    event.preventDefault();
    selectAll();
    return;
  }

  if (ctrl && event.key.toLowerCase() === "c") {
    event.preventDefault();
    copySelectedItems();
    return;
  }

  if (ctrl && event.key.toLowerCase() === "x") {
    event.preventDefault();
    cutSelectedItems();
    return;
  }

  if (ctrl && event.key.toLowerCase() === "v") {
    event.preventDefault();
    pasteClipboardItems();
    return;
  }

  if (ctrl && event.key.toLowerCase() === "l") {
    event.preventDefault();
    const editedComponent = editingTerminalsComponentId
      ? activeSceneComponents().find((component) => component.id === editingTerminalsComponentId) : undefined;
    if (editedComponent && editingTerminalsPinId) transformEditedTerminal(editedComponent, editingTerminalsPinId, event.shiftKey ? "flipV" : "flipH");
    else flipSelectedComponents(event.shiftKey ? "vertical" : "horizontal");
    return;
  }

  if (event.key === "Backspace" && state.pendingConnection) {
    event.preventDefault();
    undoPendingWireCorner();
    return;
  }

  if (event.key === "Delete" || event.key === "Backspace") {
    if (state.selectedWireIds.length > 0 || state.selectedComponentIds.length > 0) {
      deleteSelectedItems();
    }
    return;
  }

  if (event.key.startsWith("Arrow")) {
    const dialDirection: 1 | -1 = event.key === "ArrowUp" || event.key === "ArrowRight" ? 1 : -1;
    if (stepFocusedDial(dialDirection, event.shiftKey)) {
      event.preventDefault();
      return;
    }
    const step = event.shiftKey ? FINE_WIRE_STEP : WIRE_GRID_SIZE;
    if (moveSelectedWireCornerByArrow(event.key, step)) {
      event.preventDefault();
      return;
    }
    if (moveSelectedWireSegmentByArrow(event.key, step)) {
      event.preventDefault();
      return;
    }
    if (moveSelectedComponentsByArrow(event.key, step)) {
      event.preventDefault();
      return;
    }
  }

  if ((event.key === "Enter" || event.key.toLowerCase() === "p") && getSelectedComponent()) {
    openSelectedProperties();
    return;
  }

  if (!ctrl && !event.altKey && !event.repeat && handlePushShortcut(event, true)) {
    event.preventDefault();
    return;
  }

  // Atalho solto `r` (sem Ctrl) -- herdado de quando a seleção era singular, rotaciona só o
  // primeiro componente selecionado (não o grupo inteiro -- isso é o que `Ctrl+R` faz agora).
  if (!ctrl && event.key.toLowerCase() === "r" && getSelectedComponent()) {
    rotateComponent(getSelectedComponent()!);
    return;
  }

  if (event.key === "Escape") {
    hideContextMenu();
    // As duas ferramentas nunca coexistem (ver `cancelActiveTool`), mas um único Esc cancela
    // qualquer uma que esteja ativa -- sem `return` antecipado que pule a outra checagem (bug real
    // corrigido: entrar em posicionamento de componente durante um draft de fio exigia DOIS Esc pra
    // limpar tudo, ver `docs/27-analise-critica-fios-vs-auditoria-2026-07-11.md`, seção "FSM").
    const hadActiveTool = placingTypeId !== null || state.pendingConnection !== undefined;
    cancelActiveTool();
    if (hadActiveTool) {
      persistState();
      render();
    }
  }
});

window.addEventListener("keyup", (event) => {
  if (document.activeElement instanceof HTMLInputElement || document.activeElement instanceof HTMLTextAreaElement) {
    return;
  }
  if (handlePushShortcut(event, false)) event.preventDefault();
});

render();
requestAnimationFrame(animateDcMotors);
if (visualRole) {
  // A geometria da janela que hospeda a tela é o que diz ao Host se ela está acoplada, flutuante,
  // maximizada ou em tela cheia, e em qual monitor (docs/61 §6.3).
  watchWebviewGeometry((geometry) => vscode?.postMessage({ version: WEBVIEW_MESSAGE_VERSION, type: "visualGeometry", documentId: visualRole.documentId, geometry }));
  // 1ª pintura já no estado certo (menu, barra, contexto); o `visualState` do Host confirma depois.
  if (visualRole.session && visualRole.window) applyVisualState(visualRole.session, visualRole.window, visualRole.history ?? { canUndo: false, canRedo: false });
}
visualStats.boot.ready = performance.now();
configureSymbolLayers({
  zoom: () => state.viewport.zoom || 1,
  visibleRect: () => canvasElement?.getBoundingClientRect(),
  busy: () => isViewportGestureInProgress() || isInteractiveGestureInProgress(),
});
// Tema trocado: cores e fontes dos símbolos vêm do CSS (variáveis do VS Code no `<html>`, classe no
// `<body>`), então todo bitmap da camada fixa é refeito.
{
  let themeTimer: ReturnType<typeof setTimeout> | undefined;
  const themeObserver = new MutationObserver(() => {
    if (themeTimer !== undefined) clearTimeout(themeTimer);
    themeTimer = setTimeout(() => { themeTimer = undefined; invalidateAllSymbolLayers(); }, 120);
  });
  themeObserver.observe(document.documentElement, { attributes: true, attributeFilter: ["style", "class"] });
  if (document.body) themeObserver.observe(document.body, { attributes: true, attributeFilter: ["class"] });
}
// Bancada de medição (test/e2e/measure-zoom-performance.cjs) liga/desliga e lê contadores.
(window as unknown as { __lasecSymbolLayers?: unknown }).__lasecSymbolLayers = {
  setEnabled: (on: boolean) => { setSymbolLayersEnabled(on); render(); },
  stats: symbolLayerStats,
};
send({ version: WEBVIEW_MESSAGE_VERSION, type: "webviewReady" });

/** docs/70, item 1.4: o Host oferece desligar a aceleração de hardware quando esta Webview desenha
 * com o WARP (Direct3D por software de uma sessão remota sem placa de vídeo). Uma vez por carga. */
function reportRenderEnvironment(): void {
  if (visualRole) return;
  let renderer: string | undefined;
  try {
    const gl = document.createElement("canvas").getContext("webgl");
    if (gl) {
      const info = gl.getExtension("WEBGL_debug_renderer_info");
      renderer = String(gl.getParameter(info ? info.UNMASKED_RENDERER_WEBGL : gl.RENDERER));
      gl.getExtension("WEBGL_lose_context")?.loseContext();
    }
  } catch {
    renderer = undefined;
  }
  vscode?.postMessage({ version: WEBVIEW_MESSAGE_VERSION, type: "renderEnvironment", renderer } satisfies WebviewToHostMessage);
}
window.setTimeout(reportRenderEnvironment, 4000);
