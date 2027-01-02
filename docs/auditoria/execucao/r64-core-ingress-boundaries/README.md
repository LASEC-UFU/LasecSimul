# R64 — entradas de dirty, comando e pausa

## Alteracao

O contador RAII de ingresso do Scheduler foi centralizado e agora cobre
`setTimer`, as quatro APIs de agendamento, `markDirty` e `notifyCommandPending`.
Com isso, uma reserva em andamento nao pode atravessar a publicacao de dirty ou
a chegada de comando, e uma nova reserva nao pode abrir no meio do ingresso.
`markDirty` mantem seu caminho normal sem mutex do InputDomain quando nao ha
lease ativa; com lease concorrente, o produtor interrompe/aguarda o executor
antes de publicar a sujeira. O aviso de comando interrompe a lease sem bloquear
o produtor. `pause()` tambem interrompe uma lease ativa.

O contrato ainda exige que produtores de estado mutavel revoguem a lease antes
de alterar dados lidos pelo executor. `markDirty` ocorre depois da alteracao em
alguns call sites e, portanto, interromper ali nao prova ausencia de corrida no
acesso anterior. Esses produtores precisam migrar para o protocolo de entrada
aceita antes da promocao global do executor futuro.

## Verificacao

Em MSVC Release, `scheduler_input_domain_test` reconstruiu e passou (1/1).
O caso novo tenta publicar dirty de uma thread externa durante lease ativa,
verifica cancelamento/interrupcao e confirma que a publicacao aguarda o owner
liberar o lease. A mesma suite preserva os casos de agendamento externo e
eventos do owner dentro do horizonte.

Nao foi executada campanha A/B nesta etapa. O caminho de dirty recebe duas
operacoes atomicas para marcar ingresso/saida, uma leitura atomica de leases e
so consulta o mutex de InputDomain quando existe lease ativa. A campanha R63
anterior continua sendo a evidencia de que o fast path de eventos internos
ficou estatisticamente neutro, nao um ganho medido para o IRQ100k.

## Gates globais que continuam abertos

Esta mudanca nao liga `CheckedCpuScheduler` ao commit em fronteira futura, nao
prova estabilidade anterior a mutacoes de GPIO/entradas e nao integra FPGA,
PLC/CLP, audio ou graficos ao executor continuo. IRQ100k continua abaixo de
1,00x; os fatores 1,50x a 3,00x e Livre nao estao aceitos como vazao atingida.
