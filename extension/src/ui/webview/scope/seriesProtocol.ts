/** Scope capture transport. Acknowledgement means the data was processed, not merely posted. */
export interface ScopeSeriesReceipt {
  type: "seriesProcessed";
  captureId: string;
  batchId: number;
  generation: number;
  toSeq: number;
  nextEventSeq: number;
}

export interface ScopeSeriesEvent {
  seq: number;
  tNs: number;
  kind: string;
  instanceId?: string;
  name?: string;
  value?: number;
}

export interface ScopeSeriesBatch {
  type: "delta";
  captureId: string;
  batchId: number;
  generation: number;
  fromSeq: number;
  toSeq: number;
  fromEventSeq: number;
  nextEventSeq: number;
  tNs: number[];
  columns: Array<Array<number | null>>;
  events: ScopeSeriesEvent[];
}

export function scopeSeriesReceipt(batch: ScopeSeriesBatch): ScopeSeriesReceipt {
  return { type: "seriesProcessed", captureId: batch.captureId, batchId: batch.batchId,
    generation: batch.generation, toSeq: batch.toSeq, nextEventSeq: batch.nextEventSeq };
}
