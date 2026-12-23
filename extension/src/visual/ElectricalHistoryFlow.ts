import type { InstrumentHistoryChunk, InstrumentHistoryRequest } from "../ipc/CoreClient";
import type { InstrumentHistoryPayload } from "../ui/webview/messages";
import type { ElectricalHistoryBatch, ElectricalHistoryReceipt } from "../ui/webview/electrical/historyProtocol";

interface Consumer {
  read(request: InstrumentHistoryRequest): Promise<InstrumentHistoryChunk | undefined>;
  decode(chunk: InstrumentHistoryChunk): InstrumentHistoryPayload | undefined;
  post(batch: ElectricalHistoryBatch): PromiseLike<boolean>;
  error(message: string): void;
  current(): boolean;
  processed?(batch: ElectricalHistoryBatch): void;
  acknowledge?(generation: number, toSeq: number): Promise<void>;
  release?(): Promise<void>;
}

/** Release native credits only after the Webview has stored a validated batch. */
export class ElectricalHistoryFlow {
  private generation?: number;
  private nextSeq?: number;
  private batchId = 0;
  private reading = false;
  private disposed = false;
  private failed = false;
  private pending?: { batch: ElectricalHistoryBatch; more: boolean; posting: boolean; confirmed: boolean; acknowledging: boolean };
  private retry?: ReturnType<typeof setTimeout>;
  private readTask?: Promise<void>;
  private freezing = false;
  private frozen?: InstrumentHistoryChunk[];
  private frozenLast?: InstrumentHistoryChunk;
  private freezeTask?: Promise<void>;
  private closedReported = false;

  constructor(readonly captureId: string, private readonly consumer: Consumer, private readonly retryMs = 1000, private readonly maximumRows = 1024) {
    if(!Number.isSafeInteger(maximumRows)||maximumRows<512||maximumRows>16384)throw new Error('Tamanho de página de histórico inválido');
  }

  poll(): Promise<void> {
    if (this.readTask) return this.readTask;
    this.readTask = this.pollOnce().finally(() => { this.readTask = undefined; });
    return this.readTask;
  }

  private async pollOnce(): Promise<void> {
    if (!this.current() || this.failed || this.freezing || this.reading || this.pending) return;
    this.reading = true;
    try {
      const request = { generation: this.generation, sinceSeq: this.nextSeq, maxRows: this.maximumRows, sealedOnly: true };
      const chunk = this.frozen !== undefined ? this.readFrozen() : await this.consumer.read(request);
      if (!this.current() || !chunk) return;
      const same = chunk.generation === this.generation;
      if (chunk.lost !== 0 || !chunk.sealedOnly || !Number.isSafeInteger(chunk.generation) || chunk.generation < 1 ||
          !Number.isSafeInteger(chunk.sealedToSeq) || chunk.sealedToSeq < 0 ||
          !Number.isSafeInteger(chunk.fromSeq) || !Number.isSafeInteger(chunk.toSeq) ||
          chunk.fromSeq < 0 || chunk.toSeq < chunk.fromSeq || chunk.toSeq > chunk.sealedToSeq ||
          (same && chunk.fromSeq !== this.nextSeq)) {
        this.failed = true;
        this.consumer.error(`Captura interrompida: lacuna de ${chunk.lost} amostra(s) ou cursor incompatível. Reabra o instrumento para iniciar outra captura.`);
        return;
      }
      // Before its first solve the native analyzer has no descriptors. Do not
      // commit that placeholder as a schema for the forthcoming acquisition.
      if (chunk.kind === "vectorHistory" && chunk.channels === 0 && chunk.fromSeq === chunk.toSeq) {
        if (chunk.closed && this.frozen === undefined) this.reportClosed();
        return;
      }
      if (same && chunk.toSeq === this.nextSeq) {
        if (chunk.closed && this.frozen === undefined) this.reportClosed();
        return;
      }
      const payload = this.consumer.decode(chunk);
      if (!payload) throw new Error("Formato de histórico elétrico incompatível");
      const batch: ElectricalHistoryBatch = { type: "historyBatch", captureId: this.captureId, batchId: ++this.batchId,
        generation: chunk.generation, fromSeq: chunk.fromSeq, toSeq: chunk.toSeq, reset: !same, payload };
      this.pending = { batch, more: chunk.more, posting: false, confirmed: false, acknowledging: false };
      this.resend();
    } catch (error) {
      if (this.current()) this.consumer.error(error instanceof Error ? error.message : String(error));
    } finally { this.reading = false; }
  }

  processed(message: unknown): boolean {
    const pending = this.pending;
    if (!this.current() || !pending || !message || typeof message !== "object") return false;
    const receipt = message as Partial<ElectricalHistoryReceipt>, batch = pending.batch;
    if (receipt.type !== "historyProcessed" || receipt.captureId !== this.captureId || receipt.batchId !== batch.batchId ||
        receipt.generation !== batch.generation || receipt.toSeq !== batch.toSeq) return false;
    if (pending.confirmed) return false;
    this.cancelRetry();pending.confirmed = true;
    this.consumer.processed?.(batch);
    if (this.consumer.acknowledge) this.confirm();
    else this.complete();
    return true;
  }

  private complete(): void {
    const pending = this.pending;
    if (!pending || !this.current()) return;
    this.generation = pending.batch.generation;this.nextSeq = pending.batch.toSeq;this.pending = undefined;
    this.cancelRetry();
    if (pending.more || this.frozen?.length) queueMicrotask(() => { void this.poll(); });
  }

