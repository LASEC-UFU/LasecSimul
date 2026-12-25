"use strict";
// SPDX-License-Identifier: GPL-3.0-or-later
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const pair = require("./fpga-runtime-pair");
const repository = path.resolve(__dirname, "..");
const root = fs.mkdtempSync(path.join(os.tmpdir(), "lqemu-fpga-pair-"));
for (const name of pair.SOURCES) {
  const destination = path.join(root, name);
  fs.mkdirSync(path.dirname(destination), { recursive: true });
  fs.copyFileSync(path.join(repository, name), destination);
}
const core = path.join(root, "lasecsimul-core.exe"), vpi = path.join(root, "lasecsimul_vpi.dll");
fs.writeFileSync(core, "own core fixture"); fs.writeFileSync(vpi, "own VPI fixture");
const results = [];
function test(name, action) { action(); results.push({ name, passed: true }); }
function receipts() { pair.writeReceipt(root, "core", core); pair.writeReceipt(root, "vpi", vpi); }
test("missing receipts are refused", () => assert.throws(() => pair.verifyPair(root, core, vpi), /recibo FPGA ausente/));
receipts();
test("same-source pair is accepted", () => assert.equal(pair.verifyPair(root, core, vpi).core.sourceFingerprint, pair.sourceState(root).fingerprint));
test("modified core is refused", () => {
  fs.appendFileSync(core, "changed"); assert.throws(() => pair.verifyPair(root, core, vpi), /difere do recibo/); pair.writeReceipt(root, "core", core);
});
test("modified VPI is refused", () => {
  fs.appendFileSync(vpi, "changed"); assert.throws(() => pair.verifyPair(root, core, vpi), /difere do recibo/); pair.writeReceipt(root, "vpi", vpi);
});
test("old notification source is refused", () => {
  fs.appendFileSync(path.join(root, pair.SOURCES[0]), "\n/* changed source */\n");
  assert.throws(() => pair.verifyPair(root, core, vpi), /fontes anteriores/);
});
test("only one rebuilt side is refused", () => {
  pair.writeReceipt(root, "core", core); assert.throws(() => pair.verifyPair(root, core, vpi), /fontes anteriores/);
});
receipts();
test("source change during build cannot be stamped", () => {
  const state = pair.sourceState(root);
  fs.appendFileSync(path.join(root, pair.SOURCES[1]), "\n/* changed while building */\n");
  assert.throws(() => pair.writeReceipt(root, "core", core, state), /durante o build/);
});
receipts();
test("swapped component receipt is refused", () => {
  const receipt = JSON.parse(fs.readFileSync(pair.receiptPath(core), "utf8")); receipt.component = "vpi";
  fs.writeFileSync(pair.receiptPath(core), JSON.stringify(receipt));
  assert.throws(() => pair.verifyPair(root, core, vpi), /incompatível/); pair.writeReceipt(root, "core", core);
});
test("unknown receipt version is refused", () => {
  const receipt = JSON.parse(fs.readFileSync(pair.receiptPath(vpi), "utf8")); receipt.version = 2;
  fs.writeFileSync(pair.receiptPath(vpi), JSON.stringify(receipt));
  assert.throws(() => pair.verifyPair(root, core, vpi), /incompatível/); pair.writeReceipt(root, "vpi", vpi);
});
test("pair stays valid after relocation", () => {
  const directory = path.join(root, "relocated bundle with spaces"); fs.mkdirSync(directory);
  for (const binary of [core, vpi]) {
    fs.copyFileSync(binary, path.join(directory, path.basename(binary)));
    fs.copyFileSync(pair.receiptPath(binary), pair.receiptPath(path.join(directory, path.basename(binary))));
  }
  pair.verifyPair(root, path.join(directory, path.basename(core)), path.join(directory, path.basename(vpi)));
});
const report = { passed: true, cases: results, fixtureRoot: root, scope: "receipt consistency only; fixtures are not executable binaries" };
if (process.argv[2]) fs.writeFileSync(process.argv[2], JSON.stringify(report, null, 2) + "\n", { flag: "wx" });
console.log(JSON.stringify({ passed: true, cases: results.length }));
