// O processador e a memoria de um processo e dos filhos dele (o Core e os QEMUs que ele abriu), no Windows e no Linux.
import { execFileSync } from "node:child_process";
import fs from "node:fs";

/** [segundos de CPU do processo, soma dos filhos]; NaN se nao deu para ler. */
export function cpuSeconds(pid) {
  return usage(pid).slice(0, 2);
}

/** [CPU do processo (s), CPU dos filhos (s), memoria dos filhos (MB, o conjunto de trabalho), quantos filhos]. `name`: so' os
 * filhos com esse comeco de nome (no Windows todo programa de console tem tambem um conhost.exe filho). */
export function usage(pid, name = "") {
  try {
    if (process.platform === "win32") {
      // Uma linha so': com nenhum filho, o Measure-Object nao escreve nada e as linhas escorregariam.
      const out = execFileSync("powershell", ["-NoProfile", "-Command",
        `$c = @(Get-CimInstance Win32_Process -Filter "ParentProcessId=${pid} AND Name LIKE '${name}%'" | % { Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue });` +
        `$s = 0; $m = 0; foreach ($p in $c) { $s += $p.CPU; $m += $p.WorkingSet64 }; "$((Get-Process -Id ${pid}).CPU);$s;$m;$($c.Count)"`],
      { windowsHide: true, encoding: "utf8" });
      const [own, children, memory, count] = out.trim().split(";").map((v) => Number(v) || 0);
      return [own, children, memory / 1048576, count];
    }
    const stat = (p) => fs.readFileSync(`/proc/${p}/stat`, "utf8").split(") ")[1].split(" ");
    const ticks = (p) => { const f = stat(p); return (Number(f[11]) + Number(f[12])) / 100; };
    const rss = (p) => Number(/VmRSS:\s+(\d+)/.exec(fs.readFileSync(`/proc/${p}/status`, "utf8"))?.[1] ?? 0) / 1024;
    let children = [];
    try { children = execFileSync("pgrep", ["-P", String(pid), ...(name ? [`^${name}`] : [])], { encoding: "utf8" }).trim().split(/\s+/).filter(Boolean); } catch { /* nenhum */ }
    return [ticks(pid), children.reduce((sum, p) => sum + ticks(p), 0), children.reduce((sum, p) => sum + rss(p), 0), children.length];
  } catch {
    return [NaN, NaN, NaN, NaN];
  }
}