  private reportClosed(): void {
    if (this.closedReported) return;
    this.closedReported = true;
    this.consumer.error("Captura encerrada. Reabra o instrumento para iniciar outra captura.");
  }

  private confirm(): void {
    const pending = this.pending;
    if (!this.current() || !pending?.confirmed || pending.acknowledging) return;
    this.cancelRetry();pending.acknowledging = true;
    Promise.resolve().then(() => this.current() && this.pending === pending
      ? this.consumer.acknowledge!(pending.batch.generation,pending.batch.toSeq) : undefined)
      .then(() => { if (this.current() && this.pending === pending) this.complete(); })
      .catch((error: unknown) => { if (this.current() && this.pending === pending) this.consumer.error(String(error)); })
      .finally(() => {
        pending.acknowledging = false;
        if (this.current() && this.pending === pending) this.scheduleRetry();
      });
  }

  /** Core is stopped. Retain at most its final native ring before component removal.
   * This waits for IPC reads, never for a browser receipt. Already pending bytes stay pending. */
  freeze(): Promise<void> {
    if (this.freezeTask) return this.freezeTask;
    this.freezeTask = this.freezeOnce().finally(() => { this.freezeTask = undefined; });
    return this.freezeTask;
  }

  /** Disk consumers can drain without a browser. Keep a stopped execution's
   * finite tail alive until every page has received its durable receipt. A
   * storage failure rejects reconstruction instead of discarding that tail. */
  async drainFrozen(timeoutMs = 10_000): Promise<void> {
    await this.freeze();
    const deadline = Date.now() + timeoutMs;
    for (;;) {
      if (this.failed || this.disposed) throw new Error("Não foi possível concluir o histórico retido");
      if (this.frozen === undefined) throw new Error("Histórico ainda não foi congelado");
      if (!this.pending && !this.reading && !this.frozen.length &&
          (!this.frozenLast || this.nextSeq === this.frozenLast.toSeq)) return;
      if (Date.now() >= deadline) throw new Error("Gravação em disco ainda pendente; libere o destino e tente novamente antes de iniciar outra execução");
      await this.poll();
      await new Promise<void>(resolve => setTimeout(resolve,5));
    }
  }

  private async freezeOnce(): Promise<void> {
    if (this.disposed || this.frozen !== undefined || this.freezing) return;
    this.freezing = true;
    try {
      await this.readTask;
      if (!this.current()) return;
      let generation = this.pending?.batch.generation ?? this.generation;
      let sinceSeq = this.pending?.batch.toSeq ?? this.nextSeq;
      const retained: InstrumentHistoryChunk[] = [];
      let last: InstrumentHistoryChunk;
      for (;;) {
        const chunk = await this.consumer.read({ generation, sinceSeq, maxRows: this.maximumRows, sealedOnly: true });
        if (!this.current()) return;
        if (!chunk) { this.frozen = [];break; }
        if (chunk.lost || (generation === chunk.generation && chunk.fromSeq !== sinceSeq)) {
          this.frozen = [];this.frozenLast = chunk;
          this.failed = true;this.consumer.error(`Captura interrompida ao parar: lacuna de ${chunk.lost} amostra(s).`);
          break;
        }
        if (chunk.toSeq < chunk.fromSeq || chunk.toSeq > chunk.sealedToSeq ||
            (chunk.more && chunk.toSeq === chunk.fromSeq) || retained.length >= 16)
          throw new Error("Histórico final inválido ou excedeu o ring nativo");
        if (chunk.toSeq > chunk.fromSeq || generation !== chunk.generation) retained.push(chunk);
        last = chunk;
        if (!chunk.more) {
          this.frozen = retained;this.frozenLast = last;
          break;
        }
        generation = chunk.generation;sinceSeq = chunk.toSeq;
      }
      if (this.frozen !== undefined) await this.consumer.release?.();
    } finally {
      this.freezing = false;
      if (!this.disposed && !this.pending && this.frozen !== undefined) queueMicrotask(() => { void this.poll(); });
    }
  }

  private readFrozen(): InstrumentHistoryChunk | undefined {
    const chunk = this.frozen!.shift();
    if (chunk) return chunk;
    const last = this.frozenLast;
    if (!last) return undefined;
    // pollOnce recognizes this unchanged cursor before attempting binary decode.
    return { ...last, fromSeq: last.toSeq, more: false, lost: 0 };
  }

  resend(): void {
    const pending = this.pending;
    if (!this.current() || !pending) return;
    if (pending.confirmed) { this.confirm();return; }
    if (pending.posting) return;
    this.cancelRetry();pending.posting = true;
    Promise.resolve().then(() => this.current() && this.pending === pending ? this.consumer.post(pending.batch) : false)
      .catch((error: unknown) => { if (this.current()) this.consumer.error(String(error)); })
      .finally(() => {
        pending.posting = false;
        if (this.current() && this.pending === pending && !pending.acknowledging) this.scheduleRetry();
      });
  }

  dispose(): void {
    if (this.disposed) return;
    this.disposed = true;this.cancelRetry();this.pending = undefined;this.frozen = undefined;this.frozenLast = undefined;
    void this.consumer.release?.();
  }
  private current(): boolean { return !this.disposed && (this.frozen !== undefined || this.consumer.current()); }
  private cancelRetry(): void { if (this.retry) clearTimeout(this.retry);this.retry = undefined; }
  private scheduleRetry(): void { this.cancelRetry();this.retry = setTimeout(() => { this.retry = undefined;this.resend(); },this.retryMs); }
}
