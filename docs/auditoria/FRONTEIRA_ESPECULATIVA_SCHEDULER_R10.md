# Invalidação da previsão na fronteira do Scheduler

O Scheduler agora informa se chegaram trabalhos novos desde a abertura de
um checkpoint privado. `speculationFrontier(token, deadlineNs)` consulta a
barreira existente, limita o horizonte por todos os eventos da fila e
conserva as causas de invalidação até o encerramento do token. Os testes
recompilados passaram: **78 processos**, incluindo CPU nativa e controles
negativos.

Esta consulta observa fontes do Scheduler. Um resultado sem alterações
**não é uma reserva atômica**, não cobre escritores diretos de RAM ou todos
os produtores do circuito e não autoriza pular callbacks ou ampliar grants.
Uma notificação posterior pode invalidar o resultado assim que a consulta
terminar. A aceitação contínua precisa de outro protocolo antes de usar esse
horizonte para publicar trabalho futuro.

## Estado consultado

A thread dona precisa apresentar um token ativo da barreira de rollback.
Token zero, antigo, de outra thread ou consultado durante a restauração é
recusado. Um prazo anterior ao instante de abertura também é recusado.
Nenhuma chamada nativa, comando ou callback de modelo executa na consulta.

A resposta contém token, instante aceito de abertura, primeiro limite
conhecido e máscara de alterações:

- revisão da fila: cobre inserção, retirada e rearme, inclusive caminhos
  internos sem nova notificação de trabalho;
- geração das notificações de trabalho: detecta comandos, artefatos,
  pause/resume e outras publicações, mesmo que a condição transitória já
  tenha terminado;
- trabalho dirty, incluindo a fila pendente de produtores;
- pausa/parada ou tarefa pendente do owner;
- mudança do teto de avanço, do tempo aceito ou da geração de reset;
- esgotamento da revisão da fila, que satura em vez de reutilizar valores.

O limite inclui eventos **quiet**, que também podem observar o estado da
CPU. Consultas posteriores só podem encurtá-lo. A máscara acumula causas:
retirar o evento ou retomar depois da pausa não revalida aquela previsão.
Um token novo captura as gerações atuais e começa uma observação nova.
Eventos posteriores ao prazo pedido também invalidam conservadoramente a
previsão; ainda não há classificação que permita ignorá-los.

As notificações existentes são reaproveitadas. A revisão da fila é atualizada
sob o mutex já existente; não foi acrescentada uma chamada nativa por evento.
O custo dessa instrumentação no throughput do produto ainda não foi medido.

## Integração com a CPU

O cliente causal consulta uma fronteira limpa antes das 80 instruções
privadas. Depois que outra thread enfileira IRQ, escrita de RAM e observador,
ele exige invalidação por fila/notificação e limite na primeira entrada,
na borda relativa 41. Só então descarta o checkpoint e prossegue no caminho
aceito de uma instrução por callback.

O estado de abertura passou a ser compartilhado e capturado por valor pela
restauração, evitando que o callback de rollback dependa de uma variável
local já destruída se houver saída excepcional. CPU e armazenamento mantêm
os contratos de vida existentes.

Os traces de 393 registros continuam idênticos byte a byte aos da campanha
causal anterior, inclusive as saídas MMIO, a RAM consumida pelo firmware,
os 16 registradores e a fase do relógio. Não houve alteração de tempo
virtual nem publicação de trabalho privado nesses cenários.

## Campanha aceita

`campaign-v2` na raiz indicada por
`%TEMP%/lqemu-speculation-frontier-current.txt`:

| Grupo | Processos | Cobertura |
|---|---:|---|
| Fronteira | 2 | 16 cenários em GCC e 16 em MSVC |
| Retenção do owner | 2 | clientes recompilados com o Scheduler atual |
| CPU/entradas causais | 18 | três modos × três frequências × dois compiladores |
| Barreira de rollback | 54 | nove modos × três frequências × dois compiladores |
| Mutantes | 2 | retirar a validação da fila ou das notificações causa falha |

Os 16 cenários incluem origem não zero, prazo inválido, eventos quiet e
futuros, inserção unlocked sob mutex, cancelamento e versão obsoleta de
timer, inserir/retirar evento, dirty, pausa observada ou transitória,
comandos, artefatos, teto de avanço, limite no mesmo instante e tarefa do
owner. Também verificam thread errada, token consumido, horizonte que não
cresce e token novo após reset. São cenários internos dos dois processos,
não 32 processos adicionais.

Cada compilador recompilou Scheduler e quatro clientes. Session e Service
foram reutilizados somente após verificar suas dependências completas e
confirmar que não incluem `Scheduler.hpp`. Todos os consumidores desse
header nos grafos testados foram recompilados, evitando offsets antigos.
Isso não equivale a reconstruir ou testar a aplicação inteira.

Foram usados um compilador por vez e a DLL nativa anterior por hash, sem
rebuild nativo. Os relatórios e artefatos anteriores continuam imutáveis.
A v1 passou; a v2 acrescentou origem/pausa e mudou o mutante de fila para
alterar apenas a checagem no `.cpp`, sem definições inline divergentes.

```text
python -B engine/integration/qemu-static/test_speculation_frontier.py \
  --native <relatorio-sdk> --checkpoint <relatorio-checkpoint-core> \
  --fence <relatorio-barreira> --causal <relatorio-entradas-causais> \
  --vs <Visual-Studio-BuildTools> --output <nova-campanha>
```

O [manifesto público](execucao/r10-speculation-frontier/manifesto.json)
acompanha **91 entradas textuais**, com fontes próprios, relatório, logs
funcionais e traces decodificados. SHA-256 do ZIP:

```text
8b321482bd71f9963f4eac062f76abe3c7d92eab47b0e42df5a0af7c91bd4ecf
```

Binários, corpos do SDK, stdout de compiladores e telemetria do PC ficam
fora do ZIP. O logger do computador foi preservado.

## Continuação necessária

Faltam o protocolo de reserva dos produtores e leitores reais, preempção
durante a execução nativa, aceitação atômica, lotes maiores e medição de ganho.
Apenas detectar alterações depois do probe não resolve essas etapas.
Também permanecem abertos IRQ100k, sete plataformas/fidelidade, lifecycle,
pacing e soak globais de MCU/FPGA/CLP/áudio/gráficos e
SDK/fontes/notices/CI/distribuição. A meta integral da auditoria segue ativa.
