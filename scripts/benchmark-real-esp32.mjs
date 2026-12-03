import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { createRequire } from "node:module";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, "..");
const runtimeRepo = process.env.LASECSIMUL_BENCHMARK_RUNTIME_REPO
  ? path.resolve(process.env.LASECSIMUL_BENCHMARK_RUNTIME_REPO)
  : repo;
const require = createRequire(import.meta.url);
const { CoreClient } = require(path.join(repo, "extension", "out", "ipc", "CoreClient.js"));

const projectPath = process.argv[2] ??
  "G:\\Meu Drive\\Josue\\02 AulasUFU\\01 Aulas_ININD1\\Pratica\\EININDI01_GitHub_VSCode_PIO\\lasecSimul\\blinkLed.lsproj";
const firmwarePath = process.argv[3] ??
  "G:\\Meu Drive\\Josue\\02 AulasUFU\\01 Aulas_ININD1\\Pratica\\EININDI01_GitHub_VSCode_PIO\\lasecSimul\\merged.bin";
const durationMs = Number(process.argv[4] ?? 5000);
const fixedVirtualNs = Number(process.env.LASECSIMUL_BENCHMARK_FIXED_VIRTUAL_NS ?? 0);
const warmupVirtualNs = Number(process.env.LASECSIMUL_BENCHMARK_WARMUP_VIRTUAL_NS ?? 0);
const sampleIntervalMs = Number(process.env.LASECSIMUL_BENCHMARK_SAMPLE_INTERVAL_MS ?? 250);
const corePath = process.argv[5] ?? path.join(repo, "core", "build", "Release", "lasecsimul-core.exe");
const profiling = process.argv[6] !== "false";
const realTimeRate = Number(process.argv[7] ?? 0);
const gdbPort = Number(process.env.LASECSIMUL_BENCHMARK_GDB_PORT ?? 0);
const qemuPath = process.env.LASECSIMUL_BENCHMARK_QEMU_PATH ??
  path.join(runtimeRepo, "devices", "qemu-esp32", "bin", "qemu-system-xtensa.exe");
const subcircuitPath = path.join(runtimeRepo, "subcircuits", "esp32_devkitc_v4.lssubcircuit");

async function sha256File(filePath) {
  const hash = createHash("sha256");
  for await (const chunk of fs.createReadStream(filePath)) hash.update(chunk);
  return hash.digest("hex");
}

function readCmakeProvenance() {
  const cachePath = path.resolve(path.dirname(corePath), "..", "CMakeCache.txt");
  if (!fs.existsSync(cachePath)) return { cachePath, available: false };
  const cache = fs.readFileSync(cachePath, "utf8");
  const value = (key) => cache.match(new RegExp(`^${key}:[^=]+=([^\\r\\n]*)`, "m"))?.[1] ?? null;
  const generatorInstance = value("CMAKE_GENERATOR_INSTANCE");
  const vcVersionFile = generatorInstance
    ? path.join(generatorInstance, "VC", "Auxiliary", "Build", "Microsoft.VCToolsVersion.default.txt")
    : null;
  const vcToolsVersion = process.env.VCToolsVersion ??
    (vcVersionFile && fs.existsSync(vcVersionFile) ? fs.readFileSync(vcVersionFile, "utf8").trim() : null);
  const discoveredCompiler = generatorInstance && vcToolsVersion
    ? path.join(generatorInstance, "VC", "Tools", "MSVC", vcToolsVersion, "bin", "Hostx64", "x64", "cl.exe")
    : null;
  return {
    cachePath: path.resolve(cachePath),
    available: true,
    generator: value("CMAKE_GENERATOR"),
    generatorInstance,
    generatorPlatform: value("CMAKE_GENERATOR_PLATFORM"),
    generatorToolset: value("CMAKE_GENERATOR_TOOLSET"),
    cxxCompiler: value("CMAKE_CXX_COMPILER") ??
      (discoveredCompiler && fs.existsSync(discoveredCompiler) ? discoveredCompiler : null),
    buildProgram: value("CMAKE_MAKE_PROGRAM"),
    buildConfiguration: path.basename(path.dirname(corePath)),
    availableConfigurations: value("CMAKE_CONFIGURATION_TYPES"),
    vcToolsVersion,
    visualStudioVersion: process.env.VisualStudioVersion ?? null,
    windowsSdkVersion: process.env.WindowsSDKVersion ?? null,
  };
}

function readDefine(filePath, name) {
  const text = fs.readFileSync(filePath, "utf8");
  const match = text.match(new RegExp(`^\\s*#define\\s+${name}\\s+(\\d+)`, "m"));
  return match ? Number(match[1]) : null;
}

function readProtocolVersion() {
  const text = fs.readFileSync(path.join(repo, "extension", "src", "ipc", "protocol.ts"), "utf8");
  const match = text.match(/^export const PROTOCOL_VERSION = (\d+);/m);
  return match ? Number(match[1]) : null;
}

