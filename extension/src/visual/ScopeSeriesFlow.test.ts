import { strict as assert } from "assert";
import { ScopeSeriesFlow } from "./ScopeSeriesFlow";
import { ScopeSeriesBuffer } from "../ui/webview/scope/ScopeSeriesBuffer";
import type { SeriesChunkDto } from "../ipc/CoreClient";
import type { ScopeSeriesBatch } from "../ui/webview/scope/seriesProtocol";
import { scopeSeriesReceipt } from "../ui/webview/scope/seriesProtocol";

function chunk(from = 0, count = 5, generation = 1): SeriesChunkDto {
  return { subscriptionId: 7, generation, fromSeq: from, toSeq: from + count, lost: 0, more: false,
    tNs: Array.from({ length: count }, (_, i) => (from + i) * 1000), columns: [Array(count).fill(7)], resolved: [1],
    events: from === 0 ? [{ seq: 0, tNs: 0, kind: "start" }] : [], nextEventSeq: 1 };
}

void (async () => {
  const posted: ScopeSeriesBatch[] = [], native: number[][] = [], errors: unknown[] = [];
  let resolveAck: ((accepted: boolean) => void) | undefined;
  const flow = new ScopeSeriesFlow("capture", 7, 1, {
    post: async (batch) => { posted.push(batch);return true; },
    acknowledge: async (...receipt) => { native.push(receipt);return new Promise<boolean>((resolve) => { resolveAck = resolve; }); },
    error: (error) => errors.push(error),
  });
  flow.deliver(chunk());await new Promise<void>((r) => setImmediate(r));
  assert.equal(posted.length, 1);assert.equal(native.length, 0, "post success must not acknowledge native data");
  assert.equal(flow.request(), undefined);flow.deliver(chunk(0, 7));assert.equal(posted.length, 1, "one bounded pending batch");
  assert.equal(await flow.acknowledge({ ...scopeSeriesReceipt(posted[0]!), captureId: "old" }), false);
  assert.equal(await flow.acknowledge({ ...scopeSeriesReceipt(posted[0]!), toSeq: 6 }), false);assert.equal(native.length, 0);
  const panel = new ScopeSeriesBuffer();panel.begin("capture", 1);
  const receipt = panel.ingest(posted[0]!, { decimation: 1 })!;
  const pending = flow.acknowledge(receipt);assert.equal(native.length, 1);assert.equal(flow.request(), undefined);
  assert.equal(await flow.acknowledge(receipt), false, "no concurrent acknowledgements");
  resolveAck!(true);assert.equal(await pending, true);assert.equal(flow.request()?.sinceSeq, 5);
  flow.deliver(chunk(3, 5));await new Promise<void>((r) => setImmediate(r));
  assert.deepEqual(posted[1]!.tNs, [5000,6000,7000], "overlapping in-flight read trims only previously processed prefix");
  panel.ingest(posted[1]!, { decimation: 1 });assert.equal(panel.times.length, 8);
  flow.resend();await new Promise<void>((r) => setImmediate(r));
  assert.equal(posted[2]!.batchId, posted[1]!.batchId);panel.ingest(posted[2]!, { decimation: 1 });assert.equal(panel.times.length, 8);
  const last = flow.acknowledge(scopeSeriesReceipt(posted[2]!));resolveAck!(true);await last;
  flow.deliver(chunk(9, 1));assert.equal(flow.request(), undefined);assert.equal(errors.length, 1, "gap fails closed");flow.dispose();

  let attempts = 0, posts = 0;
  const retry = new ScopeSeriesFlow("retry", 7, 1, {
    post: async () => { posts++;return posts > 1; },
    acknowledge: async () => { if (++attempts === 1) throw new Error("lost native reply");return true; }, error: () => {},
  }, 5);
  retry.deliver(chunk());await new Promise((r) => setTimeout(r, 20));assert.ok(posts > 1, "failed panel delivery retries without ACK");
  assert.equal(await retry.acknowledge({ ...scopeSeriesReceipt(posted[0]!), captureId: "retry" }), false);
  assert.equal(retry.request(), undefined, "lost native reply keeps same pending batch");
  assert.equal(await retry.acknowledge({ ...scopeSeriesReceipt(posted[0]!), captureId: "retry" }), true);retry.dispose();
  const before = posts;await new Promise((r) => setTimeout(r, 15));assert.equal(posts, before, "dispose cancels retry timer");

  let late = 0;
  const disposed = new ScopeSeriesFlow("closed", 7, 1, { post: async () => { late++;return true; }, acknowledge: async () => true, error: () => {} });
  disposed.deliver(chunk());disposed.dispose();await new Promise<void>((r) => setImmediate(r));assert.equal(late, 0);
  console.log("ScopeSeriesFlow: PASS (processed-only ACK, bounded pending, overlap, stale receipt, retries and disposal)");
})().catch((error: unknown) => { console.error(error);process.exitCode = 1; });
