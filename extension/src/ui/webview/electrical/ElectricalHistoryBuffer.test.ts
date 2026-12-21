import { strict as assert } from "assert";
import { ElectricalHistoryBuffer } from "./ElectricalHistoryBuffer";
import type { ElectricalHistoryBatch } from "./historyProtocol";

const buffer = new ElectricalHistoryBuffer();buffer.bind("capture");
const analog = (from: number, count: number): ElectricalHistoryBatch => ({ type: "historyBatch", captureId: "capture",
  batchId: from / 1024 + 1, generation: 1, fromSeq: from, toSeq: from + count, reset: from === 0,
  payload: { componentId: "scope", oscope: { channels: [{ timestampsNs: Array.from({ length: count }, (_, i) => (from + i) * 1000),
    values: Array.from({ length: count }, (_, i) => from + i) }] } } });
for (let i = 0; i < 9; ++i) {
  const batch = analog(i * 1024,1024);buffer.ingest(batch);buffer.ingest(batch);
}
assert.equal(buffer.payload!.oscope!.channels[0]!.values.length,9216);
assert.equal(buffer.payload!.oscope!.channels[0]!.values[0],0,"no silent 4096-sample truncation");
const before = JSON.stringify(buffer.payload);
assert.throws(() => buffer.ingest({ ...analog(9216,1), fromSeq: 9217 }));
assert.equal(JSON.stringify(buffer.payload),before,"invalid batch leaves acquired history intact");
const reset: ElectricalHistoryBatch = { type: "historyBatch", captureId: "capture", batchId: 10, generation: 2,
  fromSeq: 9216, toSeq: 9217, reset: true, payload: { componentId: "logic", logic: { formatVersion: 2,
    channels: [{ channelId: "wide", source: "wide", label: "Wide bus", kind: "unsigned", width: 64, msb: 63, lsb: 0 }],
    timestampsNs: [0],values: [["9223372036854775809"]] } } };
buffer.ingest(reset);assert.equal(buffer.payload!.logic!.values[0]![0],"9223372036854775809");
assert.equal(buffer.payload!.logic!.timestampsNs[0],0,"generation, not last timestamp, defines restart");
const overflow = structuredClone(reset);overflow.batchId = 11;overflow.reset = false;overflow.fromSeq++;overflow.toSeq++;
overflow.payload.logic!.timestampsNs = [1000];overflow.payload.logic!.values = [["18446744073709551616"]];
assert.throws(() => buffer.ingest(overflow));assert.equal(buffer.payload!.logic!.values.length,1);
buffer.bind("new");assert.throws(() => buffer.ingest(reset),/Identidade/);
console.log("Electrical history buffer: PASS (9216 retained rows, idempotent retry, epochs, atomic rejection and packed64)");
