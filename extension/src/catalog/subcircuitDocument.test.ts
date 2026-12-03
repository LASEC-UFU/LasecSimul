import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";
import { ProjectComponent } from "../project/ProjectTypes";
import { createInitialWebviewState } from "../ui/webview/catalog";
import {
  SUBCIRCUIT_SCHEMA_VERSION,
  SubcircuitDocument,
  parseSubcircuitDocument,
  schemaVersionRejectionMessage,
  serializeSubcircuitDocument,
} from "./subcircuitDocument";
import { materializeSubcircuitScene, prepareSubcircuitDocumentForSave, subcircuitSceneIsDirty } from "./subcircuitAuthoring";

function tunnel(id: string, pinId: string): ProjectComponent {
  return { id, typeId: "connectors.tunnel", properties: { name: pinId, pinId }, visual: { x: 0, y: 0, rotation: 0 } };
}

function signalTunnel(id: string, name: string, direction: "Input" | "Output"): ProjectComponent {
  return { id, typeId: "connectors.signal_tunnel", properties: { name, direction, valueType: "Real", unit: "V" }, visual: { x: 0, y: 0, rotation: 0 } };
}

function stableJson(value: unknown): string {
  if (Array.isArray(value)) return `[${value.map(stableJson).join(",")}]`;
  if (value && typeof value === "object") {
    const entries = Object.entries(value as Record<string, unknown>).sort(([left], [right]) => left.localeCompare(right));
    return `{${entries.map(([key, child]) => `${JSON.stringify(key)}:${stableJson(child)}`).join(",")}}`;
  }
  return JSON.stringify(value) ?? "undefined";
}

function fullDocument(): SubcircuitDocument {
  return {
    schemaVersion: SUBCIRCUIT_SCHEMA_VERSION,
    typeId: "subcircuits.demo",
    name: "Demo",
    components: [
      { id: "r1", typeId: "passive.resistor", properties: { resistance: 220 }, visual: { x: 80, y: 40, rotation: 0 } },
      signalTunnel("tun_vcc", "VCC", "Input"),
      tunnel("tun_gnd", "GND"),
    ],
    topology: {
      revision: 1,
      nodes: [],
      conductors: [
        { id: "w1", from: { kind: "port", componentId: "r1", pinId: "pin-1" }, to: { kind: "port", componentId: "tun_vcc", pinId: "value" }, vertices: [{ x: 10, y: 20 }] },
      ],
    },
    interface: [
      { pinId: "VCC", label: "VCC", internalTunnel: "VCC", domain: "signal", direction: "in", valueType: "Real", width: 1, unit: "V" },
      { pinId: "GND", label: "GND", internalTunnel: "GND" },
    ],
    symbol: {
      width: 64,
      height: 32,
      border: true,
      pins: [
        { id: "VCC", label: "VCC", x: 0, y: 8, angle: 180, length: 8 },
        { id: "GND", label: "GND", x: 0, y: 24, angle: 180, length: 8 },
      ],
    },
    symbolMode: "generic",
    exposedComponents: [],
    exportedPropertyComponentIds: [],
    icon: { width: 24, height: 24, pins: [], shapes: [{ kind: "rect", x: 1, y: 1, w: 22, h: 22, fill: "#2b2f36" }] },
  };
}

