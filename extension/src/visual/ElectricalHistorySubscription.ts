import type { CoreClient, InstrumentHistoryChunk, InstrumentHistoryRequest } from "../ipc/CoreClient";

/** One native lease, bound permanently to its original Core client and capture key. */
export class ElectricalHistorySubscription {
  private subscription?: Promise<number>;
  private released = false;
  private releaseTask?: Promise<void>;
  private retry?: ReturnType<typeof setTimeout>;

  constructor(private readonly client: CoreClient, private readonly instanceId: string,
    readonly captureKey: string, private readonly error: (message: string) => void,
    private readonly retryMs = 1000) {}

  private id(): Promise<number> {
    if (!this.subscription) {
      const task = this.client.subscribeInstrumentHistory(this.instanceId, this.captureKey);
      this.subscription = task;
      void task.catch(() => { if (this.subscription === task) this.subscription = undefined; });
    }
    return this.subscription;
  }

  async read(request: InstrumentHistoryRequest): Promise<InstrumentHistoryChunk | undefined> {
    if (this.released) return undefined;
    const id = await this.id();
    if (this.released) return undefined;
    const page = await this.client.readInstrumentHistory(id, request);
    return !this.released && page.ready ? page : undefined;
  }

  async acknowledge(generation: number, toSeq: number): Promise<void> {
    // After freeze all remaining bytes belong to the extension's finite cache;
    // the closed native lease was cancelled, not acknowledged speculatively.
    if (this.released) return;
    const id = await this.id();
    if (this.released) return;
    const accepted = await this.client.acknowledgeInstrumentHistory(id, generation, toSeq);
    if (!accepted && !this.released) throw new Error("Core recusou a confirmação do histórico elétrico");
  }

  release(): Promise<void> {
    this.released = true;
    if (this.releaseTask) return this.releaseTask;
    if (this.retry) { clearTimeout(this.retry);this.retry = undefined; }
    this.releaseTask = this.releaseOnce().finally(() => { this.releaseTask = undefined; });
    return this.releaseTask;
  }

  private async releaseOnce(): Promise<void> {
    // IPC processes requests in order on this connection. Waiting for the
    // registration attempt also covers a lost response: cancel by key, not ID.
    try { await this.subscription; } catch { /* cancel the possibly committed request below */ }
    if (!this.client.connected) return;
    try { await this.client.unsubscribeInstrumentHistory(this.captureKey); }
    catch (error) {
      if (!this.client.connected) return;
      this.error(`Não foi possível encerrar a captura: ${String(error)}. Tentando novamente.`);
      this.retry = setTimeout(() => { this.retry = undefined;void this.release(); }, this.retryMs);
      this.retry.unref?.();
    }
  }
}
