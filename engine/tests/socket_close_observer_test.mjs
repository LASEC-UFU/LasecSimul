// Real TCP differential: final data must not conceal EOF; data alone is not EOF.
// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import net from "node:net";
import { readFileSync, writeFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { observeSocketClosure } from "../../scripts/lib/socket-close-observer.mjs";
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
async function until(predicate) {
  for (const deadline = Date.now() + 2000; !predicate() && Date.now() < deadline;) await sleep(5);
  assert(predicate(), "TCP observation did not reach expected state within 2 seconds");
}
const cases = [];
for (const mode of ["legacy-with-data", "drained-with-data", "drained-open-peer", "legacy-empty-eof"]) {
  const payload = mode === "legacy-empty-eof" ? "" : "$W00#b7";
  let peer, socket;
  const server = net.createServer(accepted => {
    peer = accepted;
    if (mode === "drained-open-peer") peer.write(payload);
    else peer.end(payload);
  });
  await new Promise(resolve => server.listen(0, "127.0.0.1", resolve));
  try {
    socket = net.createConnection({ host: "127.0.0.1", port: server.address().port });
    let legacyClosed = false;
    const state = mode.startsWith("drained") ? observeSocketClosure(socket) : undefined;
    if (!state) { socket.on("error", () => {}); socket.once("close", () => { legacyClosed = true; }); }
    await new Promise((resolve, reject) => { socket.once("connect", resolve); socket.once("error", reject); });
    if (mode === "legacy-with-data") {
      await until(() => socket.readableLength === payload.length);
      await sleep(50);
      assert.equal(legacyClosed, false);
      const before = { closed: legacyClosed, readableLength: socket.readableLength };
      socket.resume(); await until(() => legacyClosed);
      cases.push({ mode, before, afterDrain: { closed: legacyClosed, readableLength: socket.readableLength } });
    } else if (mode === "drained-open-peer") {
      await until(() => state.receivedBytes === payload.length);
      await sleep(50); assert.equal(state.closed, false); assert.equal(state.endSeen, false);
      const before = { ...state };
      peer.end(); await until(() => state.closed);
      cases.push({ mode, beforePeerEnd: before, afterPeerEnd: { ...state } });
    } else {
      await until(() => state ? state.closed : legacyClosed);
      if (state) { assert.equal(state.endSeen, true); assert.equal(state.receivedBytes, payload.length); }
      cases.push({ mode, observation: state ? { ...state } : { closed: legacyClosed } });
    }
  } finally { socket?.destroy(); peer?.destroy(); await new Promise(resolve => server.close(resolve)); }
}
const at = process.argv.indexOf("--output");
const sha = url => createHash("sha256").update(readFileSync(url)).digest("hex");
if (at >= 0) writeFileSync(process.argv[at + 1], JSON.stringify({ passed: true, cases,
  fixtureSha256: sha(new URL(import.meta.url)),
  observerSha256: sha(new URL("../../scripts/lib/socket-close-observer.mjs", import.meta.url)) }, null, 2) + "\n");
console.log("Socket closure observer: four real TCP cases passed, including open-peer negative control.");
