import * as assert from "assert";
import { ThrottledLogForwarder } from "./CoreProcess";

// Rajada do Core (um aviso por solução da matriz): só o teto por janela passa, o resto vira resumo.
{
  const written: string[] = [];
  let nowMs = 0;
  const log = new ThrottledLogForwarder((text) => written.push(text), 100, 1000, () => nowMs);
  const line = "[LasecSimul Core] grupo singular\n";
  const fitting = Math.floor(100 / line.length);
  for (let i = 0; i < 10_000; ++i) log.push(line);
  assert.strictEqual(written.length, fitting, "dentro da janela passam só as linhas que cabem no teto");

  nowMs = 1000;
  log.push(line);
  assert.strictEqual(
    written[fitting],
    `[LasecSimul Core] ${(10_000 - fitting) * line.length} byte(s) de log descartados (excesso de mensagens do Core)\n`,
    "a janela seguinte começa pelo resumo do descarte",
  );
  assert.strictEqual(written[fitting + 1], line, "e volta a repassar normalmente");
}

// Log comum (abaixo do teto) passa inteiro e sem resumo.
{
  const written: string[] = [];
  let nowMs = 0;
  const log = new ThrottledLogForwarder((text) => written.push(text), 1024, 1000, () => nowMs);
  log.push("[LasecSimul Core] IPC escutando\n");
  nowMs = 5000;
  log.push("[LasecSimul Core] outra linha\n");
  log.flush();
  assert.deepStrictEqual(written, ["[LasecSimul Core] IPC escutando\n", "[LasecSimul Core] outra linha\n"]);
}

// flush() no fim do processo reporta o que ficou descartado na última janela.
{
  const written: string[] = [];
  const log = new ThrottledLogForwarder((text) => written.push(text), 10, 1000, () => 0);
  log.push("0123456789");
  log.push("abc");
  log.flush();
  log.flush();
  assert.deepStrictEqual(written, ["0123456789", "[LasecSimul Core] 3 byte(s) de log descartados (excesso de mensagens do Core)\n"]);
}

console.log("CoreProcess.test: ok");
