import * as assert from "assert";
import { CoreClient } from "../ipc/CoreClient";
import { CoreProcess } from "../ipc/CoreProcess";

function required(name: string): string { const value = process.env[name]; if (!value) throw new Error(`Missing ${name}`); return value; }
const host = required("LQEMU_SAM_REAL_HOST"), provider = required("LQEMU_SAM_REAL_PROVIDER");
const descriptor = required("LQEMU_SAM_REAL_DESCRIPTOR"), firmware = required("LQEMU_SAM_REAL_FIRMWARE");

(async () => {
  const pipe = `sam-sdk-real-${process.pid}`, processHost = new CoreProcess({ executablePath: host, pipeName: pipe });
  const client = new CoreClient(pipe, { connectTimeoutMs: 15_000 });
  let exitCode: number | null | undefined, startupError: Error | undefined;
  processHost.onExit(code => { exitCode = code; }); processHost.onError(error => { startupError = error; });
  const wait = async (condition: () => Promise<boolean>) => {
    const end = Date.now() + 60_000;
    while (!(await condition())) { assert.ok(Date.now() < end, "SAM Core condition timed out"); await new Promise(resolve => setTimeout(resolve, 2)); }
  };
  try {
    processHost.start(); await client.start(); assert.ifError(startupError);
    const info = await client.inspectCheckedMcu({ profile: "sam3x-pio-clock", chipDescriptor: descriptor });
    assert.strictEqual(info.model, "cortex-m3"); assert.strictEqual(info.pinIds.length, 103);
    assert.ok(!info.pinIds.includes("PC0") && info.pinIds.includes("PB27"));
    const chip = await client.addCheckedMcu({ profile: "sam3x-pio-clock", chipDescriptor: descriptor },
      [{ id: "PB26", x: 0, y: 0 }, { id: "PB27", x: 10, y: 0 }], "SAM3X SDK experiment");
    const source = await client.addComponent("sources.fixed_volt", { voltage: 0, out: true });
    const resistor = await client.addComponent("passive.resistor", { resistance: 1000 });
    const ground = await client.addComponent("other.ground", {});
    await client.connectWire(chip.instanceId, "PB26", source.instanceId, "out");
    await client.connectWire(chip.instanceId, "PB27", resistor.instanceId, "p1");
    await client.connectWire(resistor.instanceId, "p2", ground.instanceId, "pin");
    assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId, "0");
    await client.setSimulationConfig({ realTimeRate: 1 }); await client.run({ startPaused: true });
    const execution = (await client.getExecutionIdentity()).sessionExecutionId;
    assert.notStrictEqual(execution, "0"); let generation = 0n, instance = "";
    const output = async () => (await client.getNodeVoltages([{ key: "out", instanceId: chip.instanceId, pinId: "PB27" }])).out!;
    for (let epoch = 0; epoch < 3; ++epoch) {
      await client.setSimulationConfig({ realTimeRate: 1 });
      await client.setProperty(source.instanceId, "voltage", 0);
      const loaded = await client.loadCheckedMcuFirmwareGroup([{ instanceId: chip.instanceId, cpuLibrary: provider,
        chipDescriptor: descriptor, firmwarePath: firmware, firmwareFormat: "elf" }]);
      assert.strictEqual(loaded.backend, "lqemu-service"); const identity = loaded.instances[0]!.runtimeIdentity;
      assert.strictEqual(identity.sessionExecutionId, execution); assert.ok(BigInt(identity.launchGeneration) > generation);
      assert.ok(!instance || instance === identity.runtimeInstanceId); instance = identity.runtimeInstanceId; generation = BigInt(identity.launchGeneration);
      await client.resume(); await wait(async () => Math.abs(await output() - 3.3 * 1000 / 1046) < 1e-5);
      const highTime = await client.getSimulationTime();
      await client.setSimulationConfig({ realTimeRate: 3 });
      await client.setProperty(source.instanceId, "voltage", 3.3);
      await wait(async () => await output() < 0.001); await client.pause();
      const lowTime = await client.getSimulationTime(); assert.ok(lowTime.simulatedNs >= highTime.simulatedNs);
      await client.setSimulationConfig({ realTimeRate: 0 });
      await client.stopMcuFirmware(chip.instanceId);
      console.log(`SAM SDK LIVE epoch=${epoch} pins=103 high=3.154875 low=0 generation=${identity.launchGeneration} execution=retained`);
    }
    await client.stopSimulation(); assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId, "0");
    await client.stop(); await wait(async () => exitCode !== undefined); assert.strictEqual(exitCode, 0);
    console.log("SAM SDK LIVE passed=1 epochs=3 profile=sam3x-pio-clock SDK=upstream IRQ=external rates=1,3,0");
  } finally {
    await client.stop().catch(() => {}); if (processHost.isRunning) processHost.forceKill();
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