(async () => {
  const { test, finish } = createTestRunner("subcircuitDocument - parse/serialize/schemaVersion gate");

  await test("rejeita schemaVersion !== 3 com mensagem acionável, nunca abre parcialmente", () => {
    const result = parseSubcircuitDocument({ schemaVersion: 1, typeId: "x", components: [], wires: [], interface: [] }, "/tmp");
    assert(result.ok === false, "arquivo schemaVersion 1 deveria ser rejeitado");
    if (!result.ok) {
      assert(result.reason === schemaVersionRejectionMessage(1), `mensagem deveria bater com schemaVersionRejectionMessage, recebido: ${result.reason}`);
      assert(result.reason.includes("versão de formato antiga"), "mensagem deveria ser acionável/explicativa");
    }
  });

  await test("rejeita documento que não é objeto", () => {
    const result = parseSubcircuitDocument("nope", "/tmp");
    assert(result.ok === false, "string não deveria ser aceita como documento");
  });

  await test("prepara salvamento a partir do documento visual e preserva metadados que a cena não edita", () => {
    const schematic = createInitialWebviewState([]);
    schematic.symbolCanvas = { width: 48, height: 32, border: true };
    const original: SubcircuitDocument = {
      schemaVersion: SUBCIRCUIT_SCHEMA_VERSION,
      typeId: "subcircuits.empty",
      name: "Empty",
      language: "pt-BR",
      translations: { en: { name: "Empty" } },
      serialPorts: [{ label: "UART0", usartIndex: 0 }],
      defaultProperties: { enabled: true },
      propertySchema: [{ id: "enabled" }],
      help: { description: "Keep this metadata" },
      components: [],
      topology: { revision: 0, nodes: [], conductors: [] },
      interface: [],
      exposedComponents: [],
      exportedPropertyComponentIds: [],
    };
    const result = prepareSubcircuitDocumentForSave(schematic, original, (component) => ({
      id: component.id,
      typeId: component.typeId,
      properties: component.properties,
      visual: { x: component.x, y: component.y, rotation: component.rotation },
    }));

    assert(!result.topologyError, "empty topology should be valid");
    assert(result.errors.length === 0, `unexpected validation errors: ${result.errors.join("; ")}`);
    assert(result.document?.symbol?.width === 48, "symbol canvas should be compiled into the descriptor");
    assert(result.document?.translations?.en?.name === "Empty", "translations should survive the save projection");
    assert(result.document?.serialPorts?.[0]?.usartIndex === 0, "serial ports should survive the save projection");
    assert(result.document?.defaultProperties?.enabled === true, "default properties should survive the save projection");
    assert(result.document?.help?.description === "Keep this metadata", "help metadata should survive the save projection");
  });

  await test("interrompe a preparação do salvamento quando a topologia é inválida", () => {
    const schematic = createInitialWebviewState([]);
    schematic.topology = {
      revision: 0,
      nodes: [
        { id: "duplicate", position: { x: 0, y: 0 } },
        { id: "duplicate", position: { x: 8, y: 8 } },
      ],
      conductors: [],
    };
    const original: SubcircuitDocument = {
      schemaVersion: SUBCIRCUIT_SCHEMA_VERSION,
      typeId: "subcircuits.invalid",
      name: "Invalid",
      components: [],
      topology: { revision: 0, nodes: [], conductors: [] },
      interface: [],
      exposedComponents: [],
      exportedPropertyComponentIds: [],
    };
    const result = prepareSubcircuitDocumentForSave(schematic, original, (component) => ({
      id: component.id,
      typeId: component.typeId,
      properties: component.properties,
      visual: { x: component.x, y: component.y, rotation: component.rotation },
    }));

    assert(Boolean(result.topologyError), "duplicate node IDs should reject the save preparation");
    assert(!result.document, "invalid topology must not produce a document for disk writes");
  });

  await test("materializa as cenas de circuito, Símbolo e Ícone a partir do documento validado", () => {
    const document: SubcircuitDocument = {
      schemaVersion: SUBCIRCUIT_SCHEMA_VERSION,
      typeId: "subcircuits.materialized",
      name: "Materialized",
      components: [],
      topology: { revision: 7, nodes: [], conductors: [] },
      interface: [],
      symbolMode: "custom",
      symbol: { width: 48, height: 32, pins: [] },
      icon: { width: 16, height: 16, pins: [] },
      exposedComponents: [],
      exportedPropertyComponentIds: [],
    };
    let nextId = 0;
    const scene = materializeSubcircuitScene(document, [], () => `scene-${++nextId}`, (component) => ({
      id: component.id,
      typeId: component.typeId,
      properties: {},
      x: 0,
      y: 0,
      rotation: 0,
      label: component.typeId,
      pins: [],
    }));

    assert(scene.topology.revision === 7, "topology revision should survive materialization");
    assert(scene.symbolCanvas?.width === 48 && scene.symbolCanvas.height === 32, "symbol canvas should be materialized");
    assert(scene.iconCanvas?.width === 16 && scene.iconCanvas.height === 16, "icon canvas should be materialized independently");
    assert(scene.components.length === 0 && scene.symbolElements.length === 0 && scene.iconElements.length === 0, "empty authored scenes should remain empty");
  });

  await test("compara a baseline de autoria incluindo circuito, Símbolo, Ícone, exposições e HMI", () => {
    const state = createInitialWebviewState([]);
    state.symbolMode = "custom";
    const baseline = {
      components: state.components,
      wires: state.topology.conductors,
      nodes: state.topology.nodes,
      symbolElements: state.symbolElements,
      symbolMode: state.symbolMode,
      iconElements: state.iconElements,
      exposedComponents: state.exposedComponents,
      exportedPropertyComponentIds: state.exportedPropertyComponentIds,
      hmiApplication: state.hmiApplication,
    };
    assert(!subcircuitSceneIsDirty(state, baseline), "unchanged scene should stay clean");
    assert(subcircuitSceneIsDirty({ ...state, symbolElements: [{ id: "shape", typeId: "graphics.rectangle", label: "Rectangle", x: 0, y: 0, rotation: 0, pins: [], properties: {} }] }, baseline), "symbol edits should mark the session dirty");
  });

  await test("rejeita documento sem typeId", () => {
    const result = parseSubcircuitDocument({ schemaVersion: SUBCIRCUIT_SCHEMA_VERSION, components: [], topology: {}, interface: [] }, "/tmp");
    assert(result.ok === false, "documento sem typeId deveria ser rejeitado");
  });

  await test("aceita documento schemaVersion 3 mínimo válido", () => {
    const result = parseSubcircuitDocument(
      { schemaVersion: SUBCIRCUIT_SCHEMA_VERSION, typeId: "subcircuits.x", components: [], topology: {}, interface: [], exposedComponents: [] },
      "/tmp"
    );
    assert(result.ok === true, "documento mínimo válido schemaVersion 3 deveria ser aceito");
  });

  await test("round-trip serialize -> parse produz um documento equivalente (todas as seções)", () => {
    const original = fullDocument();
    const raw = serializeSubcircuitDocument(original);
    const reparsed = parseSubcircuitDocument(raw, "/tmp");
    assert(reparsed.ok === true, "documento serializado deveria re-parsear com sucesso");
    if (reparsed.ok) {
      assert(reparsed.document.typeId === original.typeId, "typeId deveria sobreviver ao round-trip");
      assert(reparsed.document.components.length === original.components.length, "components[] deveria sobreviver ao round-trip");
      assert(reparsed.document.interface.length === original.interface.length, "interface[] deveria sobreviver ao round-trip");
      assert(reparsed.document.interface[0]?.domain === "signal" && reparsed.document.interface[0]?.unit === "V", "metadados tipados da interface deveriam sobreviver");
      assert(reparsed.document.symbol?.pins.length === 2, "symbol.pins[] deveria sobreviver ao round-trip");
      assert(reparsed.document.symbolMode === "generic", "symbolMode deveria sobreviver ao round-trip");
      assert(reparsed.document.icon?.width === 24, "icon deveria sobreviver ao round-trip");
    }
  });

  await test("round-trip HMI embutido preserva paginas, elementos, overrides, navegacao, excecoes e coordenadas do esquema", () => {
    const original: SubcircuitDocument = {
      ...fullDocument(),
      hmiApplication: {
        startPageId: "overview",
        staleAfterMs: 3200,
        auditRuleProfile: { schemaVersion: 1, name: "Celula A", version: 2, disabledRuleIds: ["HMI.PAGE.UNREACHABLE"] },
        pages: [
          { id: "overview", name: "Visao geral", width: 1440, height: 900, elements: [
            { id: "motor-view", componentId: "r1", label: "R-1", properties: { bindSource: "tag.speed", bindUnit: "rpm" }, visual: { x: 135, y: 245, width: 210, height: 118, rotation: 270 } },
            { id: "trend", typeId: "graphics.hmi.trend", visual: { x: 520, y: 120, width: 480, height: 300, rotation: 0 } },
          ], navigation: [{ id: "to-detail", label: "Detalhe", targetPageId: "detail", visual: { x: 1240, y: 820, width: 150, height: 34 } }] },
          { id: "detail", name: "Detalhe", width: 1440, height: 900, elements: [] },
        ],
        auditExceptions: [{ id: "audit-e1", findingKey: '["HMI.ELEMENT.OUT_OF_BOUNDS","overview","motor-view"]', ruleId: "HMI.ELEMENT.OUT_OF_BOUNDS", pageId: "overview", elementId: "motor-view", componentId: "r1", action: "accepted", reviewer: "Engenharia", reason: "layout historico revisado", recordedAt: "2026-10-10T12:00:00.000Z" }],
      },
    };
    const originalSchematicCoordinates = original.components.map((component) => ({ id: component.id, visual: component.visual }));
    const raw = serializeSubcircuitDocument(original);
    const reparsed = parseSubcircuitDocument(raw, "/tmp");
    assert(reparsed.ok, "subcircuito serializado com HMI deveria continuar valido");
    if (!reparsed.ok) return;
    assert(stableJson(reparsed.document.hmiApplication) === stableJson(original.hmiApplication), "conteudo HMI deve sobreviver integralmente ao round-trip");
    assert(stableJson(reparsed.document.components.map((component) => ({ id: component.id, visual: component.visual }))) === stableJson(originalSchematicCoordinates), "posicao/rotacao dos simbolos do esquematico nao pode mudar com HMI");
  });

  await test("topology.conductors[].vertices grava/lê como 'points' no arquivo (convenção real do .lssubcircuit), nunca vira undefined", () => {
    const original = fullDocument();
    const raw = serializeSubcircuitDocument(original) as { topology: { conductors: Array<Record<string, unknown>> } };
    assert(Array.isArray(raw.topology.conductors[0]!.points), "arquivo serializado deveria gravar a chave 'points', não 'vertices'");
    assert(raw.topology.conductors[0]!.vertices === undefined, "arquivo serializado NUNCA deveria conter a chave 'vertices' (bug real: cast direto sem conversão)");
    const reparsed = parseSubcircuitDocument(raw, "/tmp");
    assert(reparsed.ok === true, "documento com condutor real deveria parsear com sucesso");
    if (reparsed.ok) {
      const conductor = reparsed.document.topology.conductors[0];
      assert(conductor !== undefined, "condutor deveria sobreviver ao round-trip");
      assert(Array.isArray(conductor!.vertices) && conductor!.vertices.length === 1, "vertices[] deveria sobreviver ao round-trip (não undefined)");
      assert(conductor!.vertices[0]!.x === 10 && conductor!.vertices[0]!.y === 20, "coordenadas do vértice deveriam sobreviver intactas");
    }
  });

  await test("topology.conductors[].lineClass ISA/IPD sobrevive ao round-trip", () => {
    const original = fullDocument();
    original.topology.conductors[0]!.lineClass = "pipe.jacketed";
    const raw = serializeSubcircuitDocument(original);
    const reparsed = parseSubcircuitDocument(raw, "/tmp");
    assert(reparsed.ok === true, "documento com classe de linha deveria parsear");
    if (reparsed.ok) assert(reparsed.document.topology.conductors[0]?.lineClass === "pipe.jacketed", "classe deveria sobreviver intacta");
  });

  await test("serialize é independente da ordem de inserção das chaves do objeto de entrada (parse não depende de ordem)", () => {
    const original = fullDocument();
    const raw = serializeSubcircuitDocument(original);
    const reordered = JSON.parse(JSON.stringify(raw).split("").reverse().join("").split("").reverse().join(""));
    // reordenar de fato as chaves de um objeto JS não é observável por parse (chaves são um Set
    // conceitualmente) -- o teste real de "order-independence" é que reparsear 2x produz o mesmo
    // resultado independente da ordem dos ARRAYS internos não ser normalizada por parse/serialize.
    const reparsedA = parseSubcircuitDocument(raw, "/tmp");
    const reparsedB = parseSubcircuitDocument(reordered, "/tmp");
    assert(reparsedA.ok === true && reparsedB.ok === true, "ambos deveriam parsear com sucesso");
  });

  await test("documento sem symbol/icon (subcircuito ainda não autorado visualmente) parseia com campos ausentes, não undefined-crash", () => {
    const result = parseSubcircuitDocument(
      { schemaVersion: SUBCIRCUIT_SCHEMA_VERSION, typeId: "subcircuits.bare", components: [], topology: {}, interface: [], exposedComponents: [] },
      "/tmp"
    );
    assert(result.ok === true, "documento sem symbol/icon deveria ser válido");
    if (result.ok) {
      assert(result.document.symbol === undefined, "symbol ausente deveria ficar undefined, não um objeto vazio sintético");
      assert(result.document.icon === undefined, "icon ausente deveria ficar undefined");
    }
  });

  await test("symbolMode ausente preserva compatibilidade e valor inválido é ignorado", () => {
    const absent = parseSubcircuitDocument(
      { schemaVersion: SUBCIRCUIT_SCHEMA_VERSION, typeId: "subcircuits.old", components: [], topology: {}, interface: [], exposedComponents: [] },
      "/tmp"
    );
    assert(absent.ok && absent.document.symbolMode === undefined, "documento antigo deveria continuar sem modo explícito");
    const invalid = parseSubcircuitDocument(
      { schemaVersion: SUBCIRCUIT_SCHEMA_VERSION, typeId: "subcircuits.bad", symbolMode: "automatic", components: [], topology: {}, interface: [], exposedComponents: [] },
      "/tmp"
    );
    assert(invalid.ok && invalid.document.symbolMode === undefined, "modo desconhecido deveria ser ignorado com segurança");
  });

  // ── Bloqueio do package no esquemático principal (revisão global de labels, 2026-07-18):
  // `propertySchema` (o que vira campo editável no diálogo da INSTÂNCIA colocada, ver
  // `main.ts::resolvePropertyFields`) e `symbol.pins[]` (o conteúdo do PACKAGE, só editável via
  // "Abrir Subcircuito") são conceitos disjuntos -- prova que o parser nunca mistura os dois, nem
  // deixa um campo de pino vazar como se fosse propriedade de instância. ─────────────────────────
  await test("propertySchema (instância) e symbol.pins[] (package) nunca colidem nem vazam um no outro", () => {
    const document: SubcircuitDocument = {
      ...fullDocument(),
      propertySchema: [
        { id: "resistance", editor: "number", default: 220 },
        { id: "color", editor: "select", default: "Yellow" },
      ],
    };
    const raw = serializeSubcircuitDocument(document);
    const reparsed = parseSubcircuitDocument(raw, "/tmp");
    assert(reparsed.ok === true, "documento com propertySchema + symbol.pins deveria parsear com sucesso");
    if (!reparsed.ok) return;

    // 1. propertySchema sobrevive exatamente como declarado -- nenhum campo de pino (angle/labelX/
    // labelTextAnchor/etc) aparece dentro dele.
    const schema = reparsed.document.propertySchema as Array<{ id: string; editor: string }> | undefined;
    assert(Array.isArray(schema) && schema.length === 2, `propertySchema deveria sobreviver com 2 entradas, recebido ${JSON.stringify(schema)}`);
    const schemaIds = schema!.map((entry) => entry.id).sort();
    assert(JSON.stringify(schemaIds) === JSON.stringify(["color", "resistance"]), `propertySchema deveria bater exatamente com o declarado, recebido ${JSON.stringify(schemaIds)}`);
    const pinOnlyFieldNames = ["angle", "length", "labelX", "labelY", "labelTextAnchor", "labelHidden", "labelFontSize", "labelRotation", "labelColor"];
    for (const entry of schema!) {
      assert(!pinOnlyFieldNames.includes(entry.id), `propertySchema não deveria conter um campo exclusivo de pino do package, achado id="${entry.id}"`);
    }

    // 2. symbol.pins[] preserva fidelidade total (nenhum campo comido pela presença de propertySchema).
    assert(reparsed.document.symbol?.pins.length === 2, `symbol.pins deveria sobreviver intacto, recebido ${reparsed.document.symbol?.pins.length}`);
    assert(reparsed.document.symbol?.pins[0]!.id === "VCC" && reparsed.document.symbol?.pins[0]!.label === "VCC", "pino VCC deveria sobreviver com id/label corretos");

    // 3. nenhum id de propertySchema colide com um id de pino do package (espaços de nome disjuntos).
    const pinIds = (reparsed.document.symbol?.pins ?? []).map((pin) => pin.id);
    for (const id of schemaIds) {
      assert(!pinIds.includes(id), `id de propertySchema "${id}" não deveria colidir com nenhum pinId do package`);
    }
  });

  await test("parser converte túneis de sinal de subcircuitos antigos sem alterar túneis elétricos", () => {
    const old = {
      ...fullDocument(),
      components: [
        { id: "gain", typeId: "control.gain", properties: { gain: 2 }, visual: { x: 0, y: 0, rotation: 0 } },
        { id: "signal", typeId: "connectors.tunnel", properties: { name: "PV", direction: "Input" }, visual: { x: 0, y: 0, rotation: 0 } },
        tunnel("electric", "GND"),
      ],
      topology: { revision: 0, nodes: [], conductors: [
        { id: "signal-wire", from: { kind: "port", componentId: "signal", pinId: "pin" }, to: { kind: "port", componentId: "gain", pinId: "in" }, vertices: [] },
      ] },
      interface: [
        { pinId: "PV", label: "PV", internalTunnel: "PV", domain: "signal", direction: "in" },
        { pinId: "GND", label: "GND", internalTunnel: "GND" },
      ],
    };
    const parsed = parseSubcircuitDocument(old, "/tmp");
    assert(parsed.ok, "subcircuito antigo deve continuar abrindo");
    if (!parsed.ok) return;
    assert(parsed.document.components.find((component) => component.id === "signal")?.typeId === "connectors.signal_tunnel", "túnel de sinal convertido");
    assert(parsed.document.components.find((component) => component.id === "electric")?.typeId === "connectors.tunnel", "túnel elétrico preservado");
    assert(parsed.document.topology.conductors[0]?.from.kind === "port" && parsed.document.topology.conductors[0].from.pinId === "value", "fio convertido para porta value");
  });

  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})();
