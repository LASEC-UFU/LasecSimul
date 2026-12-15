/**
 * Fila dos ícones da paleta, aba por aba.
 *
 * A aba escolhida carrega primeiro: os ícones que estão à mostra, depois os das pastas fechadas. Terminada, a fila
 * passa sozinha para a próxima aba, sem esperar que alguém a escolha. Se outra aba é escolhida no meio, a que estava
 * carregando para onde estava e volta, do mesmo ponto, quando a escolhida acaba. Um ícone carregado nunca é pedido de
 * novo, nem quando aparece em outra aba.
 *
 * Num PC ocupado cada ícone demora; carregar só no clique fazia cada aba nova esperar todos os seus ícones.
 */
export class TabLoadQueue {
  /** Ícones que faltam, por aba; a lista de uma aba só é montada quando a fila chega nela. */
  private readonly pending = new Map<string, string[]>();
  /** Carregados ou a caminho. */
  private readonly requested = new Set<string>();
  /** Abas interrompidas por outra escolhida, a última por cima. */
  private interrupted: string[] = [];
  private focused: string | undefined;
  /** De qual aba saiu o último ícone pedido. */
  private current: string | undefined;
  private running = 0;

  constructor(
    private order: readonly string[],
    /** Os ícones da aba, na ordem em que devem carregar. Chamado uma vez por aba, quando a fila chega nela. */
    private readonly iconsOf: (tab: string) => readonly string[],
    private readonly load: (url: string) => Promise<void>,
    private readonly concurrency = 4,
  ) {}

  /** A aba que está na tela passa à frente; a que estava carregando continua depois, de onde parou. */
  focus(tab: string): void {
    if (tab !== this.focused && this.current !== undefined && this.current !== tab && this.hasWork(this.current) &&
        !this.interrupted.includes(this.current)) {
      this.interrupted.push(this.current);
    }
    this.focused = tab;
    this.interrupted = this.interrupted.filter((other) => other !== tab);
    this.pump();
  }

  /** Estes ícones da aba vão para o começo da fila dela (uma pasta que acabou de abrir). */
  promote(tab: string, urls: readonly string[]): void {
    const wanted = urls.filter((url) => !this.requested.has(url));
    if (!wanted.length) return;
    const list = this.listOf(tab);
    const moved = new Set(wanted);
    this.pending.set(tab, [...wanted, ...list.filter((url) => !moved.has(url))]);
    this.pump();
  }

  /** A lista mudou (catálogo novo, idioma, tema): as abas serão montadas de novo. O que já carregou continua valendo.
   * Nada é pedido até o próximo `focus`, quando as abas novas já existem. */
  reset(order: readonly string[]): void {
    this.order = order;
    this.pending.clear();
    this.interrupted = [];
    this.current = undefined;
    this.focused = undefined;
  }

  /** O conteúdo desta aba mudou (o resultado de uma busca): a lista dela é refeita quando a fila voltar a ela. */
  forget(tab: string): void {
    this.pending.delete(tab);
  }

  isLoaded(url: string): boolean {
    return this.requested.has(url);
  }

  private listOf(tab: string): string[] {
    let list = this.pending.get(tab);
    if (!list) {
      list = this.iconsOf(tab).filter((url) => !this.requested.has(url));
      this.pending.set(tab, list);
    }
    return list;
  }

  /** Uma aba ainda não montada conta como tendo trabalho: só montando dá para saber. */
  private hasWork(tab: string): boolean {
    const list = this.pending.get(tab);
    return !list || list.some((url) => !this.requested.has(url));
  }

  private nextTab(): string | undefined {
    if (this.focused !== undefined && this.hasWork(this.focused)) return this.focused;
    while (this.interrupted.length) {
      const tab = this.interrupted[this.interrupted.length - 1]!;
      if (this.hasWork(tab)) return tab;
      this.interrupted.pop();
    }
    // Depois, as abas seguintes à que está na tela, em ordem.
    const start = this.focused !== undefined ? this.order.indexOf(this.focused) : -1;
    for (let step = 1; step <= this.order.length; step++) {
      const tab = this.order[(start + step + this.order.length) % this.order.length];
      if (tab !== undefined && this.hasWork(tab)) return tab;
    }
    return undefined;
  }

  private pump(): void {
    if (this.focused === undefined) return;
    while (this.running < this.concurrency) {
      const tab = this.nextTab();
      if (tab === undefined) return;
      const list = this.listOf(tab);
      let url: string | undefined;
      while ((url = list.shift()) !== undefined && this.requested.has(url)) { /* já pedido por outra aba */ }
      if (url === undefined) continue; // a aba acabou: a próxima volta do laço escolhe outra
      this.current = tab;
      this.requested.add(url);
      this.running++;
      this.load(url).catch(() => undefined).finally(() => {
        this.running--;
        this.pump();
      });
    }
  }
}
