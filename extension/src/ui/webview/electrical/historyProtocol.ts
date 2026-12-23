import type { InstrumentHistoryPayload } from "../messages";

export interface ElectricalHistoryBatch {
  type: "historyBatch";
  captureId: string;
  batchId: number;
  generation: number;
  fromSeq: number;
  toSeq: number;
  reset: boolean;
  payload: InstrumentHistoryPayload;
}

export interface ElectricalHistoryReceipt {
  type: "historyProcessed";
  captureId: string;
  batchId: number;
  generation: number;
  toSeq: number;
}

export function electricalHistoryReceipt(batch: Pick<ElectricalHistoryBatch,'captureId'|'batchId'|'generation'|'toSeq'>): ElectricalHistoryReceipt {
  return { type: "historyProcessed", captureId: batch.captureId, batchId: batch.batchId,
    generation: batch.generation, toSeq: batch.toSeq };
}