async function collectProvenance(qemuLogs, runtimeIdentity) {
  const inputs = {
    project: projectPath,
    firmware: firmwarePath,
    core: corePath,
    qemu: qemuPath,
    subcircuit: subcircuitPath,
    deviceLibrary: path.join(runtimeRepo, "devices", "library.json"),
    mcuAdapterLibrary: path.join(runtimeRepo, "mcu-adapters", "library.json"),
  };
  const files = {};
  for (const [name, filePath] of Object.entries(inputs)) {
    files[name] = { path: path.resolve(filePath), sha256: await sha256File(filePath) };
  }
  return {
    capturedAt: new Date().toISOString(),
    command: process.argv,
    node: process.version,
    runtimeIdentity,
    host: {
      platform: process.platform,
      architecture: process.arch,
      release: os.release(),
      cpuModel: os.cpus()[0]?.model ?? null,
      logicalCpus: os.cpus().length,
      totalMemoryBytes: os.totalmem(),
    },
    toolchain: readCmakeProvenance(),
    protocol: {
      ipc: readProtocolVersion(),
      deviceAbi: {
        major: readDefine(path.join(repo, "core", "include", "lasecsimul", "device_abi.h"), "LSDN_ABI_VERSION_MAJOR"),
        minor: readDefine(path.join(repo, "core", "include", "lasecsimul", "device_abi.h"), "LSDN_ABI_VERSION_MINOR"),
      },
      mcuAbi: {
        major: readDefine(path.join(repo, "core", "include", "lasecsimul", "mcu_abi.h"), "LSDN_MCU_ABI_VERSION_MAJOR"),
        minor: readDefine(path.join(repo, "core", "include", "lasecsimul", "mcu_abi.h"), "LSDN_MCU_ABI_VERSION_MINOR"),
      },
      qemuArenaBuildOverride: process.env.LASECSIMUL_QEMU_ARENA_VERSION ?? null,
      qemuArenaNegotiated: qemuLogs.match(/arena=v(\d+) negotiated/)?.[1] ?? null,
      causalTrace: process.env.LASECSIMUL_CAUSAL_TRACE ?? "off",
      causalTraceFormat: { core: "LSCTRCE1/v2", qemu: "LSCTRCE2" },
    },
    files,
  };
}

for (const required of [projectPath, firmwarePath, corePath, qemuPath, subcircuitPath]) {
  if (!fs.existsSync(required)) throw new Error(`Arquivo obrigatório não encontrado: ${required}`);
}
if (!Number.isFinite(durationMs) || durationMs <= 0) throw new Error("Duração deve ser positiva.");

if (!Number.isFinite(warmupVirtualNs) || warmupVirtualNs < 0) throw new Error("Warmup virtual deve ser não negativa.");
if (!Number.isFinite(sampleIntervalMs) || sampleIntervalMs <= 0) throw new Error("Intervalo de amostragem deve ser positivo.");
const project = JSON.parse(fs.readFileSync(projectPath, "utf8"));
const plotDisconnected = process.env.LASECSIMUL_BENCHMARK_DISCONNECT_PLOT === "1";
if (plotDisconnected) {
  const removed = new Set(project.components.filter((c) => c.typeId === "peripherals.lasecplot").map((c) => c.id));
  project.components = project.components.filter((c) => !removed.has(c.id));
  project.topology.conductors = project.topology.conductors.filter((wire) =>
    !removed.has(wire.from.componentId) && !removed.has(wire.to.componentId));
}
const pipeName = `lasecsimul-real-esp32-${process.pid}-${Date.now()}`;
// E147 (EVIDENCE.md, 2026-09-10): this used to hard-code LASECSIMUL_NETWORK_MODE=isolated,
// silently overriding whatever the caller's own environment requested -- a caller comparing
// network modes (or transport/execution-mode) had no way to know the benchmark was substituting
// its own value. Explicit, defaults to the prior behavior, and always logged so a run's actual
// effective environment is never ambiguous from its own output.
const networkMode = process.env.LASECSIMUL_NETWORK_MODE ?? "isolated";
const effectiveTransport = process.env.LASECSIMUL_MCU_TRANSPORT ?? "(unset -> LEGACY)";
const effectiveTiming = process.env.LASECSIMUL_ESP32_TIMING ?? "(unset -> realtime)";
console.error(`[benchmark-real-esp32] LASECSIMUL_NETWORK_MODE=${networkMode} ` +
  `LASECSIMUL_MCU_TRANSPORT=${effectiveTransport} LASECSIMUL_ESP32_TIMING=${effectiveTiming} ` +
  `core=${corePath} qemu=${qemuPath} subcircuit=${subcircuitPath}`);
const core = spawn(corePath, ["--pipe", pipeName], {
  cwd: repo,
  windowsHide: true,
  env: { ...process.env, LASECSIMUL_NETWORK_MODE: networkMode },
  stdio: ["ignore", "pipe", "pipe"],
});
const coreExit = new Promise((resolve) => core.once("exit", resolve));
let coreLog = "";
core.stdout.on("data", (chunk) => { coreLog += chunk.toString(); });
core.stderr.on("data", (chunk) => { coreLog += chunk.toString(); });

