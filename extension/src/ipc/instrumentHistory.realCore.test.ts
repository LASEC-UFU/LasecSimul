import { strict as assert } from "assert";
import { spawn } from "child_process";
import { existsSync } from "fs";
import { CoreClient, type InstrumentHistoryChunk, type InstrumentHistoryRequest } from "./CoreClient";

const delay = (ms: number): Promise<void> => new Promise((resolve) => setTimeout(resolve, ms));

function timestamps(chunk: InstrumentHistoryChunk): number[] {
  const state = chunk.state;let offset: number, count: number, stride: number;
  if (chunk.kind === "channelHistory") {
    offset = chunk.channels * 8;count = state.readUInt32LE(offset);offset += 4;stride = 16;
    assert.equal(state.length, offset + count * stride * chunk.channels);
    if (count) assert.ok(Math.abs(state.readDoubleLE(offset + 8) - 3.3) < 1e-6);
  } else {
    assert.equal(state.readUInt32LE(4), 0x3256414c);assert.equal(state.readUInt16LE(8), 2);
    assert.equal(state.readUInt16LE(10), chunk.channels);offset = 12;stride = 8;
    for (let channel = 0; channel < chunk.channels; ++channel) {
      stride += Math.ceil(state.readUInt16LE(offset + 6) / 8);
      const strings = state.readUInt16LE(offset) + state.readUInt16LE(offset + 2) + state.readUInt16LE(offset + 4);
      offset += 14 + strings;
    }
    count = state.readUInt32LE(offset);offset += 4;assert.equal(state.length, offset + count * stride);
    if (count) assert.ok(state.subarray(offset + 8, offset + stride).every((value) => value === 1));
  }
  assert.equal(count, chunk.toSeq - chunk.fromSeq);
  assert.equal(chunk.totalRecorded, chunk.bufferedSamples + chunk.overwritten + chunk.cleared);
  assert.ok(chunk.toSeq <= (chunk.sealedOnly ? chunk.sealedToSeq : chunk.availableToSeq));
  return Array.from({ length: count }, (_, index) => Number(state.readBigUInt64LE(offset + index * stride)));
}

