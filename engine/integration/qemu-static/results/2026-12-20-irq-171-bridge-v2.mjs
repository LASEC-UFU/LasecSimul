// Optional benchmark observer; never loaded into the Core or QEMU DLL.
// SPDX-License-Identifier: GPL-3.0-or-later
import { spawn } from "node:child_process";
import { createInterface } from "node:readline";
import { fileURLToPath } from "node:url";
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";

export async function startHostOwnerMonitor(pid, tid, cpu, frequency = false) {
  if (process.platform !== "win32") throw new Error("--host-telemetry requires Windows");
  const script = fileURLToPath(new URL("./windows-owner-monitor.py", import.meta.url));
  const command = [script, "--pid", String(pid), "--tid", String(tid)];
  if (cpu !== undefined) command.push("--cpu", String(cpu));
  if (frequency) command.push("--frequency");
  const child = spawn(process.env.PYTHON ?? "python", command, { windowsHide: true, stdio: ["pipe", "pipe", "pipe"] });
  const queue = [], pending = [];
  let dead = false, stderr = "";
  const ended = new Promise(resolve => child.on("close", code => {
    dead = true;
    for (const p of pending.splice(0)) { clearTimeout(p.timer); p.reject(new Error(`host monitor exited ${code}: ${stderr}`)); }
    resolve(code);
  }));
  child.stderr.on("data", data => { stderr += data; });
  createInterface({ input: child.stdout }).on("line", line => {
    let value;
    try { value = JSON.parse(line); } catch { value = { error: `invalid monitor response: ${line}` }; }
    const waiter = pending.shift();
    if (waiter) { clearTimeout(waiter.timer); value.error ? waiter.reject(new Error(value.error)) : waiter.resolve(value); }
    else queue.push(value);
  });
  const read = () => {
    if (queue.length) {
      const value = queue.shift();
      return value.error ? Promise.reject(new Error(value.error)) : Promise.resolve(value);
    }
    if (dead) return Promise.reject(new Error("host monitor is closed"));
    return new Promise((resolve, reject) => {
      const waiter = { resolve, reject, timer: setTimeout(() => { child.kill(); reject(new Error("host monitor timed out")); }, 5000) };
      pending.push(waiter);
    });
  };
  const ask = op => { const response = read(); child.stdin.write(JSON.stringify({ op }) + "\n"); return response; };
  child.on("error", error => { for (const p of pending.splice(0)) { clearTimeout(p.timer); p.reject(error); } });
  let metadata;
  try { metadata = await read(); if (!metadata.ready) throw new Error("host monitor not ready"); }
  catch (error) { child.kill(); await ended; throw error; }
  return {
    metadata: { ...metadata, command, sourceSha256: createHash("sha256").update(readFileSync(script)).digest("hex") },
    sample: () => ask("sample"),
    async stop() {
      const result = await ask("stop");child.stdin.end();
      if (!result.stopped || await ended !== 0) throw new Error("host monitor did not stop cleanly");
      return result;
    },
  };
}
