import type { InstrumentHistoryPayload } from "../messages";
import { electricalHistoryReceipt, type ElectricalHistoryBatch, type ElectricalHistoryReceipt } from "./historyProtocol.js";

/** Acquisition storage is independent of the visible time window and drawing pause. */
export class ElectricalHistoryBuffer {
  payload?: InstrumentHistoryPayload;
  private captureId?: string;
  private generation?: number;
  private nextSeq?: number;
  private batchId = 0;
  private signature?: string;

  bind(captureId: string): void {
    this.captureId = captureId;this.generation = undefined;this.nextSeq = undefined;
    this.batchId = 0;this.signature = undefined;this.payload = undefined;
  }

  ingest(batch: ElectricalHistoryBatch): ElectricalHistoryReceipt {
    if (batch.captureId !== this.captureId || !Number.isSafeInteger(batch.batchId) || batch.batchId < 1 ||
        !Number.isSafeInteger(batch.generation) || batch.generation < 1 ||
        !Number.isSafeInteger(batch.fromSeq) || batch.fromSeq < 0 || !Number.isSafeInteger(batch.toSeq) || batch.toSeq < batch.fromSeq)
      throw new Error("Identidade ou sequência de captura inválida");
    const signature = JSON.stringify(batch);
    if (batch.batchId === this.batchId && signature === this.signature) return electricalHistoryReceipt(batch);
    const same = this.generation === batch.generation;
    if (batch.batchId !== this.batchId + 1 || batch.reset !== !same || (same && batch.fromSeq !== this.nextSeq))
      throw new Error("Lacuna ou repetição incompatível no histórico elétrico");
    const data = batch.payload, count = batch.toSeq - batch.fromSeq;
    if (!data || typeof data.componentId !== "string" || Boolean(data.oscope) === Boolean(data.logic))
      throw new Error("Formato de instrumento inválido");
    let times: number[];
    if (data.oscope) {
      const channels = data.oscope.channels;
      if (!channels.length || channels.length > 32) throw new Error("Canais analógicos inválidos");
      times = channels[0]!.timestampsNs;
      for (const channel of channels) {
        if (channel.timestampsNs.length !== count || channel.values.length !== count ||
            channel.timestampsNs.some((time, i) => time !== times[i]) || channel.values.some((value) => !Number.isFinite(value)))
          throw new Error("Linhas analógicas incompatíveis");
      }
    } else {
      const logic = data.logic!;
      if (logic.formatVersion !== 2 || logic.channels.length > 32 || logic.values.length !== count ||
          logic.channels.some((channel) => !Number.isInteger(channel.width) || channel.width < 1 || channel.width > 64))
        throw new Error("Descritores digitais incompatíveis");
      times = logic.timestampsNs;
      for (const row of logic.values) {
        if (row.length !== logic.channels.length || row.some((value, i) => typeof value !== "string" ||
            !/^\d+$/.test(value) || BigInt(value) >= (1n << BigInt(logic.channels[i]!.width))))
          throw new Error("Valor digital fora da largura declarada");
      }
    }
    if (times.length !== count || times.some((time, i) => !Number.isSafeInteger(time) || time < 0 || (i > 0 && time <= times[i - 1]!)))
      throw new Error("Timestamps de aquisição inválidos");
    const previous = same ? this.payload : undefined;
    if (previous) {
      const oldTimes = previous.oscope?.channels[0]?.timestampsNs ?? previous.logic?.timestampsNs ?? [];
      if (previous.componentId !== data.componentId || Boolean(previous.oscope) !== Boolean(data.oscope) ||
          (data.oscope && previous.oscope?.channels.length !== data.oscope.channels.length) ||
          (data.logic && JSON.stringify(previous.logic?.channels) !== JSON.stringify(data.logic.channels)) ||
          (times.length > 0 && oldTimes.length > 0 && times[0]! <= oldTimes[oldTimes.length - 1]!))
        throw new Error("Mudança de layout ou tempo dentro da geração");
    }
    if (!previous) {
      this.payload = data.oscope ? { componentId: data.componentId, oscope: { channels: data.oscope.channels.map((channel) =>
        ({ timestampsNs: [...channel.timestampsNs], values: [...channel.values] })) } } :
        { componentId: data.componentId, logic: { ...data.logic!, channels: data.logic!.channels.map((channel) => ({ ...channel })),
          timestampsNs: [...times], values: data.logic!.values.map((row) => [...row]) } };
    } else if (data.oscope) {
      data.oscope.channels.forEach((channel, i) => {
        previous.oscope!.channels[i]!.timestampsNs.push(...channel.timestampsNs);
        previous.oscope!.channels[i]!.values.push(...channel.values);
      });
    } else {
      previous.logic!.timestampsNs.push(...times);previous.logic!.values.push(...data.logic!.values.map((row) => [...row]));
    }
    this.generation = batch.generation;this.nextSeq = batch.toSeq;this.batchId = batch.batchId;this.signature = signature;
    return electricalHistoryReceipt(batch);
  }
}
