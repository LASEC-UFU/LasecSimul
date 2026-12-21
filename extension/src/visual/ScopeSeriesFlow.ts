import type { SeriesChunkDto, SeriesDrainRequest } from "../ipc/CoreClient";
import type { ScopeSeriesBatch, ScopeSeriesReceipt } from "../ui/webview/scope/seriesProtocol";

interface ScopeSeriesConsumer {
  post(batch: ScopeSeriesBatch): PromiseLike<boolean>;
  acknowledge(generation: number, toSeq: number, nextEventSeq: number): Promise<boolean>;
  error(error: unknown): void;
  ready?(): void;
}

/** One bounded batch from Core to the panel. Posting success never acknowledges the Core. */
export class ScopeSeriesFlow {
  private generation: number | undefined;
  private rows = 0;
  private events = 0;
  private batchId = 0;
  private pending?: { batch: ScopeSeriesBatch; acknowledging: boolean; posting: boolean };
  private retry?: ReturnType<typeof setTimeout>;
  private disposed = false;
  private failed = false;

  constructor(readonly captureId: string, readonly subscriptionId: number, private readonly columns: number,
    private readonly consumer: ScopeSeriesConsumer, private readonly retryMs = 1000) {}

  request(): SeriesDrainRequest | undefined {
    if (this.disposed || this.failed || this.pending) return undefined;
    return { subscriptionId: this.subscriptionId, generation: this.generation, sinceSeq: this.rows,
      sinceEventSeq: this.events, columns: this.columns };
  }

  deliver(chunk: SeriesChunkDto): void {
    if (this.disposed || this.failed || this.pending || chunk.subscriptionId !== this.subscriptionId) return;
    try {
      if (chunk.missing) throw new Error("assinatura do Scope ausente no Core");
      if (this.generation !== undefined && chunk.generation < this.generation) return;
      const same = chunk.generation === this.generation;
      const rows = same ? this.rows : 0, events = same ? this.events : 0;
      if (same && chunk.toSeq <= rows && chunk.nextEventSeq <= events) return;
      if (chunk.lost !== 0 || chunk.fromSeq > rows || chunk.columns.length !== this.columns ||
          chunk.toSeq - chunk.fromSeq !== chunk.tNs.length ||
          chunk.columns.some((column) => column.length !== chunk.tNs.length))
        throw new Error("Scope recebeu lacuna ou lote de sinais incompatível");
      const skip = Math.min(chunk.tNs.length, rows - chunk.fromSeq);
      const filteredEvents = chunk.events.filter((event) => event.seq >= events);
      if (filteredEvents.length !== Math.max(0, chunk.nextEventSeq - events) ||
          filteredEvents.some((event, index) => event.seq !== events + index))
        throw new Error("Scope recebeu lacuna no journal de eventos");
      const batch: ScopeSeriesBatch = { type: "delta", captureId: this.captureId, batchId: ++this.batchId,
        generation: chunk.generation, fromSeq: rows, toSeq: Math.max(rows, chunk.toSeq),
        fromEventSeq: events, nextEventSeq: Math.max(events, chunk.nextEventSeq),
        tNs: chunk.tNs.slice(skip), columns: chunk.columns.map((column) => column.slice(skip)), events: filteredEvents };
      this.pending = { batch, acknowledging: false, posting: false };
      this.resend();
    } catch (error) {
      this.failed = true; // Keep native retention; never conceal a gap with an acknowledgement.
      this.consumer.error(error);
    }
  }

  /** Retry the same ID, so a lost receipt or post cannot duplicate the panel's samples. */
  resend(): void {
    const pending = this.pending;
    if (this.disposed || !pending || pending.posting || pending.acknowledging) return;
    this.cancelRetry();
    pending.posting = true;
    Promise.resolve().then(() => this.disposed || this.pending !== pending ? false : this.consumer.post(pending.batch)).then((posted) => {
      if (!posted && !this.disposed && this.pending === pending)
        this.consumer.error(new Error("aguardando o painel Scope receber os sinais"));
    }).catch((error: unknown) => {
      if (!this.disposed && this.pending === pending) this.consumer.error(error);
    }).finally(() => {
      pending.posting = false;
      if (!this.disposed && this.pending === pending && !pending.acknowledging) this.scheduleRetry();
    });
  }

  async acknowledge(message: unknown): Promise<boolean> {
    const pending = this.pending;
    if (this.disposed || !pending || pending.acknowledging || !message || typeof message !== "object") return false;
    const receipt = message as Partial<ScopeSeriesReceipt>, batch = pending.batch;
    if (receipt.type !== "seriesProcessed" || receipt.captureId !== this.captureId || receipt.batchId !== batch.batchId ||
        receipt.generation !== batch.generation || receipt.toSeq !== batch.toSeq || receipt.nextEventSeq !== batch.nextEventSeq)
      return false;
    this.cancelRetry();pending.acknowledging = true;
    try {
      const accepted = await this.consumer.acknowledge(batch.generation, batch.toSeq, batch.nextEventSeq);
      if (this.disposed || this.pending !== pending) return false;
      this.generation = accepted ? batch.generation : undefined;
      this.rows = accepted ? batch.toSeq : 0;this.events = accepted ? batch.nextEventSeq : 0;
      this.pending = undefined;
      if (!accepted) this.consumer.error(new Error("Core mudou a geração do Scope; sincronizando a captura"));
      this.consumer.ready?.();
      return accepted;
    } catch (error) {
      if (!this.disposed && this.pending === pending) {
        pending.acknowledging = false;this.consumer.error(error);this.scheduleRetry();
      }
      return false;
    }
  }

  dispose(): void { this.disposed = true;this.cancelRetry();this.pending = undefined; }

  private cancelRetry(): void { if (this.retry) clearTimeout(this.retry);this.retry = undefined; }
  private scheduleRetry(): void { this.cancelRetry();this.retry = setTimeout(() => { this.retry = undefined;this.resend(); }, this.retryMs); }
}
