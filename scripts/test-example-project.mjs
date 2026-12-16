#!/usr/bin/env node
// Roda um projeto de exemplo como o aluno roda: abre o .lsproj num Core, carrega em cada MCU o firmware que o projeto
// indica, e confere a serial, um botao e um LED. Serve para placas (ESP32, com o firmware exposto do subcircuito) e para
// chips avulsos (STM32, propriedade firmwarePath).
//
// Uso: node scripts/test-example-project.mjs <projeto.lsproj> --expect "<texto>" [--press <botao> --then "<texto>"]
//      [--presses N [--gap ms]] [--led <componente>] [--serial <indice da USART, padrao 0>] [--bundle <pasta do pacote>]
//      [--qemu <xtensa>] [--qemu-arm <arm>] [--timeout 60]
// --led: depois do botao, o LED tem de ter corrente (o anodo acima do catodo em mais de 1,5 V).
import { existsSync, readFileSync } from "node:fs";
import path from "node:path";
import { assets, check, exe, option, result, sleep, startCore, whenFree } from "./lib/board-session.mjs";

const argv = process.argv.slice(2);
const projectPath = path.resolve(argv.find((arg) => arg.endsWith(".lsproj")) ?? "");
if (!existsSync(projectPath)) { console.error("Uso: node scripts/test-example-project.mjs <projeto.lsproj> --expect <texto> ..."); process.exit(2); }
const project = JSON.parse(readFileSync(projectPath, "utf8"));
const timeoutMs = Number(option("timeout", "60")) * 1000;
const usart = Number(option("serial", "0"));

// O chip de cada adaptador e o emulador dele (mcu-adapters/library.json e o manifesto).
const library = JSON.parse(readFileSync(path.join(assets, "mcu-adapters/library.json"), "utf8"));
const runtimeOf = new Map(library.mcus.map(({ chipId, manifest }) => {
  const device = JSON.parse(readFileSync(path.join(assets, "mcu-adapters", manifest), "utf8"));
  // --qemu / --qemu-arm (ou as variaveis do teste de placa): outro emulador no lugar do que vem com o LasecSimul
  const override = device.qemuBinary === "qemu-system-arm" ? option("qemu-arm", process.env.LASECSIMUL_TEST_QEMU_ARM)
    : device.qemuBinary === "qemu-system-xtensa" ? option("qemu", process.env.LASECSIMUL_TEST_QEMU_BINARY) : undefined;
  return [chipId, override ? path.resolve(override) : path.join(assets, device.runtimeDirectory ?? "devices/qemu-esp32/bin", device.qemuBinary + exe)];
}));
const subcircuitOf = (typeId) => {
  const file = path.join(assets, "subcircuits", `${typeId.replace(/^subcircuits\./, "")}.lssubcircuit`);
  return typeId.startsWith("subcircuits.") && existsSync(file) ? file : undefined;
};

