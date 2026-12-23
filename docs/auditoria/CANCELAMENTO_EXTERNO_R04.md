# Stop externo nas fronteiras checked — R01/R04/R10

O ensaio `test_empty_pump_ordering.py` foi ampliado para executar pedidos
reais de outra thread, com dois `requestStop()` por cenário. A thread externa
também tenta `getReg`: deve receber `-EPERM`, sem alterar os valores de saída.
Ela nunca usa reset/run para simular um produtor admitido.

## Fronteiras exercitadas

| Cenário | Pedido externo | Resultado exigido |
|---|---|---|
| Preparação | após map/reset, antes de `start` devolver | zero instruções/ciclos; retirada na origem |
| Progresso | depois de contabilizar a instrução 16 | 16 instruções/ciclos; retirada na mesma borda |
| Leitura MMIO | enquanto o callback está ativo | instrução 1 concluída com r0=42; commit antes de retirar |
| WFI | evento externo na borda 8, depois de entrar em sleep | só uma instrução/ciclo consumido; retirada na borda 8, sem inventar idle executado |

Promises sincronizam o instante do pedido e sua confirmação: o owner não
prossegue nessa fronteira até as duas chamadas externas terminarem. Assim,
comparam-se instantes determinísticos sem exigir que duas corridas livres
retirem a CPU no mesmo ciclo. Há concorrência real com a thread do owner e,
no caso MMIO, com um callback nativo ativo. Isso não é exploração exaustiva
de todos os interleavings do sistema.

Todos os casos exigem fechamento no owner e expiração dos buffers emprestados.
Depois de parar/juntar a worker, um pedido tardio deve devolver falso.
O teste também passou a tentar o fechamento quando seu próprio oráculo falha,
evitando que um erro de asserção abandone a CPU ativa.

## Matriz

A campanha completa tem 384 pares / 768 processos: GCC/MSVC, 16/12 MHz,
origens 0/123456789 ns, fatores 1/1,5/2/2,5/3/Livre. São os quatro cenários
externos e os quatro anteriores (observadores comum/settled e Stop de
progresso/enfileirado). Cada par usa o mesmo executável, DLL e descritor,
alternando apenas `LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP`. Não houve diferenças
nos traces. Compilações isoladas usaram dois jobs.

A [primeira matriz completa](execucao/r04-external-stop-built/manifesto.json)
compilou os dois executáveis. A [repetição com o runner final](execucao/r04-external-stop-final/manifesto.json)
validou os hashes dos fontes compilados, provider e executáveis antes de
reutilizá-los explicitamente. Apenas o script orquestrador havia evoluído;
seu hash anterior e o manifesto original estão vinculados em `reusedBinaries`.
Ambas as matrizes passaram em todos os 384 pares. Isso evita recompilar um
grafo C++ idêntico quando muda apenas a geração do controle negativo.
`--reuse-binaries` recebe o manifesto da primeira matriz, cujos diretórios
`build-gcc`/`build-msvc` contêm os executáveis; não o manifesto da repetição.

Uma tentativa preliminar foi interrompida pelo runner: ele procurava a palavra
genérica `cleanup`, presente também no encerramento normal do provider.
O filtro foi corrigido para `cleanup failed`, mantendo a rejeição de
`quarantined` e os oráculos de tempo/estado. Essa tentativa não conta como
campanha aceita nem como defeito do produto.

## Controle negativo

Uma cópia privada do driver removeu somente o wake do owner de `requestStop`.
O caso externo na instrução 16 passou com a opção desligada e foi rejeitado
com a opção ligada por `scheduler.nowNs()==stopAt`: o cancelamento deixou de
retirar no instante exigido. O runner exige esse motivo específico e ausência
de quarentena/`cleanup failed`; uma falha genérica não aprova o controle.
O [manifesto negativo](execucao/r04-external-stop-negative/manifesto.json)
registra a falha esperada do processo como controle aprovado, não como produto
aprovado com defeito.

A primeira geração dessa cópia tinha um comentário `//` que ocultava uma
chave de fechamento na mesma linha. A compilação falhou antes do ensaio;
isso foi corrigido para comentário de bloco e não conta como rejeição semântica.
O controle aceito compilou e falhou apenas no timestamp de parada.

Cada pacote conserva os logs completos em `logs.jsonl` (uma linha por arquivo,
com nome, hash original, hash publicado e texto). Os comandos e os snapshots
dos testes/runner também foram preservados. `publication.json` verifica os
bytes publicados. Foram agrupados textos para reduzir o número de arquivos,
sem descartar casos, e não se publicaram binários ou telemetria do computador.

## Limites

Não houve mudança do Scheduler/driver/provider nem nova medição de throughput.
A campanha integrada do commit `c924510c5` continua sendo a referência do
mesmo produto; esta etapa amplia os testes de concorrência desse produto.
Não se demonstram ainda uma corrida livre entre close/pedidos externos,
falha parcial de bootstrap, reset concorrente, todos os produtores/observadores,
coortes ou soak prolongado. A opção continua desligada por padrão.

A auditoria permanece aberta para os demais gates de hardware, periféricos/ISA,
precisão, corpus, velocidades globais, áudio/FPGA/CLP e distribuição reconstruível.
