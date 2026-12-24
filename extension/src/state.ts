import * as vscode from "vscode";
import { CoreClient } from "./ipc/CoreClient";
import { CoreProcess } from "./ipc/CoreProcess";
import { SchematicPanel } from "./ui/panels/SchematicPanel";
import { createInitialWebviewState } from "./ui/webview/catalog";
import { WebviewProjectState } from "./ui/webview/model";
import { SimulationStatus } from "./ui/webview/messages";
import { ComponentPaletteViewProvider } from "./ui/views/ComponentPaletteViewProvider";
import { PropertyInspectorViewProvider } from "./ui/views/PropertyInspectorViewProvider";
import { TrustStore } from "./trust/TrustStore";
import { ProjectSerializer } from "./project/ProjectSerializer";
import { SubcircuitDocument } from "./catalog/subcircuitDocument";
import type { VisualDocument } from "./ui/webview/visualDocument";

/** Estado mutável de nível de módulo de `extension.ts`, extraído (EX-9,
 * .spec/archive/legacy-v2/lasecsimul-native-devices.spec) pra um objeto único importável por outros módulos de
 * domínio (`catalog/registeredSources.ts` não precisa disto -- só lê `extensionPath` por parâmetro
 * -- mas `core/coreLifecycle.ts` e futuros módulos de domínio precisam ESCREVER estes campos).
 * `export let X` do ES module só permite ao módulo QUE DECLAROU reatribuir `X`; um objeto exportado
 * por `const` não tem essa restrição pras suas PROPRIEDADES -- qualquer módulo importador pode fazer
 * `state.coreClient = x`, só não pode fazer `state = outroObjeto`. Por isso um objeto único em vez de
 * `let` soltos por campo. */
