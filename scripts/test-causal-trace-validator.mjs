import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const validator = path.join(root, "scripts", "validate-causal-trace.mjs");
const temp = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-trace-validator-"));

function writeCoreTrace(filename, qpcTicks) {
  const recordSize = 120;
  const events = [20, 21, 1, 2, 22, 23];
  const buffer = Buffer.alloc(64 + events.length * recordSize);
  buffer.write("LSCTRCE1", 0, "ascii");
  buffer.writeUInt32LE(2, 8);
  buffer.writeUInt32LE(recordSize, 12);
  buffer.writeBigUInt64LE(1n, 16); // run id
  buffer.writeBigUInt64LE(10_000_000n, 24); // QPC frequency
  buffer.writeBigUInt64LE(100n, 32); // QPC start
  buffer.writeBigUInt64LE(BigInt(events.length), 40);
  buffer.writeBigUInt64LE(0n, 48); // dropped
  buffer.writeBigUInt64LE(BigInt(events.length), 56);
  events.forEach((event, index) => {
    const offset = 64 + index * recordSize;
    buffer.writeBigUInt64LE(1n, offset); // run id
    buffer.writeBigUInt64LE(101n, offset + 8); // session execution id
    buffer.writeBigUInt64LE(7n, offset + 16); // runtime id
    buffer.writeBigUInt64LE(3n, offset + 24); // launch generation
    buffer.writeBigUInt64LE(9n, offset + 32); // transaction
    buffer.writeBigUInt64LE(BigInt(index + 1), offset + 40); // event sequence
    buffer.writeBigUInt64LE(0n, offset + 48); // dependency sequence
    buffer.writeBigUInt64LE(500n, offset + 56); // virtual ns
    buffer.writeBigUInt64LE(BigInt(qpcTicks[index]), offset + 64);
    buffer.writeUInt16LE(event, offset + 80);
  });
  fs.writeFileSync(filename, buffer);
}

function validate(filename) {
  const result = spawnSync(process.execPath, [validator, filename], { encoding: "utf8" });
  assert.equal(result.error, undefined, result.error?.message);
  const summary = JSON.parse(result.stdout);
  return { status: result.status, summary };
}

try {
  const validPath = path.join(temp, "valid.trace");
  writeCoreTrace(validPath, [100, 101, 102, 103, 104, 105]);
  const valid = validate(validPath);
  assert.equal(valid.status, 0);
  assert.equal(valid.summary.causalValid, true);
  assert.equal(valid.summary.crossProcessSampleInversions, 0);

  const inversionPath = path.join(temp, "cross-process-inversion.trace");
  writeCoreTrace(inversionPath, [100, 103, 102, 104, 105, 106]);
  const inversion = validate(inversionPath);
  assert.equal(inversion.status, 2);
  assert.equal(inversion.summary.crossProcessSampleInversions, 1);
  assert.equal(inversion.summary.causalValid, false);

  console.log("Causal trace validator: 2 passed, 0 failed");
} finally {
  fs.rmSync(temp, { recursive: true, force: true });
}