const client = new CoreClient(pipeName, { requestTimeoutMs: 30000 });
const instances = new Map();
let uartTimer;
let uartPollInFlight = false;
let plotUartHex = "";
let directUartHex = "";
const uartTimelineEnabled = process.env.LASECSIMUL_BENCHMARK_UART_TIMELINE === "1";
const uartTimeline = [];
let benchmarkWallOrigin = 0;
const displayTimelineEnabled = process.env.LASECSIMUL_BENCHMARK_DISPLAY_TIMELINE === "1";
const displayFramePayloadEnabled = process.env.LASECSIMUL_BENCHMARK_DISPLAY_FRAME_PAYLOAD === "1";
const displayTimeline = [];
let displayTimer;
let displayPollInFlight = false;
let previousDisplayPayload;
let displayTelemetryGeneration = 0;
// E147-H: independent of UART entirely -- polls any meters.probe component's own voltage
// (Probe::getState() is a single f64 volt reading) on the SAME cheap timer pattern the display
// timeline already uses, to prove or refute whether the firmware's loop() is genuinely toggling
// a GPIO at all, without needing a firmware rebuild or relying on UART as the sole oracle. Off by
// default; enabled via LASECSIMUL_BENCHMARK_PROBE_TRACE=1.
const probeTraceEnabled = process.env.LASECSIMUL_BENCHMARK_PROBE_TRACE === "1";
const ledTraceEnabled = process.env.LASECSIMUL_BENCHMARK_LED_TRACE === "1";
const probeThreshold = Number(process.env.LASECSIMUL_BENCHMARK_PROBE_THRESHOLD ?? 1.65);
const probeTimeline = [];
const directProbeTimeline = [];
const ledVisualTimeline = [];
const ledTimeline = [];
let previousLedVisualState;
let previousLedTraceState;
let previousDirectProbeDigitalState;
let probeTimer;
let ledTimer;
let ledPollInFlight = false;
let ledTelemetryGeneration = 0;
let probePollInFlight = false;
let previousProbeDigitalState;
let probeTelemetryGeneration = 0;
const progress = (label) => console.error(`[benchmark-real-esp32] ${label}`);

function resolveEndpoint(endpoint) {
  // E147-F: a conductor endpoint's `kind` is "port" (componentId/pinId, the only shape this
  // function used to handle) OR "node" (nodeId only, no component -- a junction where multiple
  // wires meet, e.g. two resistors sharing a ground point). blink_led.lsproj is the first
  // fixture this benchmark was pointed at that actually uses junction nodes; resolved separately
  // in main()'s wiring loop below (junction groups get unioned first, then connected via a
  // representative port), so this function only ever sees "port" endpoints now.
  const instance = instances.get(endpoint.componentId);
  if (!instance) throw new Error(`Componente não materializado: ${endpoint.componentId}`);
  if (instance.exposedPins) {
    const exposed = instance.exposedPins[endpoint.pinId];
    if (!exposed) throw new Error(`Pino externo não resolvido: ${endpoint.componentId}.${endpoint.pinId}`);
    return exposed;
  }
  return { instanceId: instance.instanceId, pinId: endpoint.pinId };
}