export const state = {
  coreProc: undefined as CoreProcess | undefined,
  coreClient: undefined as CoreClient | undefined,
  /** Responder mDNS host-side para o modo de rede "isolated" (SLIRP): resolve
   * `<host>.local` -> 127.0.0.1 no mesmo PC quando o ESP32 fica atrás do NAT do
   * QEMU. `undefined` fora do modo isolado (ou se os sockets não subiram). Ver
   * `network/mdnsResponder.ts`. É recriado a cada `launchCoreProcess`. */
  mdnsResponder: undefined as import("./network/mdnsResponder").MdnsResponderHandle | undefined,
  /** Resolve quando o carregamento inicial das bibliotecas de dispositivo no Core (ver
   * `extension.ts::activate`, `refreshUnifiedCatalogState(true, ...)`) termina -- inclui subcircuitos
   * empacotados como `subcircuits.esp32_devkitc_v4` (`subcircuits/library.json`). `activate()` dispara
   * essa carga de forma assíncrona sem bloquear a ativação, mas `rebuildCoreFromSchematicStateNow`
   * (disparado independentemente pelo `resolveCustomEditor` do VS Code ao restaurar a aba do projeto)
   * pode rodar ANTES dela terminar -- corrida real encontrada 2026-07-19: `addComponent` pro wrapper
   * de subcircuito falha com "Unknown component typeId" nessa janela, e como a falha é só logada (não
   * repetida), o bloco fica sem `coreInstanceIdByComponentId`, todos os fios que tocam nele são
   * descartados em silêncio, e a simulação roda "rápida" só porque o MCU ficou desconectado do resto
   * do circuito. `rebuildCoreFromSchematicStateNow` espera esta promise antes de recriar componentes.
   * `undefined` == ainda não chamado (mesmo tratamento de ausência que os mapas abaixo). */
  catalogReadyPromise: undefined as Promise<void> | undefined,
  schematicPanel: undefined as SchematicPanel | undefined,
  schematicState: createInitialWebviewState() as WebviewProjectState,
  /** Telas HMI do PROJETO raiz (documentos visuais, docs/62 §4). Ficam fora de `schematicState` de
   * propósito: abrir um subsistema troca `schematicState` pelo documento interno e o restaura ao
   * voltar (`restoreOuterCircuitFromSession`); uma tela editada nesse meio-tempo numa janela própria
   * não pode ser desfeita por essa troca (docs/60 §6). */
  visualDocuments: [] as VisualDocument[],
  /** Destinos ADICIONAIS do tique de telemetria além do esquemático (Painéis Visuais, docs/62 §3.3):
   * a simulação segue publicando com o esquemático fechado se houver uma tela aberta. */
  runtimeSinks: new Set<{ postRuntime(message: unknown): void }>(),
  currentProjectFilePath: undefined as string | undefined,
  simulationStatus: "stopped" as SimulationStatus,
  paletteViewProvider: undefined as ComponentPaletteViewProvider | undefined,
  propertyInspectorView: undefined as PropertyInspectorViewProvider | undefined,
  extensionContext: undefined as vscode.ExtensionContext | undefined,
  trustStore: undefined as TrustStore | undefined,
  lastSyncedProjectState: undefined as WebviewProjectState | undefined,
  voltageReadoutTimer: undefined as ReturnType<typeof setInterval> | undefined,
  /** Snapshot dos componentes, topologia e aplicação HMI (o que `ProjectSerializer` de fato persiste, ver
   * `ProjectSerializer.ts`/`projectCommands.ts`) tirado logo após um save/load bem-sucedido --
   * comparado contra `schematicState` atual pra decidir se há alteração não salva (`isProjectDirty`
   * em `projectCommands.ts`). `undefined` == projeto novo/vazio ainda sem save nenhum. */
  lastSavedProjectState: undefined as {
    components: WebviewProjectState["components"];
    topology: WebviewProjectState["topology"];
    hmiApplication: WebviewProjectState["hmiApplication"];
    calculusLab: WebviewProjectState["calculusLab"];
  } | undefined,
  /** Pilha de sessões "Abrir Subcircuito" em andamento (ver `extension.ts::
   * openSubcircuitForEditingCommand`/`closeSubcircuitEditorCommand`) -- empilha em vez de um único
   * slot pra suportar abrir um subcircuito DENTRO de outro já em edição. `originalDocument` é o
   * `SubcircuitDocument` já parseado (schemaVersion 3, `catalog/subcircuitDocument.ts`) no momento
   * da abertura -- preserva os campos que a UI ainda não edita (`translations`, `serialPorts`,
   * `folderPath`, `defaultProperties`, `propertySchema`, `help`) sem precisar conhecê-los aqui;
   * `components`/`topology`/`symbol`/`icon`/`exposedComponents` são recompilados a partir da cena
   * VIVA (`state.schematicState`) na hora de gravar, nunca reaproveitados deste snapshot. */
  subcircuitEditingStack: [] as Array<{
    sourceId: string;
    /** Arquivo `.lssubcircuit` gravado ao salvar -- vazio numa definição INTERNA (vai para a tabela). */
    filePath: string;
    /** `"internal"`: definição da tabela do documento de fora; `"external"`: arquivo `.lssubcircuit`. */
    kind: "internal" | "external";
    /** `typeId` da definição interna em edição. */
    definitionTypeId?: string;
    /** Documento dono da tabela `subsystems` neste nível (o `.lssubcircuit` externo, ou o mesmo do
     * nível de fora numa definição interna); `undefined` == projeto aberto. */
    documentFilePath?: string;
    /** Caminho exibido na navegação, do topo até este nível. */
    path: string[];
    originalDocument: SubcircuitDocument;
    outerSchematicState: WebviewProjectState;
    outerProjectFilePath: string | undefined;
    /** Cada cena como ficou logo após abrir a sessão (antes de qualquer edição do usuário) --
     * comparada contra `state.schematicState` atual em `isSubcircuitEditingSessionDirty` pra decidir
     * se há alteração não salva (mesmo princípio de `projectCommands.ts::isProjectDirty`). Após um
     * Ctrl+S bem-sucedido, `saveActiveSchematicCommand` avança estas referências para o snapshot
     * salvo; todo mutador troca o array/objeto, portanto alterações posteriores voltam a divergir. */
    initialComponents: WebviewProjectState["components"];
    initialWires: WebviewProjectState["topology"]["conductors"];
    initialTopologyNodes: WebviewProjectState["topology"]["nodes"];
    initialSymbolElements: WebviewProjectState["symbolElements"];
    initialSymbolMode: NonNullable<WebviewProjectState["symbolMode"]>;
    initialIconElements: WebviewProjectState["iconElements"];
    initialExposedComponents: WebviewProjectState["exposedComponents"];
    initialExportedPropertyComponentIds: WebviewProjectState["exportedPropertyComponentIds"];
    initialHmiApplication: WebviewProjectState["hmiApplication"];
    /** A sessão já foi gravada ao menos uma vez por Ctrl+S sem sair do editor. Ao voltar para o
     * projeto, o catálogo/package precisa ser relido mesmo que não haja mais alterações sujas. */
    savedDuringEditing?: boolean;
  }>,
};

/**
 * componentId da Webview -> instanceId devolvido pelo Core (resposta de "addComponent").
 * Sem entrada == o Core ainda não tem essa instância (typeId sem componente built-in/plugin
 * ainda, ou o Core não está conectado) — quem usa este mapa sempre trata a ausência como
 * "ignora silenciosamente", nunca como erro fatal (ver docs/mvp-limitacoes.md).
 */
