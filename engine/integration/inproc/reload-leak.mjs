// reload-leak.mjs: recarrega o firmware de uma placa STM32 N vezes no mesmo Core e mede a memoria privada do Core e dos QEMUs a cada
// recarga (LQEMU P5: o modulo de uma partida dentro do Core fica carregado). Rodar da raiz do repositorio:
//   node <este arquivo> --stm32-image bench-uart.elf --qemu-arm <exe> [--times 10]
import { execFileSync } from "node:child_process";
import { pathToFileURL } from "node:url";
import path from "node:path";

const repo = process.cwd();
const lib = (p) => import(pathToFileURL(path.join(repo, "scripts/lib", p)).href);
const { option, sleep, startCore } = await lib("board-session.mjs");
const { Stm32Board } = await lib("stm32-board.mjs");

const times = Number(option("times", "10"));
const memory = (pid) => {
  const out = execFileSync("powershell", ["-NoProfile", "-Command",
    `$c = @(Get-CimInstance Win32_Process -Filter "ParentProcessId=${pid} AND Name LIKE 'qemu-system%'" | % { Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue });` +
    `$m = 0; foreach ($p in $c) { $m += $p.PrivateMemorySize64 }; $o = Get-Process -Id ${pid}; "$($o.PrivateMemorySize64);$($o.WorkingSet64);$m;$($c.Count)"`],
    { windowsHide: true, encoding: "utf8" });
  const [priv, ws, qemu, count] = out.trim().split(";").map(Number);
  return { coreMB: Math.round(priv / 1048576), coreWsMB: Math.round(ws / 1048576), qemuMB: Math.round(qemu / 1048576), qemus: count };
};

const session = await startCore();
const { client } = session;
try {
  const board = new Stm32Board(client, "stm32f405", 0);
  await board.build();
  await client.setSimulationConfig({
    targetStepUs: 0, realTimeRate: 1, maxNonLinearIterations: 0, performanceProfiling: false, integrationMethod: "automatic",
    adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000, relativeTolerance: 1e-4, absoluteTolerance: 1e-9,
  });
  await client.run();
  for (let i = 0; i <= times; i++) {
    await board.start();
    const ok = await board.waitFor("[BENCH]", 30000);
    await sleep(500);
    const m = memory(session.pid);
    console.log(`partida ${i}: ${ok ? "ok" : "SEM [BENCH]"}; Core ${m.coreMB} MB privados (${m.coreWsMB} MB no conjunto de trabalho); QEMUs ${m.qemus}, ${m.qemuMB} MB`);
    if (!ok) break;
  }
  await client.stopSimulation(20000);
} catch (error) {
  console.log("ERRO", error, session.log().slice(-1500));
} finally {
  session.stop();
}