async function main() {
  progress("conectando ao Core");
  await client.start();
  progress("carregando bibliotecas");
  await client.loadDeviceLibrary(path.join(runtimeRepo, "devices", "library.json"));
  await client.loadDeviceLibrary(path.join(runtimeRepo, "mcu-adapters", "library.json"));
  await client.registerAdhocSubcircuitDefinition(subcircuitPath);
  const catalog = await client.getPropertySchemas();

  progress("materializando projeto");
  for (const component of project.components) {
    const pins = (catalog.pinIdsByTypeId[component.typeId] ?? [])
      .map((id) => ({ id, x: 0, y: 0 }));
    const response = await client.addComponent(
      component.typeId,
      Object.fromEntries(Object.entries(component.properties ?? {}).filter(([name]) => !name.startsWith("__ui_"))),
      pins,
      component.id,
      component.label ? [component.label] : [],
    );
    instances.set(component.id, response);
    if (component.typeId === "connectors.tunnel" && component.properties?.name) {
      await client.setTunnelName(response.instanceId, pins[0]?.id ?? "pin", "", String(component.properties.name));
    }
  }
  // E147-F: union-find over conductor endpoints (port OR junction-node) -- a junction node has
  // no component of its own; it just means every wire touching that nodeId is electrically the
  // same net. Group first, then wire together only the PORT endpoints within each group (via a
  // representative), exactly matching what a direct port-to-port wire would have done if the
  // schematic had been drawn without the junction bend. A group with fewer than 2 ports has
  // nothing to connect (a junction that's a dead-end routing point only) and is skipped.
  const conductors = project.topology?.conductors ?? [];
  const parent = new Map();
  const find = (key) => {
    let root = key;
    while (parent.has(root) && parent.get(root) !== root) root = parent.get(root);
    if (!parent.has(root)) parent.set(root, root);
    let cur = key;
    while (parent.get(cur) !== root) { const next = parent.get(cur); parent.set(cur, root); cur = next; }
    return root;
  };
  const union = (a, b) => { const ra = find(a), rb = find(b); if (ra !== rb) parent.set(ra, rb); };
  const endpointKey = (endpoint) =>
    endpoint.kind === "node" ? `node:${endpoint.nodeId}` : `port:${endpoint.componentId}:${endpoint.pinId}`;
  const portsByGroup = new Map();
  for (const conductor of conductors) {
    union(endpointKey(conductor.from), endpointKey(conductor.to));
  }
  // Roots are stable only AFTER all junctions have been unioned.
  for (const conductor of conductors) {
    for (const endpoint of [conductor.from, conductor.to]) {
      if (endpoint.kind === "node") continue;
      const root = find(endpointKey(endpoint));
      if (!portsByGroup.has(root)) portsByGroup.set(root, []);
      portsByGroup.get(root).push(endpoint);
    }
  }
  for (const ports of portsByGroup.values()) {
    const resolved = ports.map(resolveEndpoint);
    for (let i = 1; i < resolved.length; ++i) {
      await client.connectWire(resolved[0].instanceId, resolved[0].pinId, resolved[i].instanceId, resolved[i].pinId);
    }
  }

  const boardEntry = [...instances.entries()].find(([, value]) => value.primaryMcuInstanceId);
  if (!boardEntry) throw new Error("O projeto não materializou um MCU interno.");
  const [boardProjectId, board] = boardEntry;
  const mcuId = board.primaryMcuInstanceId ??
    await client.getSubcircuitChildInstanceId(board.instanceId, "mcu1");
  const plotEntry = [...instances.entries()].find(([projectId]) =>
    project.components.find((component) => component.id === projectId)?.typeId === "peripherals.lasecplot");
  const plotId = plotEntry?.[1].instanceId;
  const displayEntry = [...instances.entries()].find(([projectId]) =>
    project.components.find((component) => component.id === projectId)?.typeId === "outputs.ssd1306");
  const displayId = displayEntry?.[1].instanceId;
  const probeEntry = [...instances.entries()].find(([projectId]) =>
    project.components.find((component) => component.id === projectId)?.typeId === "meters.probe");
  const probeId = probeEntry?.[1].instanceId;
  const ledId = [...instances.entries()].find(([projectId]) =>
    project.components.find((component) => component.id === projectId)?.typeId === "outputs.led")?.[1].instanceId;
  const probePinId = probeEntry
    ? (catalog.pinIdsByTypeId["meters.probe"]?.[0] ?? "in") : undefined;

  await client.setSimulationConfig({
    targetStepUs: 0,
    realTimeRate,
    maxNonLinearIterations: 0,
    performanceProfiling: profiling,
    integrationMethod: "automatic",
    adaptiveTimeStep: true,
    initialStepNs: 100,
    minimumStepNs: 1,
    maximumStepNs: 100000,
    relativeTolerance: 1e-4,
    absoluteTolerance: 1e-9,
  });
  progress("carregando firmware");
  // O Core exige uma execução ativa antes de aceitar o vínculo do runtime QEMU.
  // Inicie o lifecycle antes de carregar o firmware; isso não altera o protocolo.
  await client.run();
  const runtimeIdentity = await client.loadMcuFirmware(
    mcuId,
    firmwarePath,
    qemuPath,
    gdbPort > 0 ? { gdbPort, startPaused: false } : undefined,
  );
  progress("iniciando simulacao");
  await client.resetPerformanceMetrics();
  progress("simulacao iniciada");

  {
    uartTimer = setInterval(() => {
      if (uartPollInFlight) return;
      uartPollInFlight = true;
      void Promise.all([
        plotId ? client.drainUart(plotId).catch(() => undefined) : Promise.resolve(undefined),
        client.getProperty(mcuId, "uart0_tx_monitor_hex").catch(() => ""),
      ])
        .then(([plotBatch, monitorHex]) => {
          if (plotBatch) plotUartHex += plotBatch.dataHex;
          if (typeof monitorHex === "string") {
            directUartHex += monitorHex;
            if (uartTimelineEnabled && monitorHex.length > 0) {
              uartTimeline.push({
                wallMs: performance.now() - benchmarkWallOrigin,
                bytes: monitorHex.length / 2,
                text: Buffer.from(monitorHex, "hex").toString("latin1"),
              });
            }
          }
        })
        .catch(() => undefined)
        .finally(() => { uartPollInFlight = false; });
    }, 25);
  }

  // LASECSIMUL_BENCHMARK_WIRE_PROBES=1: probe every wire like the VS Code
  // schematic does (wire colors), so observed-pin costs are measured too.
  const wireProbes = [];
  if (process.env.LASECSIMUL_BENCHMARK_WIRE_PROBES === "1") {
    for (const conductor of project.topology?.conductors ?? []) {
      for (const endpoint of [conductor.from, conductor.to]) {
        if (endpoint.kind !== "port") continue;
        try {
          const resolved = resolveEndpoint(endpoint);
          wireProbes.push({ key: conductor.id, instanceId: resolved.instanceId, pinId: resolved.pinId });
          break;
        } catch { /* endpoint without a pin */ }
      }
    }
  }
  const samples = [];
  let previousWall = performance.now();
  benchmarkWallOrigin = previousWall;
  if (displayTimelineEnabled && displayId) {
    displayTimer = setInterval(() => {
      if (displayPollInFlight) return;
      displayPollInFlight = true;
      void client.getTelemetryFrame(
        { items: [{ key: "display", instanceId: displayId }], probes: wireProbes },
        displayTelemetryGeneration,
      )
        .then((frame) => {
          displayTelemetryGeneration = frame.telemetryGeneration;
          const state = frame.componentStates.display;
          if (!state) return;
          const payload = state.length >= 36 ? state.subarray(36) : state;
          if (!previousDisplayPayload || !payload.equals(previousDisplayPayload)) {
            displayTimeline.push({
              wallMs: performance.now() - benchmarkWallOrigin,
              litPixels: [...payload].reduce((count, value) => count + value.toString(2).replaceAll("0", "").length, 0),
              sha256: createHash("sha256").update(payload).digest("hex"),
              ...(displayFramePayloadEnabled ? { payloadHex: payload.toString("hex") } : {}),
            });
            previousDisplayPayload = Buffer.from(payload);
          }
        })
        .catch(() => undefined)
        .finally(() => { displayPollInFlight = false; });
    }, 50);
  }
  if (probeTraceEnabled && probeId) {
    // E147-H: `items`/componentStates reads a component's OWN cached getState() snapshot, which
    // for meters.probe only updates when the probe itself is re-stamp()'d -- proven unreliable
    // (missed real transitions even under a known-working LEGACY control). `probes` instead does
    // a direct, always-live node-voltage lookup (CoreApplication.cpp's getTelemetryFrame handler,
    // resolveNodeVoltage()) independent of any component's own dirty/stamp state -- this is what
    // the API actually provides this data for.
    probeTimer = setInterval(() => {
      if (probePollInFlight) return;
      probePollInFlight = true;
      void Promise.all([client.getTelemetryFrame(
        { items: ledId ? [{ key: "led", instanceId: ledId }] : [], probes: [{ key: "probe", instanceId: probeId, pinId: probePinId }] },
        probeTelemetryGeneration,
      ), client.getNodeVoltage(probeId, probePinId)])
        .then(([frame, directVoltage]) => {
          const ledBytes = frame.componentStates.led;
          if (ledBytes?.length === 8) {
            const current = ledBytes.readDoubleLE(0);
            const on = current > 0.0001;
            if (previousLedVisualState === undefined || on !== previousLedVisualState) {
              ledVisualTimeline.push({ wallMs: performance.now() - benchmarkWallOrigin, current, on });
              previousLedVisualState = on;
            }
          }
          const directState = directVoltage > probeThreshold;
          if (previousDirectProbeDigitalState === undefined || directState !== previousDirectProbeDigitalState) {
            directProbeTimeline.push({ wallMs: performance.now() - benchmarkWallOrigin, voltage: directVoltage, digitalState: directState });
            previousDirectProbeDigitalState = directState;
          }
          probeTelemetryGeneration = frame.telemetryGeneration;
          const voltage = frame.nodeVoltages?.probe;
          if (voltage === undefined) return;
          const digitalState = voltage > probeThreshold;
          if (previousProbeDigitalState === undefined || digitalState !== previousProbeDigitalState) {
            probeTimeline.push({ wallMs: performance.now() - benchmarkWallOrigin, voltage, digitalState });
            previousProbeDigitalState = digitalState;
          }
        })
        .catch(() => undefined)
        .finally(() => { probePollInFlight = false; });
    }, 50);
  }
  if (ledTraceEnabled && ledId) {
    ledTimer = setInterval(() => {
      if (ledPollInFlight) return;
      ledPollInFlight = true;
      void client.getTelemetryFrame({ items: [{ key: "led", instanceId: ledId }], probes: [] }, ledTelemetryGeneration)
        .then((frame) => {
          ledTelemetryGeneration = frame.telemetryGeneration;
          const bytes = frame.componentStates.led;
          if (bytes?.length !== 8) return;
          const current = bytes.readDoubleLE(0);
          const on = current > 0.0001;
          if (previousLedTraceState === undefined || on !== previousLedTraceState) {
            ledTimeline.push({ wallMs: performance.now() - benchmarkWallOrigin, current, on });
            previousLedTraceState = on;
          }
        })
        .catch(() => undefined)
        .finally(() => { ledPollInFlight = false; });
    }, 50);
  }
  let preMeasurementTime = await client.getSimulationTime();
  const warmupStart = preMeasurementTime.mcuVirtualNs ?? 0;
  if (warmupVirtualNs > 0 && preMeasurementTime.mcuVirtualNs === undefined) {
    throw new Error("Warmup virtual exige mcuVirtualNs do Core.");
  }
  while (warmupVirtualNs > 0 && (preMeasurementTime.mcuVirtualNs ?? warmupStart) - warmupStart < warmupVirtualNs) {
    await new Promise((resolve) => setTimeout(resolve, sampleIntervalMs));
    preMeasurementTime = await client.getSimulationTime();
  }
  while (uartPollInFlight || displayPollInFlight || probePollInFlight || ledPollInFlight) {
    await new Promise((resolve) => setTimeout(resolve, 5));
  }
  directUartHex = "";
  plotUartHex = "";
  uartTimeline.length = 0;
  displayTimeline.length = 0;
  ledTimeline.length = 0;
  ledVisualTimeline.length = 0;
  directProbeTimeline.length = 0;
  probeTimeline.length = 0;
  previousDisplayPayload = undefined;
  previousLedVisualState = undefined;
  previousLedTraceState = undefined;
  previousDirectProbeDigitalState = undefined;
  previousProbeDigitalState = undefined;
  const initialTime = await client.getSimulationTime();
  let previousSim = initialTime.simulatedNs;
  let previousMcu = initialTime.mcuVirtualNs;
  previousWall = performance.now();
  benchmarkWallOrigin = previousWall;
  const deadline = previousWall + durationMs;
  const virtualStart = previousMcu ?? 0;
  while ((fixedVirtualNs > 0 && (previousMcu ?? virtualStart) - virtualStart < fixedVirtualNs) ||
         (fixedVirtualNs <= 0 && performance.now() < deadline)) {
    await new Promise((resolve) => setTimeout(resolve, sampleIntervalMs));
    const wall = performance.now();
    const time = await client.getSimulationTime();
    const sim = time.simulatedNs;
    const mcuDelta = time.mcuVirtualNs !== undefined && previousMcu !== undefined
      ? time.mcuVirtualNs - previousMcu
      : undefined;
    samples.push({
      wallMs: wall - previousWall,
      simulatedNs: sim - previousSim,
      rate: ((sim - previousSim) / 1e6) / (wall - previousWall),
      ...(mcuDelta !== undefined ? {
        mcuVirtualNs: mcuDelta,
        mcuRate: (mcuDelta / 1e6) / (wall - previousWall),
      } : {}),
    });
    previousWall = wall;
    previousSim = sim;
    previousMcu = time.mcuVirtualNs;
  }
  const measuredEndTime = { simulatedNs: previousSim, mcuVirtualNs: previousMcu };
  const measuredHostWallDurationMs = performance.now() - benchmarkWallOrigin;

  progress("janela de medicao concluida");
  clearInterval(uartTimer);
  uartTimer = undefined;
  clearInterval(displayTimer);
  displayTimer = undefined;
  clearInterval(probeTimer);
  probeTimer = undefined;
  clearInterval(ledTimer);
  ledTimer = undefined;
  while (uartPollInFlight) await new Promise((resolve) => setTimeout(resolve, 5));
  while (displayPollInFlight) await new Promise((resolve) => setTimeout(resolve, 5));
  while (probePollInFlight) await new Promise((resolve) => setTimeout(resolve, 5));
  while (ledPollInFlight) await new Promise((resolve) => setTimeout(resolve, 5));
  progress("parando simulacao");
  const stopStarted = performance.now();
  await client.stopSimulation();
  const stopLatencyMs = performance.now() - stopStarted;
  progress("simulacao parada; coletando resultados");
  if (plotId) {
    const finalPlotBatch = await client.drainUart(plotId).catch(() => undefined);
    if (finalPlotBatch) plotUartHex += finalPlotBatch.dataHex;
  }
  const directUartValue = await client.getProperty(mcuId, "uart0_tx_monitor_hex").catch(() => "");
  if (typeof directUartValue === "string") directUartHex += directUartValue;
  const directUartText = Buffer.from(directUartHex, "hex").toString("latin1");
  const displayState = displayEntry ? await client.getComponentState(displayEntry[1].instanceId) : undefined;
  const displayPayload = displayState && displayState.length >= 36 ? displayState.subarray(36) : Buffer.alloc(0);
  const display = displayState ? {
    stateBytes: displayState.length,
    version: displayState.readUInt32LE(0),
    width: displayState.readUInt32LE(8),
    height: displayState.readUInt32LE(12),
    enabled: displayState.readUInt32LE(16) !== 0,
    nonZeroBytes: [...displayPayload].filter((value) => value !== 0).length,
    litPixels: [...displayPayload].reduce((count, value) => count + value.toString(2).replaceAll("0", "").length, 0),
    nonZeroBytesByPage: Array.from({ length: 8 }, (_, page) =>
      [...displayPayload.subarray(page * 128, (page + 1) * 128)].filter((value) => value !== 0).length
    ),
    ...(displayTimelineEnabled ? { timeline: displayTimeline } : {}),
  } : undefined;
  const metrics = await client.getPerformanceMetrics();
  const qemuLogs = await client.getMcuLogs(mcuId);
  const allowIncomplete = process.env.LASECSIMUL_BENCHMARK_ALLOW_INCOMPLETE === "1";
  if (!allowIncomplete && displayEntry && (!display?.enabled || display.litPixels === 0)) {
    throw new Error(`SSD1306 não foi atualizado: ${JSON.stringify(display)}`);
  }
  if (!allowIncomplete && /Guru Meditation|panic'ed|CORRUPTED/i.test(qemuLogs + directUartText)) {
    throw new Error("Firmware entrou em panic durante a execução real.");
  }
  const i2cInvalidStateErrors = (directUartText.match(/ESP_ERR_INVALID_STATE/g) ?? []).length;
  const i2cFifoErrors = (qemuLogs.match(/I2C TX FIFO while it is full|empty TX FIFO/g) ?? []).length;
  if (process.env.LASECSIMUL_BENCHMARK_REQUIRE_I2C_CLEAN === "1" &&
      (i2cInvalidStateErrors || i2cFifoErrors)) {
    throw new Error(`I2C falhou: invalidState=${i2cInvalidStateErrors}, fifo=${i2cFifoErrors}`);
  }
  const rates = samples.map((sample) => sample.rate);
  const mcuRates = samples.flatMap((sample) => typeof sample.mcuRate === "number" ? [sample.mcuRate] : []);
  const simulatedWorkCompletedNs = measuredEndTime.simulatedNs - initialTime.simulatedNs;
  const virtualWorkCompletedNs = measuredEndTime.mcuVirtualNs !== undefined && initialTime.mcuVirtualNs !== undefined
    ? measuredEndTime.mcuVirtualNs - initialTime.mcuVirtualNs : undefined;
  const uartSummary = (hex) => {
    const bytes = Buffer.from(hex, "hex");
    const printable = bytes.toString("utf8").replace(/[^\x09\x0a\x0d\x20-\x7e]/g, ".");
    // A janela do benchmark pode terminar no meio de um Serial.print(); isso e' uma linha
    // incompleta, nao uma linha corrompida. Valide somente registros encerrados por LF.
    const lastCompleteLineEnd = printable.lastIndexOf("\n");
    const completeText = lastCompleteLineEnd >= 0
      ? printable.slice(0, lastCompleteLineEnd + 1)
      : "";
    const firstTextOffset = Math.max(0, bytes.indexOf(Buffer.from("Display")));
    const firstTextEnd = bytes.indexOf(0x0a, firstTextOffset);
    const telemetryLines = completeText
      .split(/\r?\n/)
      .filter((line) => line.startsWith(">reta:") || line.startsWith(">seno:"));
    const malformedTelemetryLines = telemetryLines.filter((line) =>
      !/^>(?:reta|seno):\d+:-?\d+(?:\.\d+)?\|g$/.test(line)
    );
    return {
      bytes: bytes.length,
      i2cInvalidStateErrors: (printable.match(/ESP_ERR_INVALID_STATE/g) ?? []).length,
      preview: printable.slice(0, 500),
      tail: printable.slice(-500),
      firstTextLineHex: bytes.subarray(
        firstTextOffset,
        firstTextEnd >= 0 ? firstTextEnd + 1 : Math.min(bytes.length, firstTextOffset + 80)
      ).toString("hex"),
      telemetryLines: telemetryLines.length,
      malformedTelemetryLines: malformedTelemetryLines.length,
    };
  };
  if (plotId && directUartHex !== plotUartHex) {
    throw new Error(
      `LasecPlot divergiu do monitor byte-exato: monitor=${directUartHex.length / 2} bytes, ` +
      `plot=${plotUartHex.length / 2} bytes`
    );
  }
  const directUartSummary = uartSummary(directUartHex);
  const lasecPlotUartSummary = uartSummary(plotUartHex);
  const expectedLine = process.env.LASECSIMUL_BENCHMARK_EXPECTED_LINE;
  let ledUartAcceptance;
  let ledUartAcceptanceFailed = false;
  if (expectedLine) {
    const completed = directUartText.slice(0, directUartText.lastIndexOf("\n") + 1)
      .split("\n").map((line) => line.replace(/\r/g, ""));
    const first = completed.indexOf(expectedLine);
    const appLines = first < 0 ? [] : completed.slice(first).filter(Boolean);
    const edges = probeTimeline.slice(1);
    const visualEdges = ledVisualTimeline.slice(1);
    const maximumVisualGapMs = visualEdges.slice(1).reduce((max, entry, index) =>
      Math.max(max, entry.wallMs - visualEdges[index].wallMs), 0);
    const maximumEdgeGapMs = edges.slice(1).reduce((max, entry, index) =>
      Math.max(max, entry.wallMs - edges[index].wallMs), 0);
    ledUartAcceptance = {
      lines: appLines.filter((line) => line === expectedLine).length,
      badLines: appLines.filter((line) => line !== expectedLine).length,
      edges: edges.length,
      firstEdgeMs: edges[0]?.wallMs,
      maximumEdgeGapMs,
      visualEdges: visualEdges.length,
      maximumVisualGapMs,
    };
    const required = Math.floor(Math.max(8, (durationMs - 5000) / 600));
    if (ledUartAcceptance.lines < required || ledUartAcceptance.badLines !== 0 ||
        edges.length < required || visualEdges.length < required ||
        !(edges[0]?.wallMs < 5000) || maximumEdgeGapMs > 650 || maximumVisualGapMs > 650) {
      ledUartAcceptanceFailed = true;
    }
  }
  if (!allowIncomplete && process.env.LASECSIMUL_BENCHMARK_REQUIRE_TELEMETRY === "1" &&
      directUartSummary.telemetryLines === 0) {
    throw new Error("Firmware não chegou ao loop de telemetria dentro da janela do benchmark.");
  }
  const compact = process.env.LASECSIMUL_BENCHMARK_COMPACT === "1";
  const uartTimelineSummary = uartTimeline.length > 0 ? {
    chunks: uartTimeline.length,
    firstWallMs: uartTimeline[0].wallMs,
    lastWallMs: uartTimeline.at(-1).wallMs,
    maximumGapMs: uartTimeline.slice(1).reduce(
      (maximum, entry, index) => Math.max(maximum, entry.wallMs - uartTimeline[index].wallMs), 0),
  } : { chunks: 0 };
  const result = {
    provenance: await collectProvenance(qemuLogs, runtimeIdentity.runtimeIdentity),
    fixture: {
      projectPath, firmwarePath, boardProjectId, mcuId, durationMs, fixedVirtualNs, warmupVirtualNs,
      sampleIntervalMs, realTimeRate,
      corePath, qemuPath, subcircuitPath, networkMode, effectiveTransport, effectiveTiming,
      plotDisconnected,
    },
    rate: {
      average: (simulatedWorkCompletedNs / 1e6) / measuredHostWallDurationMs,
      minimum: Math.min(...rates),
      maximum: Math.max(...rates),
      ...(compact ? { sampleCount: samples.length } : { samples }),
    },
    mcuRate: mcuRates.length > 0 ? {
      average: virtualWorkCompletedNs !== undefined
        ? (virtualWorkCompletedNs / 1e6) / measuredHostWallDurationMs
        : mcuRates.reduce((sum, value) => sum + value, 0) / mcuRates.length,
      minimum: Math.min(...mcuRates),
      maximum: Math.max(...mcuRates),
      sampleCount: mcuRates.length,
    } : undefined,
    uart: {
      exactMatch: directUartHex === plotUartHex,
      directMonitor: directUartSummary,
      lasecPlot: lasecPlotUartSummary,
      ...(process.env.LASECSIMUL_BENCHMARK_UART_FULL_TEXT === "1" ? { directMonitorText: directUartText } : {}),
      ...(uartTimelineEnabled ? (compact ? { timelineSummary: uartTimelineSummary } : { timeline: uartTimeline }) : {}),
    },
    ledUartAcceptance,
    ...(ledTraceEnabled ? {
      led: { found: !!ledId, transitionCount: ledTimeline.length, timeline: ledTimeline },
    } : {}),
    stopLatencyMs,
    hostWallDurationMs: measuredHostWallDurationMs,
    virtualWorkCompletedNs,
    display,
    ...(probeTraceEnabled ? {
      probe: {
        found: !!probeId,
        transitionCount: probeTimeline.length,
        timeline: probeTimeline,
        directTimeline: directProbeTimeline,
        ledVisualTimeline,
      },
    } : {}),
    metrics,
    ...(compact ? {
      qemu: {
        guruMeditation: /Guru Meditation|panic'ed|CORRUPTED/i.test(qemuLogs + directUartText),
        i2cAckErrors: (qemuLogs.match(/esp32_i2c_event ackERR/g) ?? []).length,
        i2cFifoErrors,
        profile: qemuLogs.match(/\[LasecSimul\]\[PROFILE\][^\r\n]*/g)?.at(-1),
        ...(process.env.LASECSIMUL_SETTLE_PROVENANCE === "1" ? {
          provenance: qemuLogs.split(/\r?\n/).filter((line) => /PROVENANCE/.test(line)).slice(-30),
        } : {}),
      },
    } : { qemuLogs }),
  };
  process.stdout.write(`${JSON.stringify(result, null, 2)}\n`);
  if (ledUartAcceptanceFailed) {
    throw new Error(`LED/UART acceptance FAILED: ${JSON.stringify(ledUartAcceptance)}`);
  }
}

try {
  await main();
} finally {
  if (uartTimer) clearInterval(uartTimer);
  if (probeTimer) clearInterval(probeTimer);
  await client.stop().catch(() => undefined);
  await coreExit;
  if (coreLog.trim()) process.stderr.write(coreLog);
}