void (async () => {
  const executable = process.env.LASECSIMUL_TEST_CORE_SERVER;
  assert.ok(executable && existsSync(executable), "set freshly built LASECSIMUL_TEST_CORE_SERVER");
  const pipe = `lasecsimul-instrument-history-${process.pid}`;
  const profile = process.env.LASECSIMUL_TEST_RESOURCE_PROFILE ?? "desktop";
  const server = spawn(executable, ["--serve-core", pipe, "--resource-profile", profile], { windowsHide: true, stdio: ["ignore", "pipe", "pipe"] });
  let output = "";
  server.stdout.on("data", (part: Buffer) => { output = (output + part.toString()).slice(-16384); });
  server.stderr.on("data", (part: Buffer) => { output = (output + part.toString()).slice(-16384); });
  const exited = new Promise<number | null>((resolve, reject) => { server.once("exit", resolve);server.once("error", reject); });
  const client = new CoreClient(pipe, { connectTimeoutMs: 10_000 });
  try {
    await client.start();await client.setSimulationConfig({ maximumStepNs: 1000, initialStepNs: 1000, adaptiveTimeStep: false, realTimeRate: 0 });
    const pins = (names: string[]) => names.map((id) => ({ id, x: 0, y: 0 }));
    const scope = await client.addComponent("meters.oscope", {}, pins(["ch1","ch2","ch3","ch4","G"]));
    const logic = await client.addComponent("meters.logic_analyzer", {}, pins(Array.from({ length: 8 }, (_, i) => `d${i}`)));
    const rail = await client.addComponent("sources.rail", { voltage: 3.3 }, pins(["out"]));
    const ground = await client.addComponent("other.ground", {}, pins(["pin"]));
    await client.connectWire(scope.instanceId,"G",ground.instanceId,"pin");
    for (const name of ["ch1","ch2","ch3","ch4"]) await client.connectWire(rail.instanceId,"out",scope.instanceId,name);
    for (let i = 0; i < 8; ++i) await client.connectWire(rail.instanceId,"out",logic.instanceId,`d${i}`);
    const nonInstrument = await client.addComponent("control.constant", { value: 7 });
    for (const item of [scope, logic]) await client.setProperty(item.instanceId, "sampleIntervalNs", 1000);
    await client.step(5000);
    const cursors = new Map<string, InstrumentHistoryRequest>();
    for (const [item, expected] of [[scope, 6], [logic, 5]] as const) {
      const times: number[] = [];let page = await client.getInstrumentHistory(item.instanceId, { maxRows: 2 });
      assert.equal(page.reset, true);
      for (;;) {
        times.push(...timestamps(page));
        if (!page.more) break;
        page = await client.getInstrumentHistory(item.instanceId, { generation: page.generation, sinceSeq: page.toSeq, maxRows: 2 });
        assert.equal(page.reset, false);
      }
      assert.deepEqual(times, Array.from({ length: expected }, (_, i) => i * 1000));
      cursors.set(item.instanceId, { generation: page.generation, sinceSeq: page.toSeq });
      const preview = await client.getInstrumentHistory(item.instanceId, { generation: page.generation, sinceSeq: page.toSeq, sealedOnly: false });
      assert.deepEqual(timestamps(preview), item === logic ? [5000] : []);
      assert.equal(preview.availableToSeq - preview.sealedToSeq, item === logic ? 1 : 0);
      await assert.rejects(client.getInstrumentHistory(item.instanceId, { generation: page.generation, sinceSeq: page.availableToSeq + 1 }), /cursor/);
    }
    console.log("INSTRUMENT_INITIAL analogRows=6 digitalSealedRows=5 liveTail=1 values=1");
    await assert.rejects(client.getInstrumentHistory(nonInstrument.instanceId), /instrumento nativo/);
    const finalBeforeStop = await client.getInstrumentHistory(logic.instanceId, { sealedOnly: false });
    await client.stopSimulation();
    const finalAfterStop = await client.getInstrumentHistory(logic.instanceId);
    assert.equal(finalAfterStop.generation, finalBeforeStop.generation);
    assert.equal(finalAfterStop.sealedToSeq, finalBeforeStop.availableToSeq);
    assert.deepEqual(timestamps(finalAfterStop), [0,1000,2000,3000,4000,5000]);
    assert.deepEqual(finalAfterStop.state, finalBeforeStop.state, "stop seals acquired bytes without an extra sample");
    const finalTail = await client.getInstrumentHistory(logic.instanceId, cursors.get(logic.instanceId)!);
    assert.deepEqual(timestamps(finalTail), [5000], "the open cursor receives the previously mutable tail");
    await client.stopSimulation();
    const stoppedAgain = await client.getInstrumentHistory(logic.instanceId);
    assert.deepEqual(stoppedAgain, finalAfterStop, "repeated stop does not reopen or discard history");
    console.log("INSTRUMENT_STOP finalTail=1 bytesStable=1 duplicateStop=1 cursorDrain=1");
    await client.step(10_000);
    for (const item of [scope, logic]) {
      const old = cursors.get(item.instanceId)!;
      const fresh = await client.getInstrumentHistory(item.instanceId, { ...old, maxRows: 2 });
      assert.ok(fresh.generation > old.generation! && fresh.latestNs >= 5000 && fresh.reset);
      assert.deepEqual(timestamps(fresh), [0,1000], "new epoch returns its beginning even after clock catches prior value");
      cursors.set(item.instanceId, { generation: fresh.generation, sinceSeq: fresh.toSeq });
    }
    await client.step(10_000_000);
    for (const item of [scope, logic]) {
      const old = cursors.get(item.instanceId)!;
      const wrapped = await client.getInstrumentHistory(item.instanceId, { ...old, maxRows: 2 });
      timestamps(wrapped);assert.ok(wrapped.lost > 0 && wrapped.overwritten > 0);
      assert.equal(wrapped.lost, wrapped.fromSeq - old.sinceSeq!);assert.equal(wrapped.reset, false);
      console.log(`INSTRUMENT_CURSOR kind=${wrapped.kind} zero=1 sealed=1 caughtUpReset=1 lost=${wrapped.lost} accounted=1`);
    }
    const bounded = await client.request("getInstrumentHistory", { instanceId: scope.instanceId }) as { stateHex: string; more: boolean };
    const encodedBytes = Buffer.byteLength(JSON.stringify(bounded));
    assert.ok(encodedBytes <= (profile === "shared-host" ? 1024 * 1024 : 8 * 1024 * 1024));
    assert.equal(bounded.more, profile === "shared-host", "shared-host pages the full ring within its original budget");
    console.log(`INSTRUMENT_BUDGET profile=${profile} bytes=${encodedBytes} paged=${Number(bounded.more)} ownerSnapshot=1`);
    await client.run({ startPaused: true });
    for (let i = 0; i < 20; ++i) for (const item of [scope, logic]) {
      const until = Date.now() + 2000;
      for (;;) {
        try { timestamps(await client.getInstrumentHistory(item.instanceId, { maxRows: 1 }));break; }
        catch (error) {
          if (!(error instanceof Error) || !error.message.includes("nao publicad") || Date.now() >= until) throw error;
          await delay(1);
        }
      }
    }
    console.log("INSTRUMENT_ASYNC frames=40 coherent=1 paused=1");
    for (const rate of [1,1.5,2,2.5,3,0]) {
      const before = new Map<string, InstrumentHistoryChunk>();
      for (const item of [scope,logic]) before.set(item.instanceId, await client.getInstrumentHistory(item.instanceId, { maxRows: 1 }));
      const time = (await client.getSimulationTime()).simulatedNs;
      await client.setSimulationConfig({ realTimeRate: rate });await client.resume();
      const until = Date.now() + 2000;
      while ((await client.getSimulationTime()).simulatedNs <= time) {
        assert.ok(Date.now() < until, "worker advances after resume/rate change");await delay(1);
      }
      await client.pause();
      for (const item of [scope,logic]) {
        const current = await client.getInstrumentHistory(item.instanceId, { maxRows: 1 });
        assert.ok(timestamps(current).every((timestamp) => timestamp % 1000 === 0));
        const prior = before.get(item.instanceId)!;
        assert.ok(current.generation === prior.generation && current.availableToSeq > prior.availableToSeq);
      }
      console.log(`INSTRUMENT_LIVE profile=${profile} rate=${rate} coherent=1 grid=1000 pause=1`);
    }
    const paused = await client.getInstrumentHistory(logic.instanceId, { sealedOnly: false });
    assert.equal(paused.availableToSeq - paused.sealedToSeq, 1, "pause keeps acquisition open for resume");
    await client.stopSimulation();
    const stopped = await client.getInstrumentHistory(logic.instanceId);
    assert.equal(stopped.generation, paused.generation);
    assert.equal(stopped.sealedToSeq, paused.availableToSeq);
    assert.deepEqual(stopped.state, paused.state);
    timestamps(stopped);
    console.log(`INSTRUMENT_WORKER_STOP profile=${profile} pausedOpen=1 finalTail=1 bytesStable=1`);
  } catch (error) { console.error(output);throw error; }
  finally {
    await client.stop();const code = await Promise.race([exited, delay(3000).then(() => "timeout" as const)]);
    if (code === "timeout") { server.kill();await exited;throw new Error("Core did not shut down"); }
    assert.equal(code, 0);
  }
  console.log(`Instrument history real Core: PASS profile=${profile} (sealed cursors, epochs, explicit gaps and coherent snapshots)`);
})().catch((error: unknown) => { console.error(error);process.exitCode = 1; });
