import * as assert from "assert";
import * as fs from "fs/promises";
import * as os from "os";
import * as path from "path";
import { ProjectSerializer, validateHmiApplication } from "../../src/project/ProjectSerializer";
import { createEmptyProject, LS_PROJ_SCHEMA_VERSION } from "../../src/project/ProjectTypes";
import { resolveProjectSourcePaths } from "../../src/project/projectPathPolicy";
import { checkedMcuCreationPayload, validateCheckedMcuConfig } from "../../src/project/checkedMcuProject";

(async () => {
  const serializer = new ProjectSerializer();
  const tmpDir = await fs.mkdtemp(path.join(os.tmpdir(), "lasecsimul-lsproj-"));

  const resolvedSources = resolveProjectSourcePaths(["rtl/counter.vhd", path.join(tmpDir, "absolute.vhd")], tmpDir);
  assert.deepStrictEqual(resolvedSources, [path.join(tmpDir, "rtl", "counter.vhd"), path.join(tmpDir, "absolute.vhd")]);

  const emptyPath = path.join(tmpDir, "empty.lsproj");
  const project = createEmptyProject();
  await serializer.save(emptyPath, project);
  const loaded = await serializer.load(emptyPath);
  assert.strictEqual(loaded.schemaVersion, 2);
  assert.strictEqual(loaded.components.length, 0);
  assert.strictEqual(loaded.wires.length, 0);

  const avr = createEmptyProject();
  const checkedMcu = { profile: "avr-gpio" as const, chipDescriptor: "chips/chip-á.lqchip",
    pins: [{ id: "PB0", x: 0, y: 0 }, { id: "PB5", x: 64, y: 12 }] };
  avr.components.push({ id: "avr-1", typeId: "mcu.checked", properties: {}, checkedMcu,
    visual: { x: 100, y: 200, rotation: 90 } });
  const avrPath = path.join(tmpDir, "avr.lsproj");
  await serializer.save(avrPath, avr);
  const nativeAutoload = { ...checkedMcu, cpuLibrary: "autoload.dll" };
  await assert.rejects(serializer.save(avrPath, { ...avr,
    components: [{ ...avr.components[0]!, checkedMcu: nativeAutoload }],
  }), /Invalid mcu.checked/);
  const restoredAvr = await serializer.load(avrPath);
  assert.deepStrictEqual(restoredAvr.components[0]?.checkedMcu, checkedMcu);
  assert.deepStrictEqual(restoredAvr.components[0]?.visual, avr.components[0]?.visual);
  // The saved descriptor remains relative and follows the relocated project.
  const relocatedDir = path.join(tmpDir, "moved"); await fs.mkdir(relocatedDir);
  const relocatedPath = path.join(relocatedDir, "avr.lsproj"); await fs.copyFile(avrPath, relocatedPath);
  const relocated = (await serializer.load(relocatedPath)).components[0]!.checkedMcu!;
  const absolute = resolveProjectSourcePaths([relocated.chipDescriptor], relocatedDir)[0]!;
  assert.strictEqual(absolute, path.join(relocatedDir, "chips", "chip-á.lqchip"));
  assert.deepStrictEqual(checkedMcuCreationPayload("mcu.checked", { ...relocated, chipDescriptor: absolute }),
    { profile: "avr-gpio", chipDescriptor: absolute });
  // Reject malformed authoring data before sending a creation or loading a DLL.
  for (const invalid of [undefined, null, [], {}, { ...checkedMcu, profile: "other" },
    { ...checkedMcu, chipDescriptor: " " }, { ...checkedMcu, cpuLibrary: "autoload.dll" },
    { ...checkedMcu, pins: [...checkedMcu.pins, checkedMcu.pins[0]] },
    { ...checkedMcu, pins: [{ id: "D13", x: 0, y: 0 }] },
    { ...checkedMcu, pins: [{ id: "PB0", x: Infinity, y: 0 }] }]) {
    assert.throws(() => validateCheckedMcuConfig("mcu.checked", invalid), /Invalid mcu.checked/);
  }
  assert.throws(() => validateCheckedMcuConfig("passive.resistor", checkedMcu), /Invalid mcu.checked/);
  const malformedAvrPath = path.join(tmpDir, "malformed-avr.lsproj");
  const malformedAvr = JSON.parse(await fs.readFile(avrPath, "utf8"));
  delete malformedAvr.components[0].checkedMcu;
  await fs.writeFile(malformedAvrPath, JSON.stringify(malformedAvr));
  await assert.rejects(serializer.load(malformedAvrPath), /Invalid mcu.checked/);

  const samPins = [...Array.from({ length: 30 }, (_, i) => `PA${i}`), ...Array.from({ length: 32 }, (_, i) => `PB${i}`),
    ...Array.from({ length: 30 }, (_, i) => `PC${i + 1}`), ...Array.from({ length: 11 }, (_, i) => `PD${i}`)]
    .map((id, i) => ({ id, x: i % 2 ? 154 : 6, y: 24 * (Math.floor(i / 2) + 1) }));
  const samConfig = { profile: "sam3x-pio-clock" as const, chipDescriptor: "chips/sam.lqchip", pins: samPins };
  const sam = createEmptyProject();sam.components.push({ id: "sam", typeId: "mcu.checked", properties: {}, checkedMcu: samConfig });
  const samFile = path.join(tmpDir, "sam.lsproj");await serializer.save(samFile, sam);
  assert.deepStrictEqual((await serializer.load(samFile)).components[0]!.checkedMcu, samConfig);
  for (const id of ["PA30", "PA31", "PB32", "PC0", "PC31", "PD11", "PE0", "PA00", "PB-1", "D13"]) {
    assert.throws(() => validateCheckedMcuConfig("mcu.checked", { ...samConfig, pins: [{ id, x: 0, y: 0 }] }), /Invalid mcu.checked/);
  }
  for (const value of [{ ...samConfig, cpuLibrary: "autoload.dll" }, { ...samConfig, pins: [...samPins, samPins[0]] },
    { ...samConfig, pins: [{ id: "PB27", x: NaN, y: 0 }] }, { ...samConfig, profile: ["sam3x-pio-clock"] }])
    assert.throws(() => validateCheckedMcuConfig("mcu.checked", value), /Invalid mcu.checked/);

  const controlProject = createEmptyProject();
  controlProject.controlDesignProject = {
    version: 1, domain: "continuous", sampleTime: 0.1, architecture: "nested-inner-feedback", discretizationMethod: "tustin", frequencyUnit: "rad/s", coefficientConvention: "z-descending",
    F: { num: "1", den: "1" }, C: { num: "4", den: "1" },
    G: { num: "1", den: "1, 2, 0" }, plantStateSpace: { A: [[0, 1], [-2, -3]], B: [0, 1], C: [1, 0], D: 0 }, H: { num: "1", den: "1" },
    response: "output", riseStartPercent: 15, riseEndPercent: 85, settlingPercent: 5, nicholsGrid: false, requirements: [{ id: "os", kind: "overshoot", value: 20 }],
    alternatives: [{ name: "PI", color: "#4daafc", controller: { num: "1, 1", den: "1, 0" } }],
    analysisPlots: [{ id: "disturbance-y", name: "Disturbance to output", path: "output", type: "step", visible: false, inputSignal: "plantInputDisturbance", outputSignal: "output" }, { id: "reference-error", name: "Reference to error", path: "error", type: "step", inputSignal: "reference", outputSignal: "error", loopOpening: "feedbackSensor" }, { id: "nested-open", name: "Nested inner opening", path: "output", type: "bode", inputSignal: "reference", outputSignal: "output", loopOpening: "allFeedbackSensors" }, { id: "nested-error", name: "Nested error", path: "innerError", type: "step", inputSignal: "reference", outputSignal: "innerError" }, { id: "disturbance-input", name: "Disturbance to plant input", path: "plantInput", type: "bode", inputSignal: "plantInputDisturbance", outputSignal: "plantInput" }],
    plotOrder: ["time", "bode"], plotVisibility: { time: false }, plotLegendPositions: { "main:rl": [0.75, 0.2], "analysis:reference-error": [0.1, 0.7] }, bodeMagnitudeScale: "linear", bodeMagnitudeUnit: "dB", compensatorDisplayFormat: "coefficients", frequencyScale: "log", rootLocusGrid: true,
    activeAlternative: "",
    sourceBindings: { G: { componentId: "plant-1", typeId: "control.first_order", label: "P1", signature: '["control.first_order",{"gain":2,"tau":3}]', modelSignature: '["2","3, 1"]' } },
  };
  const controlPath = path.join(tmpDir, "control-design.lsproj");
  await serializer.save(controlPath, controlProject);
  assert.deepStrictEqual((await serializer.load(controlPath)).controlDesignProject, controlProject.controlDesignProject,
    "o projeto de controladores deve sobreviver ao salvar e reabrir o .lsproj");

  const discreteControlProject = createEmptyProject();
  discreteControlProject.controlDesignProject = {
    version: 1, domain: "discrete", sampleTime: 0.1, discretizationMethod: "zoh", frequencyUnit: "rad/s", coefficientConvention: "z-inverse",
    F: { num: "1", den: "1" }, C: { num: "0.1", den: "1, -0.9" },
    G: { num: "0.1", den: "1, -0.9" }, H: { num: "1", den: "1" }, response: "output",
    requirements: [{ id: "rho", kind: "poleRadius", value: 0.98, unit: "|z|" }, { id: "upeak", kind: "controlPeak", value: 3, unit: "amplitude", path: "control" }], alternatives: [], activeAlternative: "", plotViewBoxes: { rl: "0 0 640 330" }, bodeMagnitudeScale: "linear", bodeMagnitudeUnit: "dB", compensatorDisplayFormat: "coefficients", frequencyScale: "log", rootLocusGrid: true,
  };
  const discreteControlPath = path.join(tmpDir, "discrete-control-design.lsproj");
  await serializer.save(discreteControlPath, discreteControlProject);
  assert.deepStrictEqual((await serializer.load(discreteControlPath)).controlDesignProject, discreteControlProject.controlDesignProject,
    "discrete domain, Ts, conversion method and plot view must survive save/reopen");

  const auditProject = createEmptyProject();
  const auditHmi = {
    startPageId: "home",
    staleAfterMs: 4500,
    auditRuleProfile: { schemaVersion: 1 as const, name: "Linha A", version: 3, disabledRuleIds: ["HMI.ALARM.VISUAL_ONLY", "plugin.site.rule"] },
    pages: [
      { id: "home", name: "Overview", width: 1280, height: 720, elements: [
        { id: "pump-projection", componentId: "pump-1", label: "P-101", properties: { bindSource: "tag.pressure", bindUnit: "kPa" }, visual: { x: 117, y: 203, width: 184, height: 96, rotation: 90 as const } },
        { id: "trend-independent", typeId: "graphics.hmi.trend", label: "Pressure trend", visual: { x: 420, y: 96, width: 520, height: 240, rotation: 0 as const } },
      ], navigation: [{ id: "nav-detail", label: "Details", targetPageId: "detail", visual: { x: 1080, y: 650, width: 160, height: 36 } }] },
      { id: "detail", name: "Detail", width: 1280, height: 720, elements: [] },
    ],
    auditExceptions: [{ id: "audit-1", findingKey: '["HMI.TEST","home","el1"]', ruleId: "HMI.TEST", pageId: "home", elementId: "el1", action: "accepted" as const, reviewer: "Ana", reason: "Excecao operacional aprovada", recordedAt: "2026-10-10T12:00:00.000Z", expiresAt: "2027-01-01T23:59:59.999Z" }],
  };
  auditProject.components.push({ id: "pump-1", typeId: "instrument.pressure", properties: { range: 0 }, visual: { x: 137, y: 281, rotation: 180 } });
  auditProject.hmiApplication = auditHmi;
  const auditPath = path.join(tmpDir, "audit-exceptions.lsproj");
  await serializer.save(auditPath, auditProject);
  const auditRoundTrip = await serializer.load(auditPath);
  assert.deepStrictEqual(auditRoundTrip.hmiApplication?.pages, auditHmi.pages, "paginas, ids, ordem/camadas, bindings e geometria HMI devem sobreviver sem reposicionamento");
  assert.deepStrictEqual(auditRoundTrip.components.map(({ id, visual }) => ({ id, visual })), [{ id: "pump-1", visual: { x: 137, y: 281, rotation: 180 } }], "round-trip HMI nao pode mudar a geometria dos componentes no projeto");
  assert.strictEqual(auditRoundTrip.hmiApplication?.staleAfterMs, 4500, "politica de stale deve sobreviver ao round-trip");
  assert.deepStrictEqual(auditRoundTrip.hmiApplication?.auditRuleProfile, auditHmi.auditRuleProfile, "perfil versionado e regras extras devem sobreviver ao round-trip");
  assert.deepStrictEqual(auditRoundTrip.hmiApplication?.auditExceptions, auditHmi.auditExceptions, "trilha de excecoes deve sobreviver ao round-trip do projeto");
  assert.throws(() => validateHmiApplication({ ...auditHmi, auditExceptions: [{ ...auditHmi.auditExceptions[0], reviewer: " ", reason: "" }] }), /campos obrigatorios invalidos/);
  assert.throws(() => validateHmiApplication({ ...auditHmi, auditRuleProfile: { ...auditHmi.auditRuleProfile, disabledRuleIds: ["R1", "R1"] } }), /IDs unicos/);

  const invalidSchemaPath = path.join(tmpDir, "invalid-schema.lsproj");
  await fs.writeFile(invalidSchemaPath, JSON.stringify({ ...project, schemaVersion: 999 }), "utf8");
  await assert.rejects(serializer.load(invalidSchemaPath), /schemaVersion incompatível/);

  const bomPath = path.join(tmpDir, "bom.lsproj");
  await fs.writeFile(bomPath, `﻿${JSON.stringify({ ...project, components: [{ id: "c1", typeId: "passive.resistor", properties: {} }] })}`, "utf8");
  const bomLoaded = await serializer.load(bomPath);
  assert.deepStrictEqual(bomLoaded.components.map((component) => component.id), ["c1"], "BOM UTF-8 no início do .lsproj não pode impedir a abertura");

  const invalidComponentPath = path.join(tmpDir, "invalid-component.lsproj");
  await fs.writeFile(
    invalidComponentPath,
    JSON.stringify({
      ...project,
      components: [{ id: "c1", properties: {} }],
    }),
    "utf8"
  );
  await assert.rejects(serializer.load(invalidComponentPath), /typeId ausente/);

  const passiveFixturePath = path.resolve(process.cwd(), "../test/fixtures/projects/basic-passive.lsproj");
  const passive = await serializer.load(passiveFixturePath);
  assert.strictEqual(passive.components.length, 3);
  assert.strictEqual(passive.wires.length, 2);

  const roundTripPath = path.join(tmpDir, "roundtrip.lsproj");
  await serializer.save(roundTripPath, passive);
  const roundTrip = await serializer.load(roundTripPath);
  assert.deepStrictEqual(roundTrip.components.map((component) => component.id), ["r1", "c1", "l1"]);
  assert.deepStrictEqual(roundTrip.wires.map((wire) => wire.id), ["w1", "w2"]);
  assert.deepStrictEqual(roundTrip.topology.conductors.map((wire) => wire.id), ["w1", "w2"]);

  const junctionFree = createEmptyProject();
  junctionFree.components.push({ id: "a", typeId: "test.a", properties: {} }, { id: "b", typeId: "test.b", properties: {} });
  junctionFree.topology = {
    revision: 7,
    nodes: [{ id: "n1", position: { x: 40, y: 24 } }],
    conductors: [
      { id: "w1", from: { kind: "port", componentId: "a", pinId: "out" }, to: { kind: "node", nodeId: "n1" }, vertices: [], lineClass: "process.major" },
      { id: "w2", from: { kind: "node", nodeId: "n1" }, to: { kind: "port", componentId: "b", pinId: "in" }, vertices: [{ x: 60, y: 24 }] },
    ],
  };
  const junctionFreePath = path.join(tmpDir, "junction-free-v2.lsproj");
  await serializer.save(junctionFreePath, junctionFree);
  const junctionFreeRaw = JSON.parse(await fs.readFile(junctionFreePath, "utf8"));
  assert.strictEqual(junctionFreeRaw.components.some((component: { typeId?: string }) => component.typeId === "connectors.junction"), false);
  assert.strictEqual(junctionFreeRaw.topology.nodes[0].id, "n1");
  const junctionFreeRoundTrip = await serializer.load(junctionFreePath);
  assert.strictEqual(junctionFreeRoundTrip.topology.conductors[0]?.lineClass, "process.major", "classe de linha IPD deveria sobreviver ao .lsproj");

  // Regressão: label/showId/showValue precisam sobreviver a um ciclo save→load (ver Épico E do
  // roadmap de pendências — `validateComponent` já dropou esses campos no passado).
  // `locked`/`hiddenByUser` (edição em lote, ver `ui/webview/batchProperties.ts`) seguem o MESMO
  // padrão de `flipH`/`flipV` -- campos top-level novos, precisam sobreviver ao ciclo igual aos
  // demais (rule 12: preservar persistência).
  const labeledProject = createEmptyProject();
  labeledProject.components.push({
    id: "r1",
    typeId: "core.resistor",
    properties: { resistance: 220, __ui_idLabelX: 41, __ui_idLabelY: -19, __ui_idLabelRotation: 90,
      __ui_dialLabelX: 22, __ui_dialLabelY: 51, __ui_dialLabelRotation: 270, __ui_dialLabelColor: "#123456", __ui_dialLabelSize: 14 },
    label: "Resistor-7",
    showId: true,
    showValue: false,
    showDialValue: true,
    flipH: true,
    flipV: false,
    locked: true,
    hiddenByUser: true,
  });
  const labeledPath = path.join(tmpDir, "labeled.lsproj");
  await serializer.save(labeledPath, labeledProject);
  const labeledRoundTrip = await serializer.load(labeledPath);
  assert.strictEqual(labeledRoundTrip.components[0]?.label, "Resistor-7");
  assert.strictEqual(labeledRoundTrip.components[0]?.showId, true);
  assert.strictEqual(labeledRoundTrip.components[0]?.showValue, false);
  assert.strictEqual(labeledRoundTrip.components[0]?.showDialValue, true);
  assert.strictEqual(labeledRoundTrip.components[0]?.flipH, true);
  assert.strictEqual(labeledRoundTrip.components[0]?.flipV, false);
  assert.strictEqual(labeledRoundTrip.components[0]?.locked, true);
  assert.strictEqual(labeledRoundTrip.components[0]?.hiddenByUser, true);
  assert.strictEqual(labeledRoundTrip.components[0]?.properties.__ui_idLabelX, 41, "posição X do label foi perdida");
  assert.strictEqual(labeledRoundTrip.components[0]?.properties.__ui_idLabelY, -19, "posição Y do label foi perdida");
  assert.strictEqual(labeledRoundTrip.components[0]?.properties.__ui_idLabelRotation, 90, "rotação do label foi perdida");
  assert.strictEqual(labeledRoundTrip.components[0]?.properties.__ui_dialLabelX, 22, "posição X do terceiro label foi perdida");
  assert.strictEqual(labeledRoundTrip.components[0]?.properties.__ui_dialLabelRotation, 270, "rotação do terceiro label foi perdida");
  assert.strictEqual(labeledRoundTrip.components[0]?.properties.__ui_dialLabelColor, "#123456", "cor do terceiro label foi perdida");
  assert.strictEqual(labeledRoundTrip.components[0]?.properties.__ui_dialLabelSize, 14, "fonte do terceiro label foi perdida");

  // Projeto sem `locked`/`hiddenByUser` (arquivo salvo antes desta versão) continua carregando --
  // ausente, nunca um default `true` inventado.
  const unlockedProject = createEmptyProject();
  unlockedProject.components.push({ id: "r2", typeId: "core.resistor", properties: { resistance: 100 } });
  const unlockedPath = path.join(tmpDir, "unlocked.lsproj");
  await serializer.save(unlockedPath, unlockedProject);
  const unlockedRoundTrip = await serializer.load(unlockedPath);
  assert.strictEqual(unlockedRoundTrip.components[0]?.locked, undefined);
  assert.strictEqual(unlockedRoundTrip.components[0]?.hiddenByUser, undefined);

  // Edição em lote de `properties[key]` (ex: `color` de vários `graphics.text`, ver
  // `batchProperties.test.ts`) é só mais uma escrita no bag genérico de `properties` -- precisa
  // sobreviver ao ciclo save→load igual qualquer outra propriedade, sem whitelist por typeId.
  const batchColorProject = createEmptyProject();
  batchColorProject.components.push(
    { id: "t1", typeId: "graphics.text", properties: { text: "A", fontSize: 11, color: "#ff0000" } },
    { id: "t2", typeId: "graphics.text", properties: { text: "B", fontSize: 14, color: "#ff0000" } },
  );
  const batchColorPath = path.join(tmpDir, "batch-color.lsproj");
  await serializer.save(batchColorPath, batchColorProject);
  const batchColorRoundTrip = await serializer.load(batchColorPath);
  assert.deepStrictEqual(batchColorRoundTrip.components.map((component) => component.properties.color), ["#ff0000", "#ff0000"]);
  assert.deepStrictEqual(batchColorRoundTrip.components.map((component) => component.properties.fontSize), [11, 14], "fontSize (não editado em lote) deveria continuar individual por componente");

  // `subcircuitRef` (bloco genérico de subcircuito por caminho, ver .spec/archive/legacy-v2/lasecsimul-subcircuits.spec
  // seção 9) precisa sobreviver a save→load igual label/showId/showValue -- é a ÚNICA exceção
  // deliberada à regra "nunca persistir pinos" (lastKnownPinIds), sem ela o componente perderia a
  // identidade elétrica dos fios ao reabrir com o arquivo ausente.
  const subcircuitRefProject = createEmptyProject();
  subcircuitRefProject.components.push({
    id: "sub1",
    typeId: "subcircuits.divisor_5v",
    properties: {},
    visual: { x: 10, y: 20, rotation: 0 },
    subcircuitRef: {
      path: "../subcircuits/divisor_5v.lssubcircuit",
      lastKnownTypeId: "subcircuits.divisor_5v",
      lastKnownPinIds: ["VIN", "VOUT", "GND"],
    },
  });
  const subcircuitRefPath = path.join(tmpDir, "subcircuit-ref.lsproj");
  await serializer.save(subcircuitRefPath, subcircuitRefProject);
  const subcircuitRefRoundTrip = await serializer.load(subcircuitRefPath);
  assert.deepStrictEqual(subcircuitRefRoundTrip.components[0]?.subcircuitRef, {
    path: "../subcircuits/divisor_5v.lssubcircuit",
    lastKnownTypeId: "subcircuits.divisor_5v",
    lastKnownPinIds: ["VIN", "VOUT", "GND"],
  });

  // Subcircuito INCORPORADO (`subcircuitRef.embedded`): o manifesto inteiro viaja no `.lsproj`, junto
  // com as propriedades exportadas da instância (`@interno.prop`) -- o projeto abre sem biblioteca.
  const embeddedManifest = { schemaVersion: 3, typeId: "subcircuits.local.tank", components: [{ id: "c_height", typeId: "control.constant", properties: { value: 3, unit: "m" } }] };
  const embeddedProject = createEmptyProject();
  embeddedProject.components.push({
    id: "tank1",
    typeId: "subcircuits.local.tank",
    properties: { "@c_height.value": 2.5 },
    visual: { x: 0, y: 0, rotation: 0 },
    subcircuitRef: { path: "tank.lssubcircuit", lastKnownTypeId: "subcircuits.local.tank", lastKnownPinIds: ["high", "low"], embedded: embeddedManifest },
  });
  const embeddedPath = path.join(tmpDir, "embedded-subcircuit.lsproj");
  await serializer.save(embeddedPath, embeddedProject);
  const embeddedRoundTrip = await serializer.load(embeddedPath);
  const migratedEmbedded = embeddedRoundTrip.subsystems?.find((entry) => entry.typeId === embeddedRoundTrip.components[0]?.typeId);
  if (!migratedEmbedded) throw new Error("embedded manifest is migrated into the subsystem table");
  assert.strictEqual(embeddedRoundTrip.components[0]?.subcircuitRef, undefined, "instance points at the canonical subsystem definition");
  assert.deepStrictEqual({ schemaVersion: migratedEmbedded.schemaVersion, components: migratedEmbedded.components }, { schemaVersion: embeddedManifest.schemaVersion, components: embeddedManifest.components }, "embedded definition content survives save->load");
  assert.strictEqual(embeddedRoundTrip.components[0]?.properties["@c_height.value"], 2.5, "a propriedade exportada da instância sobrevive a save->load");

  const deviceRefProject = createEmptyProject();
  deviceRefProject.components.push({
    id: "dev1",
    typeId: "external.custom",
    properties: { __ui_idLabelX: 12, __ui_idLabelY: 34 },
    deviceRef: {
      path: "../Externos/Devices/custom.lsdevice",
      lastKnownTypeId: "external.custom",
      lastKnownPinIds: ["a", "b"],
      lastKnownMtimeMs: 1234,
    },
  });
  const deviceRefPath = path.join(tmpDir, "device-ref.lsproj");
  await serializer.save(deviceRefPath, deviceRefProject);
  const deviceRefRoundTrip = await serializer.load(deviceRefPath);
  assert.deepStrictEqual(deviceRefRoundTrip.components[0]?.deviceRef, deviceRefProject.components[0]?.deviceRef);
  assert.deepStrictEqual(deviceRefRoundTrip.components[0]?.properties, deviceRefProject.components[0]?.properties);

  // `fpga` (config VHDL/GHDL de uma instância `digital.generic_fpga`, ver ProjectTypes.ts) precisa
  // sobreviver a save->load igual subcircuitRef/deviceRef acima -- é dado de circuito genuíno
  // (equivalente a firmwarePath do MCU), não um caminho de toolchain (esses nunca são persistidos,
  // ver fpga/fpgaToolchain.ts).
  const fpgaProject = createEmptyProject();
  fpgaProject.components.push({
    id: "fpga1",
    typeId: "digital.generic_fpga",
    properties: {},
    visual: { x: 10, y: 20, rotation: 0 },
    fpga: {
      language: "vhdl",
      backend: "ghdl",
      standard: "08",
      top: "counter",
      sources: ["../vhdl/counter.vhd"],
      ports: [
        { name: "clk", direction: "in", width: 1, downto: true },
        { name: "count", direction: "out", width: 4, downto: true },
      ],
    },
  });
  const fpgaPath = path.join(tmpDir, "fpga.lsproj");
  await serializer.save(fpgaPath, fpgaProject);
  const fpgaRoundTrip = await serializer.load(fpgaPath);
  assert.deepStrictEqual(fpgaRoundTrip.components[0]?.fpga, fpgaProject.components[0]?.fpga);

  // A configuração IEC e o snapshot dos I/Os exportados são dados portáteis do projeto. Estado
  // vivo do worker (watch/force/scan) nunca faz parte deste payload persistido.
  const plcProject = createEmptyProject();
  plcProject.components.push({
    id: "plc1",
    typeId: "plc.instance",
    properties: {},
    visual: { x: 20, y: 30, rotation: 0 },
    plc: {
      iecProjectRef: "../plc/controller.lsplc",
      entryConfiguration: "MainConfiguration",
      artifactRef: "../plc/build/controller.exe",
      expectedArtifactHash: "a".repeat(64),
      exportedIoBindingVersion: 1,
      exportedIo: [
        { ioId: "io-start", name: "start", direction: "input", iecType: "BOOL" },
        { ioId: "io-motor", name: "motor", direction: "output", iecType: "BOOL" },
      ],
    },
  });
  const plcPath = path.join(tmpDir, "plc.lsproj");
  await serializer.save(plcPath, plcProject);
  const plcRoundTrip = await serializer.load(plcPath);
  assert.deepStrictEqual(plcRoundTrip.components[0]?.plc, plcProject.components[0]?.plc);
  const plcRaw = JSON.parse(await fs.readFile(plcPath, "utf8"));
  assert.strictEqual(plcRaw.components[0].plc.forcedValues, undefined);
  assert.strictEqual(plcRaw.components[0].plc.watchValues, undefined);
  assert.strictEqual(plcRaw.components[0].plc.scanState, undefined);

  // O bloco programável sem código também é autoria válida: deve sobreviver ao round-trip sem a
  // chave `fpga` e sem qualquer pinset placeholder persistido.
  const blankFpgaProject = createEmptyProject();
  blankFpgaProject.components.push({
    id: "fpga-blank",
    typeId: "digital.generic_fpga",
    properties: {},
    visual: { x: 30, y: 40, rotation: 0 },
  });
  const blankFpgaPath = path.join(tmpDir, "fpga-blank.lsproj");
  await serializer.save(blankFpgaPath, blankFpgaProject);
  const blankFpgaRoundTrip = await serializer.load(blankFpgaPath);
  assert.strictEqual(blankFpgaRoundTrip.components.length, 1);
  assert.strictEqual(blankFpgaRoundTrip.components[0]?.typeId, "digital.generic_fpga");
  assert.strictEqual(blankFpgaRoundTrip.components[0]?.fpga, undefined);

  // `fpga` malformado (sem `top`/`sources`) é descartado silenciosamente, não quebra o load do
  // resto do componente -- mesma postura de `subcircuitRef` sem `path` (linha ~213 abaixo).
  const malformedFpgaPath = path.join(tmpDir, "fpga-malformed.lsproj");
  const malformedFpgaBase = createEmptyProject();
  await fs.writeFile(malformedFpgaPath, JSON.stringify({
    ...malformedFpgaBase,
    schemaVersion: LS_PROJ_SCHEMA_VERSION,
    components: [{ id: "fpga2", typeId: "digital.generic_fpga", properties: {}, fpga: { standard: "08" } }],
  }));
  const malformedFpgaProject = await serializer.load(malformedFpgaPath);
  assert.strictEqual(malformedFpgaProject.components[0]?.fpga, undefined);

  // Componente normal (sem `subcircuitRef`) continua sem o campo depois do load -- nunca inventa um
  // valor default pra quem nunca teve essa referência.
  assert.strictEqual(labeledRoundTrip.components[0]?.subcircuitRef, undefined);

  // Propriedades de medidores são um mapa aberto e devem sobreviver sem whitelist por typeId.
  const meterProject = createEmptyProject();
  const meterProperties: Record<string, Record<string, string | number | boolean>> = {
    "meters.oscope": { filter: 0.27, autoScale: false, tracks: 3, sampleIntervalNs: 12345,
      timebase: 0.002, trigger: "channel2", offset: -1.25, channel1Color: "#12ab34", tunnels: "CLK,DATA,," },
    "meters.probe": { threshold: 1.8, negativeThreshold: 0.7, showVolt: false, pauseOnChange: true },
    "meters.logic_analyzer": { thresholdRising: 3.1, thresholdFalling: 1.4, sampleIntervalNs: 3210, tunnels: "D0,D1,D2,,,,," },
    "meters.freqmeter": { filter: 0.42 },
    "meters.ampmeter": { resistance: 0.015 },
    "instruments.voltmeter": { unit: "mV", gain: 1000, min: -2500, max: 2500 },
  };
  for (const [typeId, properties] of Object.entries(meterProperties)) {
    meterProject.components.push({ id: `meter-${meterProject.components.length}`, typeId, properties });
  }
  const metersPath = path.join(tmpDir, "meters-roundtrip.lsproj");
  await serializer.save(metersPath, meterProject);
  const metersRoundTrip = await serializer.load(metersPath);
  for (const component of metersRoundTrip.components) {
    assert.deepStrictEqual(component.properties, meterProperties[component.typeId], `${component.typeId} perdeu propriedades no round-trip`);
  }

  const geometryProject = createEmptyProject();
  const geometryTypes = ["active.diode", "active.zener", "active.opamp", "active.comparator",
    "active.volt_regulator", "passive.potentiometer", "passive.resistor_dip"];
  geometryTypes.forEach((typeId, index) => geometryProject.components.push({
    id: `geometry-${index}`, typeId, properties: {},
    visual: { x: 20 + index * 11, y: 30 + index * 7, rotation: ([0, 90, 180, 270] as const)[index % 4] },
  }));
  const geometryPath = path.join(tmpDir, "geometry-roundtrip.lsproj");
  await serializer.save(geometryPath, geometryProject);
  const geometryRoundTrip = await serializer.load(geometryPath);
  assert.deepStrictEqual(geometryRoundTrip.components.map((component) => component.visual),
    geometryProject.components.map((component) => component.visual), "posição/rotação geométrica mudou após salvar e reabrir");

  // `subcircuitRef` sem `path` (malformado) é ignorado, não quebra o load do resto do componente.
  const malformedRefPath = path.join(tmpDir, "malformed-subcircuit-ref.lsproj");
  await fs.writeFile(
    malformedRefPath,
    JSON.stringify({
      ...createEmptyProject(),
      components: [{ id: "sub1", typeId: "subcircuits.divisor_5v", properties: {}, subcircuitRef: { lastKnownTypeId: "x" } }],
    }),
    "utf8"
  );
  const malformedRefLoaded = await serializer.load(malformedRefPath);
  assert.strictEqual(malformedRefLoaded.components[0]?.subcircuitRef, undefined);

  // Ausência completa dos campos (projeto salvo antes desta versão) não deve quebrar o load.
  const legacyPath = path.join(tmpDir, "legacy.lsproj");
  await fs.writeFile(
    legacyPath,
    JSON.stringify({
      ...createEmptyProject(),
      components: [{ id: "r1", typeId: "core.resistor", properties: {} }],
    }),
    "utf8"
  );
  const legacyLoaded = await serializer.load(legacyPath);
  assert.strictEqual(legacyLoaded.components[0]?.label, undefined);
  assert.strictEqual(legacyLoaded.components[0]?.showId, undefined);
  assert.strictEqual(legacyLoaded.components[0]?.showValue, undefined);

  const dualTunnelPath = path.join(tmpDir, "legacy-dual-tunnel.lsproj");
  await fs.writeFile(dualTunnelPath, JSON.stringify({
    ...createEmptyProject(),
    components: [
      { id: "gain", typeId: "control.gain", properties: { gain: 2 } },
      { id: "signal", typeId: "connectors.tunnel", properties: { name: "PV" } },
      { id: "electric", typeId: "connectors.tunnel", properties: { name: "GND" } },
    ],
    topology: { revision: 0, nodes: [], conductors: [
      { id: "s", from: { kind: "port", componentId: "signal", pinId: "pin" },
        to: { kind: "port", componentId: "gain", pinId: "in" }, vertices: [] },
    ] },
  }), "utf8");
  const migratedTunnelProject = await serializer.load(dualTunnelPath);
  assert.strictEqual(migratedTunnelProject.components.find((component) => component.id === "signal")?.typeId, "connectors.signal_tunnel");
  assert.strictEqual(migratedTunnelProject.components.find((component) => component.id === "electric")?.typeId, "connectors.tunnel");
  assert.strictEqual(migratedTunnelProject.wires[0]?.from.pinId, "value");

  // Batch headless de todo .lsproj em test/fixtures/projects/ (Épico I do roadmap de pendências):
  // qualquer fixture nova adicionada ali já é coberta automaticamente, sem precisar editar este
  // arquivo -- convenção de nome decide a expectativa ("invalid" no nome == deveria rejeitar).
  const fixturesDir = path.resolve(process.cwd(), "../test/fixtures/projects");
  const fixtureFiles = (await fs.readdir(fixturesDir)).filter((name) => name.endsWith(".lsproj"));
  assert.ok(fixtureFiles.length > 0, "deveria haver ao menos um fixture .lsproj pra cobrir no batch");
  for (const fileName of fixtureFiles) {
    const fixturePath = path.join(fixturesDir, fileName);
    const expectInvalid = fileName.toLowerCase().includes("invalid");
    if (expectInvalid) {
      await assert.rejects(serializer.load(fixturePath), `fixture "${fileName}" deveria ser rejeitado no load`);
    } else {
      await serializer.load(fixturePath); // lança (e falha o teste) se não conseguir carregar
    }
  }
  console.log(`Batch headless: ${fixtureFiles.length} fixture(s) de test/fixtures/projects/ verificado(s).`);
})();
