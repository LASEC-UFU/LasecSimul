import { strict as assert } from "assert";
import { spawn } from "child_process";
import { existsSync } from "fs";
import { CoreClient } from "../ipc/CoreClient";
import { SeriesDrainRegistry } from "../lab/SeriesDrainRegistry";
import { ScopeSeriesFlow } from "./ScopeSeriesFlow";
import { ScopeSeriesBuffer } from "../ui/webview/scope/ScopeSeriesBuffer";
import type { ScopeSeriesBatch } from "../ui/webview/scope/seriesProtocol";
import { scopeSeriesReceipt } from "../ui/webview/scope/seriesProtocol";

const delay = (ms: number): Promise<void> => new Promise((resolve) => setTimeout(resolve, ms));

void (async () => {
  const executable = process.env.LASECSIMUL_TEST_CORE_SERVER;
  assert.ok(executable && existsSync(executable), "set LASECSIMUL_TEST_CORE_SERVER to freshly built core_bootstrap_test");
  const pipe = `lasecsimul-scope-flow-${process.pid}`;
  const server = spawn(executable, ["--serve-core", pipe], { windowsHide: true, stdio: ["ignore", "pipe", "pipe"] });
  let output = "";
  server.stdout.on("data", (chunk: Buffer) => { output = (output + chunk.toString()).slice(-32768); });
  server.stderr.on("data", (chunk: Buffer) => { output = (output + chunk.toString()).slice(-32768); });
  const exited = new Promise<number | null>((resolve, reject) => { server.once("exit", resolve);server.once("error", reject); });
  const client = new CoreClient(pipe, { connectTimeoutMs: 10_000, requestTimeoutMs: 5000 });
  const registry = new SeriesDrainRegistry();
  let active: ScopeSeriesFlow | undefined;
  let remove: (() => void) | undefined;
  try {
    await client.start();
    const source = await client.addComponent("control.constant", { value: 7 });
    for (const rate of [1, 1.5, 2, 2.5, 3, 0]) {
      await client.stopSimulation();
      await client.setSimulationConfig({ realTimeRate: rate, initialStepNs: 1000, maximumStepNs: 1000,
        minimumStepNs: 1, adaptiveTimeStep: false });
      const subscription = await client.subscribeSeries([{ instanceId: source.instanceId, port: "out" }],
        { periodNs: 1000, capacityRows: 8, lossless: true });
      const captureId = `rate-${rate}`, panel = new ScopeSeriesBuffer();panel.begin(captureId, 1);
      const posted: ScopeSeriesBatch[] = [], errors: unknown[] = [];
      let ackCalls = 0, loseReply = true;
      const flow = new ScopeSeriesFlow(captureId, subscription, 1, {
        post: async (batch) => { posted.push(batch);return true; },
        acknowledge: async (generation, rows, events) => {
          ackCalls++;
          const accepted = await client.acknowledgeSeries(subscription, generation, rows, events);
          if (loseReply) { loseReply = false;throw new Error("injected lost reply after native acknowledgement"); }
          return accepted;
        }, error: (error) => errors.push(error),
      });
      active = flow;remove = registry.add(flow);
      const waitTime = async (time: number): Promise<void> => {
        const until = Date.now() + 2000;
        for (;;) {
          const now = (await client.getSimulationTime()).simulatedNs;
          if (now === time) return;
          assert.ok(now < time, `time advanced past hold: ${now} > ${time}`);
          assert.ok(Date.now() < until, `time did not reach ${time}, now ${now}`);await delay(1);
        }
      };
      const read = async (): Promise<void> => {
        const until = Date.now() + 2000;
        for (;;) {
          const batch = registry.snapshot();assert.equal(batch.requests.length, 1);
          try {
            const frame = await client.getTelemetryFrame({ items: [], probes: [], series: batch.requests });
            batch.deliver(frame.series);await delay(0);return;
          } catch (error) {
            if (!(error instanceof Error) || !error.message.includes("telemetria ainda nao publicada") || Date.now() >= until) throw error;
            await delay(1);
          }
        }
      };
      await client.run();await waitTime(4000);await read();
      assert.equal(posted.length, 1);assert.equal(ackCalls, 0);assert.equal(registry.snapshot().requests.length, 0);
      await delay(20);assert.equal((await client.getSimulationTime()).simulatedNs, 4000);
      await client.setSimulationConfig({ realTimeRate: rate === 0 ? 3 : 0 });
      await delay(10);assert.equal((await client.getSimulationTime()).simulatedNs, 4000);
      await client.setSimulationConfig({ realTimeRate: rate });await client.pause();
      const receipt = panel.ingest(posted[0]!, { decimation: 1 })!;
      assert.equal(await flow.acknowledge(receipt), false, "injected lost native reply keeps pending batch");
      flow.resend();await delay(0);assert.equal(posted.length, 2);
      const repeated = panel.ingest(posted[1]!, { decimation: 1 })!;assert.equal(panel.times.length, 5);
      assert.equal(await flow.acknowledge(repeated), true, "actual Core accepts duplicate acknowledgement");
      await delay(15);assert.equal((await client.getSimulationTime()).simulatedNs, 4000, "ACK cannot resume user pause");
      await client.resume();
      for (let target = 9000; target <= 14000; target += 5000) {
        await waitTime(target);await read();const batch: ScopeSeriesBatch = posted[posted.length - 1]!;
        await delay(10);assert.equal((await client.getSimulationTime()).simulatedNs, target);
        assert.equal(await flow.acknowledge(panel.ingest(batch, { decimation: 1 })!), true);
      }
      assert.equal(panel.times.length, 15);assert.ok(panel.values[0]!.every((value) => value === 7));
      panel.times.forEach((time, index) => assert.ok(Math.abs(time - index * 1000 * 1e-9) < 1e-18));
      assert.equal(panel.events.length, 1);assert.equal(errors.length, 1);
      await client.stopSimulation();await client.run();await waitTime(4000);await read();
      const restarted = posted[posted.length - 1]!;
      assert.ok(restarted.generation > receipt.generation);
      assert.equal(await flow.acknowledge(receipt), false, "previous execution cannot release new generation");
      assert.equal(await flow.acknowledge(panel.ingest(restarted, { decimation: 1 })!), true);
      assert.equal(panel.times.length, 5);assert.equal(panel.times[0], 0);
      flow.dispose();remove();remove = undefined;active = undefined;
      assert.equal(await client.unsubscribeSeries(subscription), true);await client.stopSimulation();
      console.log(`SCOPE_FLOW rate=${rate} samples=15 held=1 pause=1 retry=1 restart=1 events=1`);
    }
  } catch (error) {
    console.error(output);throw error;
  } finally {
    active?.dispose();remove?.();await client.stop();
    const result = await Promise.race([exited, delay(3000).then(() => "timeout" as const)]);
    if (result === "timeout") { server.kill();await exited;throw new Error("Core server did not shut down"); }
    assert.equal(result, 0, "real Core server exits cleanly");
  }
  console.log("Scope real Core: PASS (six rates, native IPC, host flow and panel buffer)");
})().catch((error: unknown) => { console.error(error);process.exitCode = 1; });
