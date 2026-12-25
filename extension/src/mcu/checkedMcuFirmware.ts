import * as fs from "fs";
import * as path from "path";
import { createHash } from "crypto";
import * as vscode from "vscode";
import type { CoreClient } from "../ipc/CoreClient";
import type { ProjectCheckedMcuConfig } from "../project/ProjectTypes";
import { validateCheckedMcuConfig } from "../project/checkedMcuProject";

type Profile = ProjectCheckedMcuConfig["profile"];
const setting = (profile: Profile) => profile === "stm32f411ce" ? "stm32f411ProviderPath" : profile === "sam3x-pio-clock" ? "sam3xProviderPath" : "avrProviderPath";
const loaded = new WeakMap<CoreClient, Map<string, { executionId: string; key: string }>>();

function providerPath(profile: Profile): string {
  return vscode.workspace.getConfiguration("lasecsimul.lqemu").get<string>(setting(profile), "").trim();
}

/** Environment configuration, never a path copied from a project into a DLL load. */
export async function chooseCheckedProviderIfMissing(profile: Profile = "avr-gpio"): Promise<boolean> {
  const configured = providerPath(profile), name = profile === "stm32f411ce" ? "ARM STM32F411CE" : profile === "sam3x-pio-clock" ? "ARM SAM3X" : "AVR";
  if (path.isAbsolute(configured) && fs.existsSync(configured)) return true;
  const selected = (await vscode.window.showOpenDialog({ canSelectMany: false,
    filters: { [`Provider ${name} experimental`]: ["dll"] }, title: `Selecionar provider ${name} experimental do LQEMU` }))?.[0];
  if (!selected) return false;
  await vscode.workspace.getConfiguration("lasecsimul.lqemu").update(setting(profile), selected.fsPath, vscode.ConfigurationTarget.Global);
  return true;
}

function digest(file: string): string {
  const fd = fs.openSync(file, "r");
  try {
    if (!fs.fstatSync(fd).isFile()) throw new Error(`Arquivo LQEMU invalido: ${file}`);
    const hash = createHash("sha256"), buffer = Buffer.allocUnsafe(64 * 1024);
    for (;;) { const size = fs.readSync(fd, buffer, 0, buffer.length, null); if (!size) break; hash.update(buffer.subarray(0, size)); }
    return hash.digest("hex");
  } finally { fs.closeSync(fd); }
}

/** Start must already have opened an execution, preferably startPaused. A new
 * execution always gets a fresh native binding, even with the same component ID. */
export async function loadCheckedProjectFirmware(client: CoreClient, instanceId: string, firmwarePath: string,
  config: ProjectCheckedMcuConfig | undefined, projectDir: string): Promise<boolean> {
  const profile = validateCheckedMcuConfig("mcu.checked", config)!;
  const cpuLibrary = providerPath(profile.profile);
  if (!path.isAbsolute(cpuLibrary)) throw new Error(`Configure o caminho absoluto de lasecsimul.lqemu.${setting(profile.profile)} antes de rodar.`);
  const chipDescriptor = path.resolve(projectDir, profile.chipDescriptor);
  const format = path.extname(firmwarePath).toLowerCase();
  if (format !== ".elf" && format !== ".bin") throw new Error("O perfil MCU checked aceita firmware ELF ou BIN.");
  const key = JSON.stringify([profile.profile, cpuLibrary, chipDescriptor, firmwarePath, digest(cpuLibrary), digest(chipDescriptor), digest(firmwarePath)]);
  const { sessionExecutionId } = await client.getExecutionIdentity();
  if (!/^[1-9][0-9]*$/.test(sessionExecutionId)) throw new Error("O firmware checked requer uma execucao ativa do Core.");
  const previous = loaded.get(client)?.get(instanceId);
  if (previous?.executionId === sessionExecutionId) {
    if (previous.key === key) return false;
    throw new Error("O firmware, descritor ou provider mudou. Pare a simulacao antes de recarregar o MCU checked.");
  }
  const firmwareFormat = format === ".elf" ? "elf" as const : "bin" as const;
  const result = profile.profile !== "avr-gpio"
    ? (await client.loadCheckedMcuFirmwareGroup([{ instanceId, cpuLibrary, chipDescriptor, firmwarePath, firmwareFormat }])).instances[0]!
    : await client.loadCheckedMcuFirmware(instanceId, firmwarePath, { cpuLibrary, chipDescriptor, firmwareFormat });
  if (result.runtimeIdentity.sessionExecutionId !== sessionExecutionId)
    throw new Error("A execucao do Core mudou durante a carga do firmware checked.");
  let entries = loaded.get(client);
  if (!entries) { entries = new Map(); loaded.set(client, entries); }
  entries.set(instanceId, { executionId: sessionExecutionId, key });
  return true;
}
