// SPDX-License-Identifier: GPL-3.0-or-later
import { electricalHistoryReceipt, type ElectricalHistoryBatch, type ElectricalHistoryReceipt } from "./historyProtocol.js";

export interface AudioHistoryPage { sampleRateHz: number; timestampsNs: string[]; values: number[] }
export function audioWavHeader(rate: number, rows: number): Uint8Array {
  if (!Number.isInteger(rate) || rate < 1 || rate > 192000 || !Number.isSafeInteger(rows) || rows < 0 || 48 + rows*4 > 0xffffffff)
    throw new Error("WAV excede RIFF de 32 bits ou possui taxa/tamanho inválido");
  const bytes=new Uint8Array(56),view=new DataView(bytes.buffer);
  const tag=(at:number,text:string):void=>{for(let i=0;i<text.length;++i)bytes[at+i]=text.charCodeAt(i);};
  tag(0,"RIFF");view.setUint32(4,48+rows*4,true);tag(8,"WAVE");tag(12,"fmt ");view.setUint32(16,16,true);
  view.setUint16(20,3,true);view.setUint16(22,1,true);view.setUint32(24,rate,true);view.setUint32(28,rate*4,true);
  view.setUint16(32,4,true);view.setUint16(34,32,true);tag(36,"fact");view.setUint32(40,4,true);view.setUint32(44,rows,true);
  tag(48,"data");view.setUint32(52,rows*4,true);return bytes;
}
/** Exact raw volts/timestamps. Capacity is explicit; a full recording never ACKs new rows. */
export class AudioCaptureBuffer {
  private captureId = "";
  private generation?: number;
  private nextSeq?: number;
  private last?: ElectricalHistoryReceipt;
  private chunks: Array<{ at: BigUint64Array; volts: Float64Array }> = [];
  private first?: bigint;
  private latest?: bigint;
  private sequenceRows = 0;
  rows = 0;
  sampleRateHz = 0;
  constructor(readonly maximumRows = 16_000_000) {
    if (!Number.isSafeInteger(maximumRows) || maximumRows < 1 || maximumRows > 16_000_000) throw new Error("Limite de áudio inválido");
  }
  bind(captureId: string): void { this.captureId = captureId;this.clear(); }
  clear(): void { this.generation = this.nextSeq = undefined;this.last = undefined;this.chunks = [];this.rows = this.sampleRateHz = this.sequenceRows = 0;this.first = this.latest = undefined; }
  /** Discard stored data without forgetting which batch was already received. */
  discard(): void { this.chunks = [];this.rows = 0; }
  ingest(batch: ElectricalHistoryBatch): ElectricalHistoryReceipt {
    if (batch.captureId !== this.captureId || !this.captureId) throw new Error("Captura de áudio incorreta");
    if (this.last && batch.batchId === this.last.batchId && batch.generation === this.last.generation && batch.toSeq === this.last.toSeq)
      return this.last;
    const p = batch.payload.audio;
    if (!p || !Number.isInteger(p.sampleRateHz) || p.sampleRateHz < 1 || p.sampleRateHz > 192000 ||
        !Number.isSafeInteger(batch.batchId) || batch.batchId < 1 ||
        !Number.isSafeInteger(batch.generation) || batch.generation < 1 ||
        !Number.isSafeInteger(batch.fromSeq) || !Number.isSafeInteger(batch.toSeq) || batch.fromSeq < 0 ||
        batch.toSeq < batch.fromSeq || batch.toSeq - batch.fromSeq !== p.values.length || p.timestampsNs.length !== p.values.length ||
        (this.last && batch.batchId <= this.last.batchId)) throw new Error("Página de áudio inválida");
    const fresh = this.generation === undefined || batch.generation !== this.generation;
    if ((!fresh && (batch.reset || batch.fromSeq !== this.nextSeq || p.sampleRateHz !== this.sampleRateHz)) ||
        (fresh && this.generation !== undefined && !batch.reset)) throw new Error("Lacuna no áudio ou mudança de época sem reset");
    // Preserve an unsaved recording across an unexpected new execution. A user
    // can explicitly discard it; a reset must never silently delete raw data.
    if (fresh && this.rows) throw new Error("Nova execução: exporte ou descarte a gravação anterior para continuar");
    if (this.rows + p.values.length > this.maximumRows) throw new Error("Gravação cheia: exporte e descarte para continuar. A captura está retida sem perder dados.");
    if (!Number.isSafeInteger(this.sequenceRows+p.values.length)) throw new Error("Sequência de áudio excedeu a precisão do contador");
    const at = new BigUint64Array(p.values.length), volts = new Float64Array(p.values.length);
    let previous = fresh ? undefined : this.latest, first = fresh ? undefined : this.first;
    const sequenceRows = fresh ? 0 : this.sequenceRows;
    for (let i = 0; i < p.values.length; ++i) {
      const raw = p.timestampsNs[i]!;
      if (!/^(0|[1-9][0-9]*)$/.test(raw)) throw new Error("Timestamp de áudio inválido");
      const time = BigInt(raw), value = p.values[i]!;
      if (time >= 0xffffffffffffffffn || !Number.isFinite(value) || (previous !== undefined && time <= previous))
        throw new Error("Amostra de áudio inválida ou fora de ordem");
      first ??= time;
      const phase = (time - first) * BigInt(p.sampleRateHz) - BigInt(sequenceRows + i) * 1_000_000_000n;
      if (phase <= -BigInt(p.sampleRateHz) || phase >= BigInt(p.sampleRateHz)) throw new Error("Grade temporal do áudio descontínua");
      at[i] = time;volts[i] = value;previous = time;
    }
    if (at.length) this.chunks.push({ at, volts });
    this.first = first;this.latest = previous;this.rows += at.length;this.sequenceRows = sequenceRows+at.length;this.sampleRateHz = p.sampleRateHz;
    this.generation = batch.generation;this.nextSeq = batch.toSeq;this.last = electricalHistoryReceipt(batch);
    return this.last;
  }
  /** IEEE float32 WAV for playback/export; raw double volts stay untouched. */
  wav(fullScaleVolts: number): { bytes: Uint8Array; clipped: number } {
    if (!this.rows || !Number.isFinite(fullScaleVolts) || fullScaleVolts <= 0) throw new Error("Escala ou gravação de áudio inválida");
    const bytes = new Uint8Array(56 + 4 * this.rows), view = new DataView(bytes.buffer);
    bytes.set(audioWavHeader(this.sampleRateHz,this.rows));
    let offset = 56, clipped = 0;
    for (const chunk of this.chunks) for (const value of chunk.volts) {
      const normalized = value / fullScaleVolts;if (Math.abs(normalized) > 1) ++clipped;
      view.setFloat32(offset,Math.max(-1,Math.min(1,normalized)),true);offset += 4;
    }
    return { bytes, clipped };
  }
  *rawRows(): IterableIterator<{ timestampNs: bigint; volts: number }> {
    for (const chunk of this.chunks) for (let i = 0; i < chunk.at.length; ++i) yield { timestampNs: chunk.at[i]!, volts: chunk.volts[i]! };
  }
}
