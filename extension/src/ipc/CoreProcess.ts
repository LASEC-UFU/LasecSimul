import { ChildProcess, spawn, SpawnOptions } from "child_process";
import * as path from "path";

export interface CoreProcessOptions {
  executablePath: string;
  pipeName: string;
  /** Diretório de trabalho do processo; padrão: diretório do executável. */
  cwd?: string;
  /** Additional variables inherited by the Core and the QEMU processes it starts. */
  env?: NodeJS.ProcessEnv;
}

/**
 * Repassa o log do Core ao console do Extension Host com um teto de bytes por janela de tempo.
 *
 * Achado 2026-12-09: o Core imprimia um aviso por solução da matriz (centenas de milhares de
 * linhas por segundo). Repassado sem limite, o fluxo afogou o Extension Host e o renderer do VS Code
 * até travar a máquina, e o Core, bloqueado escrevendo no pipe cheio, não atendia nem o "Parar".
 * O Core agora limita esses avisos na origem; este teto garante que nenhum outro log em rajada
 * volte a fazer o mesmo. O excedente é descartado e contado numa linha de resumo.
 */
export class ThrottledLogForwarder {
  private windowStartMs = Number.NEGATIVE_INFINITY;
  private windowBytes = 0;
  private droppedBytes = 0;

  constructor(
    private readonly write: (text: string) => void,
    private readonly maxBytesPerWindow = 16 * 1024,
    private readonly windowMs = 1000,
    private readonly now: () => number = Date.now
  ) {}

  push(text: string): void {
    const nowMs = this.now();
    if (nowMs - this.windowStartMs >= this.windowMs) {
      this.flush();
      this.windowStartMs = nowMs;
      this.windowBytes = 0;
    }
    if (this.windowBytes + text.length > this.maxBytesPerWindow) {
      this.droppedBytes += text.length;
      return;
    }
    this.windowBytes += text.length;
    this.write(text);
  }

  /** Emite o resumo do que foi descartado desde o último resumo (se houver). */
  flush(): void {
    if (this.droppedBytes === 0) return;
    const dropped = this.droppedBytes;
    this.droppedBytes = 0;
    this.write(`[LasecSimul Core] ${dropped} byte(s) de log descartados (excesso de mensagens do Core)\n`);
  }
}

/**
 * Gerencia o ciclo de vida do processo Core nativo.
 * Separado de CoreClient para permitir testes com servidores mock sem processo real.
 */
export class CoreProcess {
  private child: ChildProcess | undefined;
  private readonly _exitListeners: Array<(code: number | null) => void> = [];
  private readonly _errorListeners: Array<(err: Error) => void> = [];

  constructor(private readonly opts: CoreProcessOptions) {}

  get isRunning(): boolean {
    return this.child !== undefined && this.child.exitCode === null;
  }

  start(): void {
    if (this.child) {
      throw new Error("CoreProcess já iniciado");
    }
    const spawnOpts: SpawnOptions = {
      stdio: ["ignore", "pipe", "pipe"],
      cwd: this.opts.cwd ?? path.dirname(this.opts.executablePath),
      env: { ...process.env, ...this.opts.env },
    };
    this.child = spawn(this.opts.executablePath, ["--pipe", this.opts.pipeName], spawnOpts);
    const log = new ThrottledLogForwarder((text) => process.stderr.write(text));
    this.child.on("exit", (code) => {
      log.flush();
      for (const l of this._exitListeners) l(code);
      this.child = undefined;
    });
    // Sem isso, ENOENT (binário não encontrado) ou EACCES virariam exceção não tratada na thread
    // do Node e derrubariam o Extension Host inteiro em vez de só este processo — 'error' é
    // assíncrono e sempre precisa de listener próprio (não basta o try/catch de quem chamou start()).
    this.child.on("error", (err) => {
      for (const l of this._errorListeners) l(err);
      this.child = undefined;
    });
    // Encaminha stderr do Core para o console do processo host, com teto (ver ThrottledLogForwarder).
    this.child.stderr?.on("data", (data: Buffer) => {
      log.push(`[LasecSimul Core] ${data.toString()}`);
    });
    // stdout é um pipe: sem leitor, o Core (ou um filho que o herde) bloquearia ao encher o buffer
    // do SO no primeiro printf -- com o mutex que estiver segurando. Drena sempre.
    this.child.stdout?.on("data", (data: Buffer) => {
      log.push(`[LasecSimul Core] ${data.toString()}`);
    });
  }

  /** Encerra o processo à força. No Windows os filhos (QEMU, GHDL, PLC, Python) estão num Job
   * Object com KILL_ON_JOB_CLOSE e caem junto. Usado quando o Core não responde ao "Parar". */
  forceKill(): boolean {
    const child = this.child;
    // Idempotente: o pedido pendente que falha logo depois do kill não deve matar/avisar de novo.
    if (!child || child.exitCode !== null || child.killed) return false;
    try {
      return child.kill("SIGKILL");
    } catch {
      return false;
    }
  }

  onExit(listener: (code: number | null) => void): void {
    this._exitListeners.push(listener);
  }

  /** Falha ao iniciar o processo (ex: binário não encontrado) — ver comentário em start(). */
  onError(listener: (err: Error) => void): void {
    this._errorListeners.push(listener);
  }

  kill(): void {
    this.child?.kill();
    this.child = undefined;
  }

  /** Nome de pipe padrão para esta instância do processo host. */
  static defaultPipeName(): string {
    return `lasecsimul-core-${process.pid}`;
  }
}
