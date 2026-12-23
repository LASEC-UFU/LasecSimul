import * as vscode from "vscode";
import * as fs from "fs";
import * as path from "path";
import { randomUUID } from "crypto";
import type { InstrumentHistoryPayload } from "../webview/messages";
import { mergeScopeHistory } from "../webview/scopeMirror";
import { extensionRoot } from "../../extensionRoot";
import { showInAuxiliaryWindow } from "./standaloneWebview";
import type { CoreClient, InstrumentHistoryChunk } from "../../ipc/CoreClient";
import { ElectricalHistoryFlow } from "../../visual/ElectricalHistoryFlow";
import { ElectricalHistorySubscription } from "../../visual/ElectricalHistorySubscription";
import type { ElectricalHistoryBatch } from "../webview/electrical/historyProtocol";

type InstrumentRecord = {
  panel: vscode.WebviewPanel;
  latest?: InstrumentHistoryPayload;
  request: (sinceNs?: number) => void;
  exportData: (name: string, content: string) => void;
  updateProperty: (name: string, value: string | number | boolean) => void;
  saveSettings: (value: string) => void;
  setPauseCondition: (expression: string) => Promise<string | undefined>;
  native?: { client: CoreClient; instanceId: string; flow: ElectricalHistoryFlow; stopped: boolean; inactive: boolean };
};
const panels = new Map<string, InstrumentRecord>();

/** Floating auxiliary windows for the electrical oscilloscope and logic analyzer. */
export class ElectricalInstrumentPanel {
  static has(componentId: string): boolean { return panels.has(componentId); }
  static open(componentId: string, label: string, kind: "scope" | "logic" | "audio", request: (sinceNs?: number) => void,
    exportData: (name: string, content: string) => void,
    updateProperty: (name: string, value: string | number | boolean) => void,
    initialSettings = "", saveSettings: (value: string) => void = () => undefined,
    setPauseCondition: (expression: string) => Promise<string | undefined> = async () => undefined): void {
    const existing = panels.get(componentId);
    if (existing) { existing.panel.reveal(vscode.ViewColumn.Active); existing.request(); return; }
    const panel = vscode.window.createWebviewPanel("lasecsimul.electricalInstrument", label, vscode.ViewColumn.Active,
      { enableScripts: true, retainContextWhenHidden: true });
    const record: InstrumentRecord = { panel, request, exportData, updateProperty, saveSettings, setPauseCondition };
    panels.set(componentId, record);
    panel.onDidDispose(() => { record.native?.flow.dispose();if (panels.get(componentId) === record) panels.delete(componentId); });
    panel.webview.onDidReceiveMessage((message: { type?: string; sinceNs?: number; name?: string; content?: string; property?: string; value?: unknown; settings?: string; expression?: string; base64?: string }) => {
      if (message?.type === "historyProcessed") {
        record.native?.flow.processed(message);
      } else if (message?.type === "ready" || message?.type === "historyRequest") {
        if (message.type === "ready") { record.native?.flow.dispose();record.native = undefined; }
        record.request(message.type === "historyRequest" ? message.sinceNs : undefined);
        if (!record.native && record.latest) void panel.webview.postMessage({ type: "history", payload: record.latest });
      } else if (message?.type === "export" && typeof message.name === "string" && typeof message.content === "string") {
        record.exportData(message.name, message.content);
      } else if (kind === "audio" && message?.type === "exportAudio" && typeof message.base64 === "string") {
        void saveAudioWav(message.base64, label).catch((error: unknown) => {
          void panel.webview.postMessage({ type: "historyError", message: String(error) });
        });
      } else if (message?.type === "property" && typeof message.property === "string" && (typeof message.value === "boolean" || typeof message.value === "number" || typeof message.value === "string")) {
        record.updateProperty(message.property, message.value);
      } else if (message?.type === "settings" && typeof message.settings === "string") {
        record.saveSettings(message.settings);
      } else if (message?.type === "pauseCondition" && typeof message.expression === "string") {
        void record.setPauseCondition(message.expression).then((error) => panel.webview.postMessage({ type: "pauseConditionStatus", error, expression: message.expression }));
      }
    });
    panel.webview.html = instrumentHtml(panel.webview, label, kind, initialSettings);
    void showInAuxiliaryWindow(panel);
  }

  static update(payload: InstrumentHistoryPayload): void {
    const record = panels.get(payload.componentId);
    if (!record || record.native) return;
    if (payload.append && payload.oscope && record.latest?.oscope) {
      const channels = mergeScopeHistory(record.latest.oscope.channels, payload.oscope.channels, true);
      record.latest = { componentId: payload.componentId, oscope: { channels } };
    } else record.latest = payload;
    void record.panel.webview.postMessage({ type: "history", payload });
  }

