/** Coalesces concurrent attempts to reconstruct a Core session after process loss. */
export class CoreReconnectCoordinator {
  private pending: Promise<boolean> | undefined;

  run(operation: () => Promise<boolean>): Promise<boolean> {
    if (this.pending) return this.pending;

    const attempt = Promise.resolve().then(operation);
    this.pending = attempt;
    const clear = () => {
      if (this.pending === attempt) this.pending = undefined;
    };
    void attempt.then(clear, clear);
    return attempt;
  }
}
