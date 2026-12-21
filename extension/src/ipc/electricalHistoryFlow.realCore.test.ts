import { strict as assert } from "assert";
import { spawn } from "child_process";
import { existsSync } from "fs";
import { CoreClient } from "./CoreClient";
import { decodeInstrumentHistory } from "../core/instrumentHistoryDecoder";
import { ElectricalHistoryFlow } from "../visual/ElectricalHistoryFlow";
import { ElectricalHistoryBuffer } from "../ui/webview/electrical/ElectricalHistoryBuffer";
import type { ElectricalHistoryBatch } from "../ui/webview/electrical/historyProtocol";

const settle = async (): Promise<void> => { for (let i = 0; i < 3; ++i) await new Promise<void>((resolve) => setImmediate(resolve)); };
const delay = (ms: number): Promise<void> => new Promise((resolve) => setTimeout(resolve,ms));
void (async () => {
  const executable = process.env.LASECSIMUL_TEST_CORE_SERVER;
  assert.ok(executable && existsSync(executable));
  const profile = process.env.LASECSIMUL_TEST_RESOURCE_PROFILE ?? "desktop", pipe = `lasecsimul-electrical-flow-${process.pid}`;
  const server = spawn(executable,["--serve-core",pipe,"--resource-profile",profile],{ windowsHide: true,stdio: ["ignore","pipe","pipe"] });
  let output = "";
  for (const stream of [server.stdout,server.stderr]) stream.on("data",(part: Buffer) => { output = (output + part.toString()).slice(-16384); });
  const exited = new Promise<number | null>((resolve,reject) => { server.once("exit",resolve);server.once("error",reject); });
  const client = new CoreClient(pipe,{ connectTimeoutMs: 10_000 });const flows: ElectricalHistoryFlow[] = [];
  try {
    await client.start();await client.setSimulationConfig({ maximumStepNs: 1000,initialStepNs: 1000,adaptiveTimeStep: false,realTimeRate: 0 });
    const pins = (names: string[]) => names.map((id) => ({ id,x: 0,y: 0 }));
    const scope = await client.addComponent("meters.oscope",{},pins(["ch1","ch2","ch3","ch4","G"]));
    const logic = await client.addComponent("meters.logic_analyzer",{},pins(Array.from({ length: 8 },(_,i) => `d${i}`)));
    const rail = await client.addComponent("sources.rail",{ voltage: 3.3 },pins(["out"]));
    const ground = await client.addComponent("other.ground",{},pins(["pin"]));
    await client.connectWire(scope.instanceId,"G",ground.instanceId,"pin");
    for (const name of ["ch1","ch2","ch3","ch4"]) await client.connectWire(rail.instanceId,"out",scope.instanceId,name);
    for (let i = 0; i < 8; ++i) await client.connectWire(rail.instanceId,"out",logic.instanceId,`d${i}`);
    for (const item of [scope,logic]) await client.setProperty(item.instanceId,"sampleIntervalNs",1000);
    const earlyPosts: ElectricalHistoryBatch[] = [],earlyBuffer = new ElectricalHistoryBuffer();earlyBuffer.bind("early");
    const early = new ElectricalHistoryFlow("early",{
      read: (request) => client.getInstrumentHistory(logic.instanceId,request),
      decode: (chunk) => ({ componentId: logic.instanceId,logic: decodeInstrumentHistory("meters.logic_analyzer",chunk.state) as NonNullable<typeof earlyBuffer.payload>["logic"] }),
      post: async (batch) => { earlyPosts.push(batch);return true; },error: (message) => { throw new Error(message); },current: () => true,
    });
    flows.push(early);await early.poll();await settle();assert.equal(earlyPosts.length,0,"opening before first solve waits for descriptors");
    await client.step(5000);
    await early.poll();await settle();assert.equal(earlyPosts.length,1);
    assert.equal(early.processed(earlyBuffer.ingest(earlyPosts[0]!)),true);
    assert.deepEqual(earlyBuffer.payload!.logic!.timestampsNs,[0,1000,2000,3000,4000]);early.dispose();
    const captures = [scope,logic].map((item,index) => {
      const type = index === 0 ? "meters.oscope" : "meters.logic_analyzer", captureId = "native-" + index;
      const buffer = new ElectricalHistoryBuffer();buffer.bind(captureId);
      const posted: ElectricalHistoryBatch[] = [], errors: string[] = [];let reads = 0;
      const flow = new ElectricalHistoryFlow(captureId,{
        read: (request) => { ++reads;return client.getInstrumentHistory(item.instanceId,request); },
        decode: (chunk) => {
          const decoded = decodeInstrumentHistory(type,chunk.state);assert.ok(decoded,"production decoder works before catalogue arrival");
          return chunk.kind === "channelHistory" ? { componentId: item.instanceId,oscope: decoded as { channels: Array<{ timestampsNs: number[];values: number[] }> } } :
            { componentId: item.instanceId,logic: decoded as NonNullable<typeof buffer.payload>["logic"] };
        },
        post: async (batch) => { posted.push(batch);return false; },error: (message) => errors.push(message),current: () => true,
      },60_000);
      flows.push(flow);
      return { buffer,flow,posted,errors,reads: () => reads,consume: () => {
        const batch = posted.at(-1)!;assert.ok(batch);const receipt = buffer.ingest(batch);buffer.ingest(batch);
        assert.equal(flow.processed(receipt),true);assert.equal(flow.processed(receipt),false);
      },times: () => buffer.payload!.oscope?.channels[0]?.timestampsNs ?? buffer.payload!.logic!.timestampsNs };
    });
    for (const capture of captures) { await capture.flow.poll();await settle(); }
    await client.step(3000);
    for (const capture of captures) {
      await capture.flow.poll();assert.equal(capture.reads(),1,"no read cursor advance on post");
      capture.flow.resend();await settle();assert.equal(capture.posted[0],capture.posted[1]);
      capture.consume();await capture.flow.poll();await settle();capture.consume();
    }
    assert.deepEqual(captures[0]!.times(),Array.from({ length: 9 },(_,i) => i * 1000));
    assert.deepEqual(captures[1]!.times(),Array.from({ length: 8 },(_,i) => i * 1000));
    await client.stopSimulation();
    for (const capture of captures) { await capture.flow.poll();await settle(); }
    captures[1]!.consume();
    assert.deepEqual(captures[1]!.times(),captures[0]!.times(),"final digital tail drains through production flow");
    const oldGeneration = captures[1]!.posted.at(-1)!.generation;
    await client.step(1000);
    for (const capture of captures) { await capture.flow.poll();await settle();capture.consume(); }
    assert.ok(captures[1]!.posted.at(-1)!.generation > oldGeneration);
    assert.deepEqual(captures[0]!.times(),[0,1000]);assert.deepEqual(captures[1]!.times(),[0]);
    await client.stopSimulation();
    for (const capture of captures) await capture.flow.freeze();
    const frozenReads = captures.map((capture) => capture.reads());
    await client.removeComponent(scope.instanceId);await client.removeComponent(logic.instanceId);
    await captures[1]!.flow.poll();await settle();captures[1]!.consume();
    for (const capture of captures) await capture.flow.poll();
    assert.deepEqual(captures.map((capture) => capture.reads()),frozenReads,"component removal never triggers another native read");
    assert.deepEqual(captures[1]!.times(),[0,1000]);
    for (const capture of captures) assert.deepEqual(capture.errors,[]);
    assert.ok(captures[0]!.buffer.payload!.oscope!.channels.every((channel) => channel.values.every((value) => Math.abs(value - 3.3) < 1e-6)));
    assert.ok(captures[1]!.buffer.payload!.logic!.values.every((row) => row.every((value) => value === "1")));
    console.log(`ELECTRICAL_NATIVE profile=${profile} analog=9 digital=9 processedOnly=1 retry=1 finalTail=1 restart=1 values=1 uninitialized=1 retainedAfterRemove=1`);
  } catch (error) { console.error(output);throw error; }
  finally {
    for (const flow of flows) flow.dispose();await client.stop();
    const code = await Promise.race([exited,delay(3000).then(() => "timeout" as const)]);
    if (code === "timeout") { server.kill();await exited;throw new Error("Core did not shut down"); }
    assert.equal(code,0);
  }
  console.log(`Electrical flow real Core: PASS profile=${profile}`);
})().catch((error: unknown) => { console.error(error);process.exitCode = 1; });