  static async readNativeHistory(componentId: string, client: CoreClient, instanceId: string,
    decode: (chunk: InstrumentHistoryChunk) => InstrumentHistoryPayload | undefined, current: () => boolean,
    processed: (batch: ElectricalHistoryBatch) => void, executionActive = true): Promise<void> {
    const record = panels.get(componentId);
    if (!record) return;
    if (record.native?.stopped && !executionActive) { await record.native.flow.poll();return; }
    if (record.native?.client !== client || record.native.instanceId !== instanceId || record.native.stopped ||
        (record.native.inactive && executionActive)) {
      record.native?.flow.dispose();record.latest = undefined;
      const captureId = `electrical-${randomUUID()}`;
      const subscription = new ElectricalHistorySubscription(client,instanceId,captureId,(message) => {
        if (record.native?.flow.captureId === captureId)
          void record.panel.webview.postMessage({ type: "historyError", message });
      });
      const flow = new ElectricalHistoryFlow(captureId, {
        read: (request) => subscription.read(request), decode,
        acknowledge: (generation,toSeq) => subscription.acknowledge(generation,toSeq),
        release: () => subscription.release(),
        post: (batch) => record.panel.webview.postMessage(batch),
        error: (message) => { void record.panel.webview.postMessage({ type: "historyError", message, fatal: message.startsWith("Captura interrompida") }); },
        current: () => panels.get(componentId) === record && current(),
        processed,
      });
      record.native = { client, instanceId, flow, stopped: false, inactive: !executionActive };
      void record.panel.webview.postMessage({ type: "historyInit", captureId });
    }
    await record.native.flow.poll();
  }

  static async freezeNativeHistories(client: CoreClient): Promise<void> {
    for (const record of panels.values()) {
      for (;;) {
        const binding = record.native;
        if (!binding || binding.client !== client || binding.stopped) break;
        await binding.flow.freeze();
        if (record.native === binding) { binding.stopped = true;break; }
      }
    }
  }
}

async function saveAudioWav(base64: string, title: string): Promise<void> {
  if (base64.length > 90_000_000 || !/^[A-Za-z0-9+/]*={0,2}$/.test(base64)) throw new Error("WAV excedeu o limite ou tem codificação inválida");
  const bytes = Buffer.from(base64,"base64");
  if (bytes.length < 56 || bytes.toString("ascii",0,4) !== "RIFF" || bytes.toString("ascii",8,12) !== "WAVE" ||
      bytes.readUInt32LE(4) !== bytes.length - 8 || bytes.toString("ascii",48,52) !== "data" || bytes.readUInt32LE(52) !== bytes.length - 56)
    throw new Error("Arquivo WAV inválido");
  const name = title.replace(/[<>:"/\\|?*\x00-\x1f]/g,"_") || "audio";
  const target = await vscode.window.showSaveDialog({ defaultUri: vscode.Uri.file(path.join(vscode.workspace.workspaceFolders?.[0]?.uri.fsPath ?? require("os").homedir(),name+".wav")), filters: { "Áudio WAV": ["wav"] } });
  if (target) await vscode.workspace.fs.writeFile(target,bytes);
}

function instrumentHtml(webview: vscode.Webview, title: string, kind: "scope" | "logic" | "audio", settingsJson: string): string {
  const nonce = String(Date.now());
  const safeTitle = title.replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]!);
  const raw = fs.readFileSync(path.join(extensionRoot(), "media", kind === "audio" ? "audio-capture.html" : "electrical-instrument.html"), "utf8");
  return raw.replaceAll("{{CSP}}", webview.cspSource).replaceAll("{{NONCE}}", nonce)
    .replaceAll("{{HISTORY_MODULE}}", webview.asWebviewUri(vscode.Uri.file(path.join(extensionRoot(), "out-webview", "electrical", "ElectricalHistoryBuffer.js"))).toString())
    .replaceAll("{{AUDIO_MODULE}}", webview.asWebviewUri(vscode.Uri.file(path.join(extensionRoot(), "out-webview", "electrical", "AudioCaptureBuffer.js"))).toString())
    .replaceAll("{{TITLE}}", safeTitle).replaceAll("{{TITLE_JSON}}", JSON.stringify(title).replace(/</g, "\\u003c"))
    .replaceAll("{{KIND}}", kind).replaceAll("{{SETTINGS}}", JSON.stringify(settingsJson || "{}").replace(/</g, "\\u003c"));
}
