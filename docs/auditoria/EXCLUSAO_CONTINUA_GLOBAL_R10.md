# Exclusão contínua de CPU e checkpoint — R10

## Contrato comum

`CheckedCpuSession::run()` e `idle()` mant?m uma marca de execução ativa durante toda a chamada nativa, inclusive callbacks MMIO e rotas de sa?da. O port?o de `accessStatus()` recusa com `-EBUSY` qualquer outra operação síncrona da sess?o enquanto essa marca estiver ativa. Isso inclui configura??o de IRQ, mem?ria, registradores, debug, reset, checkpoint e APIs de passo. `close()` e as opera??es de checkpoint tamb?m t?m recusa expl?cita.

`requestExit()` permanece o ?nico canal ass?ncrono permitido para solicitar a sa?da do guest. O estado de execução ? limpo por RAII mesmo se o provider retornar erro ou uma exce??o atravessar a chamada. A regra fica no wrapper compartilhado do Core, portanto vale igualmente para qualquer backend ligado por `CheckedCpuSession`; não depende de c?digo espec?fico ARM.

## Mem?ria gerenciada compartilhada

`CheckedMemoryStorage` aceita v?rios runtimes apenas quando pertencem ao mesmo thread dono e ao mesmo dom?nio `AcceptedAccess`. Cada runtime mant?m sua invalidação. Liberar um consumidor não invalida os demais; dom?nios estrangeiros e threads diferentes s?o recusados. Isso permite reutilizar a mesma RAM entre CPUs relacionadas sem enfraquecer a reserva de acesso.

A cobertura atual comprova a regra de associa??o e liberação em teste unit?rio e reproduz 48 casos LX6/LX7 comparando rastros com o baseline. Ainda não comprova compartilhamento entre Schedulers/threads distintos, rollback global ou todos os produtores de mem?ria. A evidência est? em [mem?ria compartilhada Xtensa R10](MEMORIA_COMPARTILHADA_XTENSA_R10.md).

## Alcance por plataforma

| ?rea | Alcance | Estado |
|---|---|---|
| Sess?es de CPU no Core | ARM, Xtensa e futuros backends que usem `CheckedCpuSession` | Exclus?o síncrona comum validada no caminho Core |
| RAM gerenciada compartilhada | runtimes no mesmo owner/thread e mesmo dom?nio aceito | Validada para LX6/LX7; integra??o mais ampla em aberto |
| Coalesc?ncia das oito guardas por frame M-profile | implementa??o de frame ARM | Ainda experimental; não generalizar para FPGA/CLP |
| FPGA e CLP | controladores que não passam por `CheckedCpuSession` | Precisam de um lease/guard equivalente no respectivo driver antes de aplicar o contrato |

?Global? significa um contrato uniforme nas fronteiras comuns de execução e mem?ria, com mecanismos locais equivalentes nos drivers fora dessa fronteira. N?o significa remover guardas de checkpoint de componentes que podem iniciar checkpoint ou rodar sem essa sess?o.

## Evid?ncia de reentrada

O teste `checked_cpu_scheduler_test` executou um callback MMIO e tentou iniciar checkpoint, configurar IRQ e fechar a sess?o durante o `run`. As tr?s chamadas retornaram `-EBUSY`; a execução prosseguiu e completou o trace esperado. O teste `checked_memory_storage_test` passou com compartilhamento no mesmo dom?nio, liberação de um peer, e recusas para dom?nio/thread externos.

A prote??o garante exclus?o pela API gerenciada. Ela não prova que c?digo interno arbitr?rio de um provider nunca cria checkpoint; o contrato de implementa??o do provider permanece necess?rio.

## Rela??o com desempenho

A exclus?o comum torna verific?vel uma condi??o necessária para agrupar consultas que se repetem dentro de um frame. Ela não ?, isoladamente, a promo??o do fast path ARM. A variante privada ainda precisa de negativos de MPU, execução de c?digo na região da pilha, faults intermediárias e estados lazy/FPU; at? esses casos e a integra??o no produto passarem, as oito guardas nativas permanecem no caminho público.

O ganho do fixture de frame ? aproximadamente +1,5% pareado sobre a variante imediatamente anterior, e seu fator de ~1,97x não ? resultado de IRQ a 100 kHz. A meta global de 3x, preserva??o de eventos e fidelidade temporal segue aberta.