const session = await startCore();
const { client } = session;
try {
  for (const file of new Set(project.components.map((c) => subcircuitOf(c.typeId)).filter(Boolean))) await client.registerAdhocSubcircuitDefinition(file);
  const catalog = await client.getPropertySchemas();
  const added = new Map(), mcus = [];
  for (const c of project.components) {
    const pins = (catalog.pinIdsByTypeId[c.typeId] ?? []).map((id) => ({ id, x: 0, y: 0 }));
    const properties = Object.fromEntries(Object.entries(c.properties ?? {}).filter(([key]) => !key.startsWith("__ui_")));
    const instance = await client.addComponent(c.typeId, properties, pins, c.id, c.label ? [c.label] : []);
    added.set(c.id, instance);
    const board = subcircuitOf(c.typeId);
    if (board) { // a placa: o MCU de dentro e o firmware exposto
      const inner = JSON.parse(readFileSync(board, "utf8")).components.find((x) => runtimeOf.has(x.typeId));
      const firmware = c.properties?.[`__ui_exposedMcu_${inner.id}_firmwarePath`];
      if (firmware) mcus.push({ id: instance.primaryMcuInstanceId ?? await client.getSubcircuitChildInstanceId(instance.instanceId, inner.id), chip: inner.typeId, firmware });
    } else if (runtimeOf.has(c.typeId) && c.properties?.firmwarePath) {
      mcus.push({ id: instance.instanceId, chip: c.typeId, firmware: c.properties.firmwarePath });
    }
  }
  const endpoint = ({ componentId, pinId }) => {
    const instance = added.get(componentId);
    return instance.exposedPins ? instance.exposedPins[pinId] : { instanceId: instance.instanceId, pinId };
  };
  for (const wire of project.topology.conductors) {
    const a = endpoint(wire.from), b = endpoint(wire.to);
    await client.connectWire(a.instanceId, a.pinId, b.instanceId, b.pinId);
  }
  await client.setSimulationConfig({
    targetStepUs: 0, realTimeRate: 1, maxNonLinearIterations: 0, performanceProfiling: false, integrationMethod: "automatic",
    adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000, relativeTolerance: 1e-4, absoluteTolerance: 1e-9,
  });
  await client.run();
  check("projeto", "tem um MCU com firmware", mcus.length > 0, mcus.map((m) => `${m.chip}: ${m.firmware}`).join(", ") || "nenhum");
  for (const mcu of mcus) await client.loadMcuFirmware(mcu.id, path.resolve(path.dirname(projectPath), mcu.firmware), runtimeOf.get(mcu.chip));

  let text = "";
  const waitFor = async (expected, limitMs = timeoutMs) => {
    for (const start = Date.now(); Date.now() - start < limitMs; await sleep(25)) {
      const hex = await whenFree(() => client.getProperty(mcus[0].id, `uart${usart}_tx_monitor_hex`));
      if (hex) text += Buffer.from(String(hex), "hex").toString("latin1");
      if (text.includes(expected)) return true;
    }
    return false;
  };
  const expected = argv.filter((arg, i) => argv[i - 1] === "--expect");
  for (const line of expected) check("serial", JSON.stringify(line), await waitFor(line), JSON.stringify(text.slice(-200)));
  if (argv.includes("--speed")) { // segundos simulados por segundo real, em 3 s
    const at = async () => [performance.now() / 1000, (await client.getSimulationTime()).simulatedNs / 1e9];
    const [w0, s0] = await at();
    await sleep(3000);
    const [w1, s1] = await at();
    console.log(`   velocidade: ${((s1 - s0) / (w1 - w0)).toFixed(3)}x`);
  }
  const button = option("press");
  if (button) {
    const switchId = added.get(button).instanceId;
    // --presses N: N cliques, um a cada --gap ms; cada um tem de virar uma linha --then (contadas)
    const presses = Number(option("presses", "0"));
    if (presses) {
      const counted = () => argv.filter((arg, i) => argv[i - 1] === "--then").reduce((n, line) => n + text.split(line).length - 1, 0);
      const before = counted();
      for (let i = 0; i < presses; i++) {
        await whenFree(() => client.setProperty(switchId, "closed", true));
        await sleep(Number(option("gap", "150")));
        await whenFree(() => client.setProperty(switchId, "closed", false));
        await sleep(Number(option("gap", "150")));
      }
      await waitFor("\u0000", 1500); // o resto da serial
      check("cliques", `${presses}`, counted() - before === presses, `${counted() - before} de ${presses} vistos`);
      if (process.env.PADS_LOG) console.log(String(await client.getMcuLogs(mcus[0].id)).split(/\r?\n/).filter((l) => l.includes("[PADS]")).slice(-40).join("\n"));
    }
    const probe = async () => { if (process.env.PROBE) { const [c, p] = process.env.PROBE.split("."); console.log(`   ${process.env.PROBE}: ${(await whenFree(() => client.getNodeVoltage(added.get(c).instanceId, p))).toFixed(2)} V`); } };
    await probe();
    if (!presses) await whenFree(() => client.setProperty(switchId, "closed", true));
    await sleep(150);
    await probe();
    if (!presses) await whenFree(() => client.setProperty(switchId, "closed", false));
    for (const line of argv.filter((arg, i) => argv[i - 1] === "--then"))
      check("depois do botao", JSON.stringify(line), await waitFor(line), JSON.stringify(text.slice(-200)));
  }
  const led = option("led");
  if (led) {
    const id = added.get(led).instanceId;
    const voltage = async (pin) => whenFree(() => client.getNodeVoltage(id, pin));
    const across = (await voltage("anode")) - (await voltage("cathode"));
    check("led", led, across > 1.5, `${across.toFixed(2)} V entre anodo e catodo`);
  }
  await client.stopSimulation(20000);
} catch (error) {
  result.failures++;
  console.log("ERRO", error, session.log().slice(-2000));
} finally {
  session.stop();
}
console.log(result.failures ? `${result.failures} verificacao(oes) falharam` : "tudo certo");
process.exitCode = result.failures ? 1 : 0;
