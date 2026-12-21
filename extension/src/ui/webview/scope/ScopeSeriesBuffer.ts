import { scopeSeriesReceipt, type ScopeSeriesBatch, type ScopeSeriesEvent, type ScopeSeriesReceipt } from "./seriesProtocol.js";

export interface ScopeRecordingPolicy { decimation: number; limit?: number }

/** Recorded data behind the plot. Repainting can coalesce; capture receipt cannot precede processing. */
export class ScopeSeriesBuffer {
  times: number[] = [];
  values: number[][] = [];
  events: ScopeSeriesEvent[] = [];
  updates = 0;
  private captureId = "";
  private generation: number | undefined;
  private rows = 0;
  private nextEvent = 0;
  private sampleIndex = 0;
  private lastTimeNs: number | undefined;

  begin(captureId: string, columns: number): void {
    this.captureId = captureId;this.values = Array.from({ length: columns }, () => []);
    this.generation = undefined;this.rows = 0;this.nextEvent = 0;this.lastTimeNs = undefined;this.clear();
  }

  /** Explicit user clear affects displayed history, while delivery cursors keep their continuity. */
  clear(): void {
    this.times = [];this.values = this.values.map(() => []);this.events = [];this.updates = 0;this.sampleIndex = 0;
  }

  ingest(batch: ScopeSeriesBatch, policy: ScopeRecordingPolicy): ScopeSeriesReceipt | undefined {
    if (batch.captureId !== this.captureId || (this.generation !== undefined && batch.generation < this.generation)) return undefined;
    const same = batch.generation === this.generation;
    const rows = same ? this.rows : 0, events = same ? this.nextEvent : 0;
    if (same && batch.toSeq <= rows && batch.nextEventSeq <= events) return scopeSeriesReceipt(batch);
    const integer = (value: number): boolean => Number.isSafeInteger(value) && value >= 0;
    if (![batch.generation,batch.batchId,batch.fromSeq,batch.toSeq,batch.fromEventSeq,batch.nextEventSeq].every(integer) ||
        batch.fromSeq !== rows || batch.fromEventSeq !== events || batch.toSeq - rows !== batch.tNs.length ||
        batch.columns.length !== this.values.length || batch.columns.some((column) => column.length !== batch.tNs.length) ||
        batch.tNs.some((time, index) => !integer(time) || (index > 0 && time < batch.tNs[index - 1]!)) ||
        (same && this.lastTimeNs !== undefined && batch.tNs.length > 0 && batch.tNs[0]! < this.lastTimeNs) ||
        batch.nextEventSeq - events !== batch.events.length ||
        batch.events.some((event, index) => event.seq !== events + index || !integer(event.tNs)))
      throw new Error("lote Scope inválido ou fora de sequência; captura não confirmada");
    if (!same) { this.clear();this.generation = batch.generation;this.lastTimeNs = undefined; }
    const decimation = Number.isFinite(policy.decimation) ? Math.max(1, Math.floor(policy.decimation)) : 1;
    for (let i = 0; i < batch.tNs.length; ++i) if ((this.sampleIndex + i) % decimation === 0) {
      this.times.push(batch.tNs[i]! * 1e-9);
      batch.columns.forEach((column, index) => this.values[index]!.push(column[i] ?? NaN));
    }
    this.sampleIndex += batch.tNs.length;
    if (batch.tNs.length > 0) this.lastTimeNs = batch.tNs[batch.tNs.length - 1];
    this.events.push(...batch.events);
    if (policy.limit !== undefined && Number.isFinite(policy.limit)) {
      const drop = Math.max(0, this.times.length - Math.max(16, Math.floor(policy.limit)));
      if (drop > 0) {
        this.times.splice(0, drop);this.values.forEach((column) => column.splice(0, drop));
        const oldest = this.times[0]!;this.events = this.events.filter((event) => event.tNs * 1e-9 >= oldest);
      }
    }
    this.rows = batch.toSeq;this.nextEvent = batch.nextEventSeq;this.updates++;
    return scopeSeriesReceipt(batch);
  }
}
