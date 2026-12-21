import type { SeriesChunkDto, SeriesDrainRequest } from "../ipc/CoreClient";

export interface SeriesDrain {
  readonly subscriptionId: number;
  /** No request while a downstream consumer is processing its pending batch. */
  request(): SeriesDrainRequest | undefined;
  deliver(chunk: SeriesChunkDto): void;
}

/** Deliver only to the very consumers which issued a frame's requests. Subscription IDs may be reused. */
export class SeriesDrainRegistry {
  private readonly drains = new Set<SeriesDrain>();

  get size(): number { return this.drains.size; }

  add(drain: SeriesDrain): () => void {
    this.drains.add(drain);
    return () => { this.drains.delete(drain); };
  }

  snapshot(): { requests: SeriesDrainRequest[]; deliver(chunks: SeriesChunkDto[]): void } {
    const selected = [...this.drains].flatMap((drain) => {
      const request = drain.request();
      return request ? [{ drain, request }] : [];
    });
    return {
      requests: selected.map(({ request }) => request),
      deliver: (chunks) => {
        for (const chunk of chunks) for (const { drain, request } of selected) {
          if (this.drains.has(drain) && request.subscriptionId === chunk.subscriptionId) drain.deliver(chunk);
        }
      },
    };
  }
}
