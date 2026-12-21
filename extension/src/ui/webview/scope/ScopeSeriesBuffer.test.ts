import { strict as assert } from "assert";
import { ScopeSeriesBuffer } from "./ScopeSeriesBuffer";
import type { ScopeSeriesBatch } from "./seriesProtocol";

function batch(from: number, count: number, extra: Partial<ScopeSeriesBatch> = {}): ScopeSeriesBatch {
  return { type: "delta", captureId: "capture", batchId: from + 1, generation: 1, fromSeq: from, toSeq: from + count,
    fromEventSeq: 0, nextEventSeq: 0, tNs: Array.from({ length: count }, (_, i) => (from + i) * 1000),
    columns: [Array.from({ length: count }, (_, i) => from + i)], events: [], ...extra };
}

const buffer = new ScopeSeriesBuffer();buffer.begin("capture", 1);
const first = batch(0, 5, { fromEventSeq: 0, nextEventSeq: 1, events: [{ seq: 0, tNs: 0, kind: "start" }] });
assert.equal(buffer.ingest(first, { decimation: 1 })?.toSeq, 5);
assert.ok(buffer.times.every((time, index) => Math.abs(time - index * 1e-6) < 1e-18));
assert.deepEqual(buffer.values[0], [0,1,2,3,4]);
assert.equal(buffer.events.length, 1);
assert.equal(buffer.ingest(first, { decimation: 1 })?.toSeq, 5);assert.equal(buffer.times.length, 5, "retried batch is idempotent");
assert.equal(buffer.ingest({ ...first, captureId: "old" }, { decimation: 1 }), undefined);
assert.throws(() => buffer.ingest(batch(6, 2, { fromEventSeq: 1, nextEventSeq: 1 }), { decimation: 1 }), /fora de sequência/);
assert.equal(buffer.times.length, 5, "invalid batch commits no points");
buffer.clear();assert.equal(buffer.times.length, 0);
assert.equal(buffer.ingest(batch(5, 3, { fromEventSeq: 1, nextEventSeq: 1 }), { decimation: 1 })?.toSeq, 8);
assert.deepEqual(buffer.values[0], [5,6,7], "user clear retains transport sequence");
assert.throws(() => buffer.ingest(batch(8, 1, { fromEventSeq: 1, nextEventSeq: 1, tNs: [1] }), { decimation: 1 }));
const next = batch(0, 3, { generation: 2, columns: [[10,null,12]] });
buffer.ingest(next, { decimation: 1 });assert.equal(buffer.times.length, 3);assert.ok(Number.isNaN(buffer.values[0]![1]));
assert.equal(buffer.ingest(first, { decimation: 1 }), undefined, "older generation cannot clear new capture");
buffer.begin("capture", 1);buffer.ingest(batch(0, 5), { decimation: 2 });buffer.ingest(batch(5, 5), { decimation: 2 });
assert.deepEqual(buffer.values[0], [0,2,4,6,8], "explicit user decimation keeps phase across batches");
buffer.begin("capture", 1);buffer.ingest(batch(0, 50), { decimation: 1, limit: 16 });
assert.equal(buffer.times.length, 16);assert.equal(buffer.values[0]![0], 34, "only explicit user limit discards history");
buffer.begin("capture", 1);buffer.ingest(batch(0, 50_001), { decimation: 1 });
assert.equal(buffer.times.length, 50_001, "unlimited recording has no hidden 50k host compaction");
console.log("ScopeSeriesBuffer: PASS (timestamps, events, retries, generation, user clear/retention and 50001 rows)");