export const coreInstanceIdByComponentId = new Map<string, string>();
export const mcuTargetCoreIdByComponentId = new Map<string, string>();
/** Só preenchido pra blocos de subcircuito (`registeredSourceKind === "subcircuit-file"`) -- cada
 * pino de FRONTEIRA do bloco (ex: "GPIO2" do ESP32 DevKitC) é, no Core, na verdade um túnel interno
 * com seu PRÓPRIO instanceId real; `coreInstanceIdByComponentId` guarda só o id "container" do bloco
 * (`kSubcircuitInstanceFlag | rawId`, ver `SimulationSession.cpp`), que NUNCA é um índice válido de
 * componente do Netlist -- usá-lo direto em `connectWire`/`getNodeVoltages` derruba o Core com
 * "invalid vector<bool> subscript" (achado real 2026-07-17: o Core já devolve esse mapeamento em
 * `exposedPins` na resposta de "addComponent", só nunca era lido do lado da Extension). Chave = pinId
 * externo do bloco (mesmo id usado em `WebviewWireModel.from/to.pinId`), valor = {instanceId, pinId}
 * REAIS do túnel interno -- ver `coreLifecycle.ts::resolveWireEndpoint`. */
export const subcircuitBoundaryPinsByComponentId = new Map<string, Record<string, { instanceId: string; pinId: string }>>();
/** Último firmware efetivamente empurrado (`CoreClient.loadMcuFirmware`) por instância REAL do Core --
 * chave é o `instanceId` do MCU (não `componentId`: uma reconstrução -- `rebuildCoreFromSchematicState`
 * -- destrói e recria toda instância, então uma instância nova nunca está aqui e recebe o firmware de
 * novo automaticamente; entradas de instâncias mortas só ficam paradas no mapa, nunca mais batem com
 * nada, sem custo prático de limpar cedo). Usado por `mcuCommands.ts::ensureAllMcuFirmwareUpToDate`
 * (chamado antes de "Run") pra decidir se o `.bin`/`.elf`/`.hex` mudou (mtime+tamanho) desde a última
 * carga -- sem isto, cada Run recarregaria (mata+sobe o processo QEMU de novo) mesmo sem mudança
 * nenhuma no arquivo. */
export const lastLoadedFirmwareByCoreId = new Map<string, { path: string; mtimeMs: number; size: number }>();
/** Monitor serial por USART de um `QemuDevice` -- ao contrário de `serialTerminalManager`
 * (`peripherals.serialterm`, ligado por fio ao pino Tx/Rx real e drenado via `drainUart`), este
 * drena `uart{N}_tx_monitor_hex`/`uart{N}_rx_monitor_hex` (propriedades expostas por
 * `McuComponent::propertyDescriptors()`, Core -- buffer de monitor fora da banda no próprio módulo
 * USART, sem exigir fio nenhum) e renderiza num painel flutuante na própria Webview (ver
 * `renderMcuSerialMonitorWindows`, `main.ts`) -- não um `vscode.OutputChannel` mais, desde a
 * migração pra UI estilo SimulIDE (`SerialMonitor`/`serialmon.cpp` real: painéis Input/Output,
 * Pause, modo de impressão). `label`/`portLabel` ficam cacheados aqui pra re-enviar o status sem
 * precisar re-resolver o componente (ex: ao fechar todos num troca de projeto). `targetCoreId`/
 * `usartIndex` ficam cacheados aqui também (achado 2026-07-22, caixa de envio): a caixa de envio
 * só manda `key` de volta (a Webview não conhece `targetCoreId`/instanceId do Core), então
 * `writeMcuSerialMonitorCommand` precisa achar os dois sem re-resolver o componente (que exigiria
 * repetir a lógica de subcircuito-filho de `openExposedMcuSerialMonitorCommand`). */
export const mcuSerialMonitorByKey = new Map<string, { timer: ReturnType<typeof setInterval>; label: string; portLabel: string; targetCoreId: string; usartIndex: number; canWrite?: boolean }>();
export const projectSerializer = new ProjectSerializer();

/**
 * Deixa a montagem de `state.schematicState` (que carrega o catálogo inteiro) para a primeira vez que
 * alguém o usar. A ativação termina na hora e a paleta aparece; o catálogo é lido logo depois, em
 * segundo plano -- ou imediatamente, se um comando ou a abertura de um projeto precisar dele antes.
 * @param load Atribui o estado inicial a `state.schematicState`.
 */
export function deferSchematicState(load: () => void): void {
  const initial = state.schematicState;
  const settle = (): void => {
    Object.defineProperty(state, "schematicState", { value: initial, writable: true, enumerable: true, configurable: true });
    load();
  };
  Object.defineProperty(state, "schematicState", {
    enumerable: true,
    configurable: true,
    get: () => { settle(); return state.schematicState; },
    set: (value: WebviewProjectState) => { settle(); state.schematicState = value; },
  });
}
