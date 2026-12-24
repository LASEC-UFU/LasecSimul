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
import { electricalHistoryReceipt } from "../webview/electrical/historyProtocol";
import { AudioJournal, exportAudioJournal, scanAudioJournal, type AudioJournalProgress } from "../../audio/AudioJournal";
import type {LiveAudioControl} from "../webview/electrical/liveAudioProtocol";
import {LiveAudioEncoder} from "../../audio/LiveAudioEncoder";
import {AudioHistoryPump} from "../../visual/AudioHistoryPump";

type InstrumentRecord = {
  panel: vscode.WebviewPanel;
  kind: "scope" | "logic" | "audio";
  audioJournal?: AudioJournal;
  audioPath?: string;
  audioPump?:AudioHistoryPump;
  audioSampleRateHz?:number;
  audioExecutionActive?:boolean;
  audioCurrent?:()=>boolean;
  diskChanging?: boolean;
  diskLatest?: AudioJournalProgress & {active:boolean};
  diskStatusId?: number;
  diskPending?: {id:number;progress:AudioJournalProgress & {active:boolean}};
  liveEnabled?:boolean;
  live?:{client:CoreClient;instanceId:string;flow:ElectricalHistoryFlow};
  liveControl?:LiveAudioControl;
  liveControlId?:number;
  liveControlPending?:{id:number;control:LiveAudioControl};
  latest?: InstrumentHistoryPayload;
  request: (sinceNs?: number) => void;
  exportData: (name: string, content: string) => void;
  updateProperty: (name: string, value: string | number | boolean) => void;
  saveSettings: (value: string) => void;
  setPauseCondition: (expression: string) => Promise<string | undefined>;
  native?: { client: CoreClient; instanceId: string; flow: ElectricalHistoryFlow; stopped: boolean; inactive: boolean };
};
const panels = new Map<string, InstrumentRecord>();
let audioControl:LiveAudioControl={status:'stopped',rate:1};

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
    const record: InstrumentRecord = { panel, kind, request, exportData, updateProperty, saveSettings, setPauseCondition };
    if(kind==='audio')record.audioPump=new AudioHistoryPump(()=>{
      if(panels.get(componentId)===record&&record.audioCurrent?.()&&record.native?.client.connected!==false)return record.request();else record.audioPump?.stop();
    },error=>{void panel.webview.postMessage({type:'historyError',message:String(error)});});
    panels.set(componentId, record);
    panel.onDidDispose(() => { record.audioPump?.dispose();record.native?.flow.dispose();record.live?.flow.dispose();
      void record.audioJournal?.close().catch(error=>vscode.window.showErrorMessage("Não foi possível sincronizar a gravação em "+record.audioPath+": "+String(error)));
      if (panels.get(componentId) === record) panels.delete(componentId); });
    panel.webview.onDidReceiveMessage((message: { type?: string; sinceNs?: number; name?: string; content?: string; property?: string; value?: unknown; settings?: string; expression?: string; base64?: string; statusId?:number; controlId?:number; receipt?:unknown }) => {
      if (message?.type === "historyProcessed") {
        record.native?.flow.processed(message);
      } else if(kind==='audio'&&message?.type==='audioLiveStart'){
        record.liveEnabled=true;record.liveControlPending=undefined;publishLiveControl(record,audioControl,true);record.request();
      } else if(kind==='audio'&&message?.type==='audioLiveStop'){
        record.liveEnabled=false;record.live?.flow.dispose();record.live=undefined;record.liveControlPending=undefined;
      } else if(kind==='audio'&&message?.type==='audioLiveProcessed'){
        record.live?.flow.processed(message.receipt);
      } else if(kind==='audio'&&message?.type==='audioLiveControlSeen'&&record.liveControlPending?.id===message.controlId && record.liveControlPending){
        const pending=record.liveControlPending;record.liveControlPending=undefined;
        if(record.liveControl && record.liveControl!==pending.control)publishLiveControl(record,record.liveControl,true);
      } else if (message?.type === "audioDiskStatusSeen" && record.diskPending && record.diskPending.id===message.statusId) {
        const previous=record.diskPending;record.diskPending=undefined;
        if(record.diskLatest && record.diskLatest!==previous.progress)publishDiskStatus(record,record.diskLatest);
      } else if (message?.type === "ready" || message?.type === "historyRequest") {
        if (message.type === "ready") { record.native?.flow.dispose();record.native = undefined;
          record.audioSampleRateHz=undefined;record.audioExecutionActive=false;record.audioCurrent=undefined;updateAudioPump(record);
          record.live?.flow.dispose();record.live=undefined;record.liveEnabled=false;record.liveControlPending=undefined;
          record.diskPending=undefined;if(record.diskLatest)publishDiskStatus(record,record.diskLatest); }
        record.request(message.type === "historyRequest" ? message.sinceNs : undefined);
        if (!record.native && record.latest) void panel.webview.postMessage({ type: "history", payload: record.latest });
      } else if (message?.type === "export" && typeof message.name === "string" && typeof message.content === "string") {
        record.exportData(message.name, message.content);
      } else if (kind === "audio" && message?.type === "exportAudio" && typeof message.base64 === "string") {
        void saveAudioWav(message.base64, label).catch((error: unknown) => {
          void panel.webview.postMessage({ type: "historyError", message: String(error) });
        });
      } else if (kind === "audio" && message?.type === "startAudioDisk" && !record.diskChanging && !record.audioJournal) {
        record.diskChanging=true;updateAudioPump(record);
        void (async()=>{
          const target=await vscode.window.showSaveDialog({filters:{"Gravação bruta de áudio":["lqaudio"]}});
          if(!target)return;if(target.scheme!=="file")throw new Error("Escolha um arquivo local para gravar o áudio");
          const journal=await AudioJournal.create(target.fsPath);
          if(panels.get(componentId)!==record){await journal.close();return;}
          record.audioJournal=journal;record.audioPath=journal.path;
          publishDiskStatus(record,{active:true,...journal.status});
          record.native?.flow.resend();
        })().catch(error=>panel.webview.postMessage({type:"historyError",message:"Não foi possível iniciar a gravação: "+String(error)}))
          .finally(()=>{record.diskChanging=false;record.request();});
      } else if (kind === "audio" && message?.type === "stopAudioDisk" && !record.diskChanging && record.audioJournal) {
        record.diskChanging=true;updateAudioPump(record);const journal=record.audioJournal;record.audioJournal=undefined;
        record.native?.flow.dispose();record.native=undefined;
        void journal.close().then(()=>publishDiskStatus(record,{active:false,...journal.status}))
          .catch(error=>panel.webview.postMessage({type:"historyError",message:"Erro ao encerrar a gravação: "+String(error)}))
          .finally(()=>{record.diskChanging=false;record.request();});
      } else if (kind === "audio" && message?.type === "exportAudioDisk") {
        void exportDiskRecording(record,typeof message.value==="number"?message.value:1)
          .catch(error=>panel.webview.postMessage({type:"historyError",message:String(error)}));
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
    processed: (batch: ElectricalHistoryBatch) => void, executionActive = true, control?:LiveAudioControl): Promise<void> {
    const record = panels.get(componentId);
    if (!record) return;
    record.audioExecutionActive=executionActive;record.audioCurrent=current;
    if(control)this.updateAudioControl(control);
    if (record.diskChanging) {updateAudioPump(record);return;}
    if (record.native?.stopped && !executionActive) { await record.native.flow.poll();updateAudioPump(record);return; }
    if (record.native?.client !== client || record.native.instanceId !== instanceId || record.native.stopped ||
        (record.native.inactive && executionActive)) {
      record.native?.flow.dispose();record.latest = undefined;record.audioSampleRateHz=undefined;
      const captureId = `electrical-${randomUUID()}`;
      const subscription = new ElectricalHistorySubscription(client,instanceId,captureId,(message) => {
        if (record.native?.flow.captureId === captureId)
          void record.panel.webview.postMessage({ type: "historyError", message });
      });
      const flow: ElectricalHistoryFlow = new ElectricalHistoryFlow(captureId, {
        read: (request) => subscription.read(request), decode:chunk=>{const payload=decode(chunk);if(payload?.audio)record.audioSampleRateHz=payload.audio.sampleRateHz;return payload;},
        acknowledge: (generation,toSeq) => subscription.acknowledge(generation,toSeq),
        release: () => subscription.release(),
        post: async (batch) => {
          const journal=record.audioJournal;
          if(record.kind==="audio" && journal && batch.payload.audio){
            const progress=await journal.append(batch);
            publishDiskStatus(record,{active:record.audioJournal===journal,...progress});
            // In disk mode the synchronized journal owns the receipt. A hidden
            // or full browser preview cannot discard data or bound the file.
            flow.processed(electricalHistoryReceipt(batch));return true;
          }
          return record.panel.webview.postMessage(batch);
        },
        error: (message) => { void record.panel.webview.postMessage({ type: "historyError", message, fatal: message.startsWith("Captura interrompida") }); },
        current: () => panels.get(componentId) === record && current(),
        processed,
      },1000,record.kind==='audio'?4096:1024);
      record.native = { client, instanceId, flow, stopped: false, inactive: !executionActive };
      void record.panel.webview.postMessage({ type: "historyInit", captureId });
    }
    await record.native.flow.poll();
    if(record.kind==='audio'&&record.liveEnabled&&executionActive&&audioControl.status!=='stopped'){
      if(record.live?.client!==client || record.live.instanceId!==instanceId){
        record.live?.flow.dispose();const captureId='audio-live-'+randomUUID();
        const subscription=new ElectricalHistorySubscription(client,instanceId,captureId,message=>{void record.panel.webview.postMessage({type:'audioLiveError',message});});
        const encoder=new LiveAudioEncoder(captureId);
        const flow:ElectricalHistoryFlow=new ElectricalHistoryFlow(captureId,{
          read:request=>subscription.read(request),decode,acknowledge:(generation,toSeq)=>subscription.acknowledge(generation,toSeq),release:()=>subscription.release(),
          post:batch=>record.panel.webview.postMessage(encoder.encode(batch)),error:message=>{if(!message.startsWith('Captura encerrada'))void record.panel.webview.postMessage({type:'audioLiveError',message});},
          current:()=>record.live?.flow===flow&&panels.get(componentId)===record&&current(),
        },1000,4096);
        record.live={client,instanceId,flow};void record.panel.webview.postMessage({type:'audioLiveInit',captureId});
      }
      await record.live.flow.poll();
    }
    updateAudioPump(record);
  }

  static updateAudioControl(control:LiveAudioControl):void{
    if(!Number.isFinite(control.rate)||control.rate<0)return;audioControl=control;
    for(const record of panels.values())if(record.kind==='audio'){
      if(control.status==='stopped'){record.live?.flow.dispose();record.live=undefined;}
      updateAudioPump(record);
      if(record.liveEnabled)publishLiveControl(record,control);
    }
  }

  static async freezeNativeHistories(client: CoreClient): Promise<void> {
    for (const record of panels.values()) {
      record.audioPump?.stop();
      record.audioExecutionActive=false;
      for (;;) {
        record.live?.flow.dispose();record.live=undefined;if(record.liveEnabled)publishLiveControl(record,{status:'stopped',rate:audioControl.rate});
        const binding = record.native;
        if (!binding || binding.client !== client || binding.stopped) break;
        await binding.flow.freeze();
        if(record.kind==="audio" && record.audioJournal)await binding.flow.drainFrozen();
        if (record.native === binding) { binding.stopped = true;break; }
      }
    }
  }
}

function updateAudioPump(record:InstrumentRecord):void{
  record.audioPump?.update({status:record.diskChanging||!record.audioExecutionActive||!record.audioCurrent?.()||!record.native||record.native.client.connected===false||record.native.stopped||record.native.inactive?'stopped':audioControl.status,
    rate:audioControl.rate,sampleRateHz:record.audioSampleRateHz});
}

function publishLiveControl(record:InstrumentRecord,control:LiveAudioControl,force=false):void{
  if(!force&&record.liveControl?.status===control.status&&record.liveControl.rate===control.rate)return;
  record.liveControl=control;if(record.liveControlPending)return;
  const pending={id:(record.liveControlId??0)+1,control};record.liveControlId=pending.id;record.liveControlPending=pending;
  void Promise.resolve(record.panel.webview.postMessage({type:'audioLiveControl',controlId:pending.id,...control}))
    .then(sent=>{if(!sent&&record.liveControlPending===pending)record.liveControlPending=undefined;})
    .catch(()=>{if(record.liveControlPending===pending)record.liveControlPending=undefined;});
}

/** Status is coalesced independently of durable data credits: at most one
 * unprocessed browser message plus the latest progress value, even when hidden. */
function publishDiskStatus(record:InstrumentRecord,progress:AudioJournalProgress & {active:boolean}):void{
  record.diskLatest=progress;if(record.diskPending)return;
  const pending={id:(record.diskStatusId??0)+1,progress};record.diskStatusId=pending.id;record.diskPending=pending;
  void Promise.resolve(record.panel.webview.postMessage({type:"audioDiskStatus",statusId:pending.id,...progress}))
    .then(sent=>{if(!sent && record.diskPending===pending)record.diskPending=undefined;})
    .catch(()=>{if(record.diskPending===pending)record.diskPending=undefined;});
}

async function exportDiskRecording(record:InstrumentRecord,fullScaleVolts:number):Promise<void>{
  await record.audioJournal?.flush();
  const selected=await vscode.window.showOpenDialog({canSelectMany:false,filters:{"Gravação bruta de áudio":["lqaudio"]},
    ...(record.audioPath?{defaultUri:vscode.Uri.file(record.audioPath)}:{})});
  const source=selected?.[0];if(!source)return;if(source.scheme!=="file")throw new Error("Escolha uma gravação local");
  const scan=await scanAudioJournal(source.fsPath);
  const epoch=await vscode.window.showQuickPick(scan.epochs.map((e,index)=>({label:`Trecho ${index+1}: ${e.rows} amostras a ${e.sampleRateHz} Hz`,description:`${e.firstNs??"—"} a ${e.lastNs??"—"} ns`,index})),{title:"Trecho da gravação"});
  if(!epoch)return;
  const format=await vscode.window.showQuickPick([{label:"CSV bruto: timestamps e volts",format:"csv" as const},{label:"WAV: áudio normalizado pela escala da janela",format:"wav" as const}],{title:"Formato de exportação"});
  if(!format)return;
  const target=await vscode.window.showSaveDialog({defaultUri:vscode.Uri.file(source.fsPath+`-trecho-${epoch.index+1}.`+format.format),filters:{[format.format.toUpperCase()]:[format.format]}});
  if(!target)return;if(target.scheme!=="file")throw new Error("Escolha um destino local");
  const result=await exportAudioJournal(source.fsPath,target.fsPath,epoch.index,format.format,fullScaleVolts);
  void record.panel.webview.postMessage({type:"historyError",message:`Exportadas ${result.rows} amostras; ${result.clipped} limitadas pela escala. Cauda incompleta fora do prefixo: ${result.ignoredTailBytes} bytes. O arquivo original foi preservado.`});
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
    .replaceAll("{{LIVE_MODULE}}", webview.asWebviewUri(vscode.Uri.file(path.join(extensionRoot(), "out-webview", "electrical", "LiveAudioMonitor.js"))).toString())
    .replaceAll("{{LIVE_WORKLET}}", webview.asWebviewUri(vscode.Uri.file(path.join(extensionRoot(), "media", "audio-live-worklet.js"))).toString())
    .replaceAll("{{TITLE}}", safeTitle).replaceAll("{{TITLE_JSON}}", JSON.stringify(title).replace(/</g, "\\u003c"))
    .replaceAll("{{KIND}}", kind).replaceAll("{{SETTINGS}}", JSON.stringify(settingsJson || "{}").replace(/</g, "\\u003c"));
}
